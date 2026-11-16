#!/usr/bin/env python3
"""Check real NVC -> LLVM backend -> NVLD, explicit GNU SDK and math package."""
import argparse
import hashlib
import json
import pathlib
import platform
import shlex
import subprocess
import sys


def digest(path):
    return 'sha256:'+hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['nvc','nvc-root','backend','nvld-bin','sdk','runtime-interface','sysroot','gcc-version','cxx','work-dir']:
        parser.add_argument('--'+name,required=True)
    parser.add_argument('--runner',help='explicit Linux target runner prefix, parsed as arguments without a shell')
    args=parser.parse_args()
    root=pathlib.Path(args.work_dir).resolve()
    if root.exists() and any(root.iterdir()):raise ValueError('work directory must be empty')
    root.mkdir(parents=True,exist_ok=True)
    nvc=pathlib.Path(args.nvc).resolve();source=pathlib.Path(args.nvc_root).resolve()
    backend=pathlib.Path(args.backend).resolve();bin_=pathlib.Path(args.nvld_bin).resolve()
    sdk=pathlib.Path(args.sdk).resolve();interface=pathlib.Path(args.runtime_interface).resolve()
    runner=shlex.split(args.runner) if args.runner else ([] if sys.platform.startswith('linux') and platform.machine() in ['x86_64','AMD64'] else None)
    evidence={'schema':1,'host':platform.platform(),'target':'x86_64-unknown-linux-gnu','executed':runner is not None,
        'compiler':{'path':str(nvc),'digest':digest(nvc)},'backend':{'path':str(backend),'digest':digest(backend)},
        'linker':{'path':str(bin_/'nvld-compiler-link'),'digest':digest(bin_/'nvld-compiler-link')},
        'sdk-digest':digest(sdk),'runtime-interface-digest':digest(interface),'cases':[],
        'check-script-digest':digest(pathlib.Path(__file__)),
        'math-interface-digest':digest(source/'include/nova/Std/Math.def'),
        'math-wrapper-source-digest':digest(source/'packages/math/Math.cpp'),
        'nvc-source-commit':subprocess.check_output(['git','-C',str(source),'rev-parse','HEAD'],text=True).strip()}
    def run(name,command,expected=0,input_=None):
        result=subprocess.run(list(map(str,command)),text=True,input=input_,capture_output=True,timeout=300)
        (root/(name+'.stdout')).write_text(result.stdout);(root/(name+'.stderr')).write_text(result.stderr)
        if result.returncode!=expected:raise ValueError(name+' failed: '+result.stdout[-4096:]+result.stderr[-4096:])
        return result
    math=root/'math.bound.o'
    run('build-math',[sys.executable,source/'tools/build-math.py','--cxx',args.cxx,'--sysroot',args.sysroot,
        '--gcc-version',args.gcc_version,'--nvld-object-bind',bin_/'nvld-object-bind','--runtime-interface',interface,
        '--work-dir',root/'math-build','--output',math,'--package-origin','local:nvc-integration-math','--package-version','1.0.0'])
    cases={
        'modules':({'helper':'class box { public { value:int; function __constructor__(x:int) { value=x; } function get() -> int { return value; } } } function answer() -> int { return 0; }',
                    'app':'function main() -> int { let b=helper::box(42); println("modules"); return b.get()+helper::answer(); }'},42,'modules\n','',None),
        'math':({'app':'import math; function main() -> int { println("math"); if math::abs(-42)<>42 { return 1; } if math::abs(-1.5)<>1.5 { return 2; } if math::sin(0.0)<>0.0 { return 3; } if math::cos(0.0)<>1.0 { return 4; } if math::sqrt(4.0)<>2.0 { return 5; } if math::PI<3.14 { return 6; } if math::E<2.71 { return 7; } return 42; }'},42,'math\n','',None),
        'async':({'app':'async function answer() -> int { return 42; } async function main() -> int { return await answer(); }'},42,'','',None),
        'input':({'app':'function main() -> int { let n:int; input(n); println("input"); return n; }'},42,'input\n','42\n',None),
        'trap':({'app':'function main() -> int { println("before trap"); let n=2147483647; return n+1; }'},134,'before trap\n','','NOVA-R-'),
    }
    base=[nvc,'--emit=exe','--target','x86_64-unknown-linux-gnu','--package','demo',
        '--abi-package-origin','local:nvc-toolchain-check','--abi-package-version','1.0.0','--backend',backend,
        '--nvld-object-bind',bin_/'nvld-object-bind','--nvld-compiler-link',bin_/'nvld-compiler-link',
        '--sdk',sdk,'--runtime-interface',interface]
    for name,(modules,expected,stdout,stdin,stderr) in cases.items():
        case=root/name;case.mkdir();files=[]
        for module,text in modules.items():
            file=case/(module+'.nova');file.write_text(text);files.append(file)
        images=[]
        for optimized in [False,True]:
            tag=name+('-optimized' if optimized else '-plain');output=case/('program-'+str(int(optimized)))
            temps=case/('objects-'+str(int(optimized)));trace=case/('trace-'+str(int(optimized))+'.json')
            command=[*base,'--save-temps',temps,'--link-trace',trace,'-o',output,*files]
            if name=='math':command+=['--link-package',math]
            if optimized:
                for pass_ in ['mem2reg','instcombine','simplifycfg','strip-dead-prototypes','globaldce','verify']:command+=['--pass',pass_]
            result=run(tag,command);response=json.loads(result.stdout)
            if response['status']!='ok' or output.read_bytes()[:4]!=b'\x7fELF':raise ValueError('missing real ELF')
            row={'name':name,'optimized':optimized,'output-bytes':output.stat().st_size,'output-digest':digest(output),
                'objects':len(list(temps.glob('*.bound.o'))),'expected-exit':expected,'executed':runner is not None}
            if runner is not None:
                execution=run(tag+'-execute',[*runner,output],expected,stdin)
                if execution.stdout!=stdout or (stderr and stderr not in execution.stderr):raise ValueError('target behavior mismatch: '+tag)
                row.update(stdout=execution.stdout,stderr=execution.stderr)
            evidence['cases'].append(row);images.append((output,temps))
        if name=='math':
            output,temps=images[0];original=output.read_bytes();trace=case/'cache-trace.json'
            command=[bin_/'nvld-compiler-link','--sdk',sdk,'--root-package','demo','--output',output,
                '--cache-directory',case/'cache','--trace',trace]
            for obj in sorted(temps.glob('*.bound.o')):command+=['--application',obj]
            command+=['--package',math]
            run('math-cache-first',command);run('math-cache-hit',command)
            n2=json.loads(trace.read_text())['statistics']['n2']
            if n2['status']!='hit' or output.read_bytes()!=original:raise ValueError('real NVC cache replay mismatch')
            evidence['stable-object-cache']=n2
            persistent_output=case/'persistent-program';persistent_trace=case/'persistent-trace.json'
            command=[*base,'--build-directory',case/'persistent-objects','--link-cache-directory',case/'persistent-cache',
                '--link-trace',persistent_trace,'--link-package',math,'-o',persistent_output,*files]
            run('math-persistent-first',command);run('math-persistent-hit',command)
            persistent=json.loads(persistent_trace.read_text())['statistics']['n2']
            if persistent['status']!='hit' or persistent_output.read_bytes()!=original:raise ValueError('NVC persistent cache replay mismatch')
            evidence['nvc-persistent-object-cache']=persistent
            # An SDK that consumes a stable object must be rejected before publication.
            slot=case/'persistent-objects/module-0.bound.o'
            before=slot.read_bytes();inode=slot.stat().st_ino
            altered_sdk=json.loads(sdk.read_text())
            altered_sdk['crt-before'].append({'path':str(slot),'digest':digest(slot)})
            bad_sdk=case/'bad-sdk.json';bad_sdk.write_text(json.dumps(altered_sdk))
            bad_command=list(command);bad_command[bad_command.index('--sdk')+1]=bad_sdk
            failure=run('math-persistent-sdk-alias',bad_command,2)
            if 'protected input' not in failure.stderr or slot.read_bytes()!=before or slot.stat().st_ino!=inode or persistent_output.read_bytes()!=original:
                raise ValueError('persistent SDK preflight failed to preserve inputs')
            evidence['persistent-sdk-alias-preserved']=True
        if name=='modules':
            # Contradict the actual caller's function contract while preserving ELF definitions.
            output,temps=images[0];old=output.read_bytes();selected=None
            for path in temps.glob('*.abi.json'):
                data=json.loads(path.read_text())
                if data['extensions']['nvc-2.0-static-link']['module']=='helper':selected=(path,data)
            path,data=selected
            entity=next(e for e in data['provides'] if e['identity']['name']=='answer')
            entity['contract']['result']['type']='float';entity['contract']['physical']['result']['type']='double'
            draft=case/'wrong.abi.json';draft.write_text(json.dumps(data));wrong=case/'wrong.bound.o'
            prefix=path.name.removesuffix('.abi.json')
            run('wrong-bind',[bin_/'nvld-object-bind','--declarations','--runtime-interface',interface,temps/(prefix+'.o'),draft,wrong])
            command=[bin_/'nvld-compiler-link','--sdk',sdk,'--root-package','demo','--output',output]
            for obj in sorted(temps.glob('*.bound.o')):command+=['--application',wrong if obj.stem==prefix+'.bound' else obj]
            failure=run('wrong-link',command,4)
            if output.read_bytes()!=old or json.loads(failure.stdout)['status']!='error':raise ValueError('ABI rejection replaced old primary')
            evidence['current-abi-rejection-preserved']=True
    evidence['math-package-digest']=digest(math)
    (root/'evidence.json').write_text(json.dumps(evidence,indent=2)+'\n')
    print(json.dumps(evidence,indent=2))


if __name__=='__main__':
    try:main()
    except (OSError,ValueError,KeyError,subprocess.SubprocessError) as error:
        print('NVC toolchain check failed: '+str(error),file=sys.stderr);sys.exit(2)
