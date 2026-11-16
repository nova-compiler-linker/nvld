#!/usr/bin/env python3
"""Reproduce real GNU/Runtime/C++ closure checks without downloading dependencies."""
import argparse
import copy
import hashlib
import json
import os
import pathlib
import platform
import shutil
import subprocess
import sys


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    return 'sha256:' + hashlib.sha256(path.read_bytes()).hexdigest()


def jcs(value):
    # The fixture owns every ASCII key; names and paths occur only as values.
    return json.dumps(value, sort_keys=True, separators=(',', ':'), ensure_ascii=False).encode()


def entity(identity, contract):
    return dict(id='sha256:'+hashlib.sha256(jcs(identity)).hexdigest(), identity=identity,
        contract=contract, **{'contract-digest':'sha256:'+hashlib.sha256(jcs(contract)).hexdigest()})


def logical(type_):
    return dict(mode='value', type=type_)


def function(package, module, name, symbol, parameters, result):
    params=[logical(p) for p in parameters]
    identity=dict(kind='function', package=package, module=module, owner=None, name=name, execution='sync', params=params)
    physical=lambda t: dict(type={'float':'double', 'int':'i32'}[t], attributes=[])
    contract=dict(symbol=symbol, cc='sysv-amd64', execution='sync', receiver=None, params=params,
        result=logical(result), physical=dict(params=[physical(t) for t in parameters], result=physical(result)))
    return entity(identity,contract)


def record(package, module, target, provides, needs, entry=None):
    uses=[dict(id=e['id'], operation='storage-access' if e['identity']['kind']=='storage' else 'direct-call', member=None, location=None) for e in needs]
    return dict(schema=1, requires=['nvc-2.0-static-link'], abi=target['abi'], target=target,
        runtime=target['runtime'], package=dict(origin='local:nvld-cxx-runtime-check', namespace=package, name=package, version='1.0.0'),
        series='v1', variant='default', **{'interface-digests':[], 'provides':provides, 'needs':needs, 'initialization':[],
        'extensions':{'nvc-2.0-static-link':{'semantic-baseline':'nova-2.0-2026-10-15', 'triple':'x86_64-unknown-linux-gnu',
            'data-layout':'e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128',
            'module':module, 'entry':entry, 'uses':uses}}})


class Check:
    def __init__(self,args):
        self.args=args
        self.root=pathlib.Path(args.work_dir).resolve()
        require(not self.root.exists() or not any(self.root.iterdir()), 'work directory must be empty')
        self.root.mkdir(parents=True,exist_ok=True)
        self.sysroot=pathlib.Path(args.sysroot).resolve()
        self.nvc=pathlib.Path(args.nvc_root).resolve()
        self.bin=pathlib.Path(args.nvld_bin).resolve()
        require(self.sysroot.is_dir() and (self.nvc/'runtime/src/Runtime.cpp').is_file(), 'GNU sysroot and real Runtime sources are required')
        self.sdkroot=self.root/'sdk-root'
        self.events=[]
        self.target={'profile':'x86_64-linux-gnu','os':'linux','arch':'x86_64','environment':'gnu','cpu-features':[],
            'minimum-os':'4.19','minimum-libc':'2.36','abi':'nvc-nova-2.0-elf-v1',
            'runtime':{'family':'nova-runtime-v1','minimum-version':'1.0.0'}}
        self.cross=[args.cxx,'--target=x86_64-unknown-linux-gnu','--sysroot='+str(self.sysroot),'-nostdinc++',
            '-isystem',str(self.sysroot/'usr/include/c++'/args.gcc_version),
            '-isystem',str(self.sysroot/'usr/include/x86_64-linux-gnu/c++'/args.gcc_version),
            '-isystem',str(self.sysroot/'usr/include/c++'/args.gcc_version/'backward'),
            '-isystem',str(self.sysroot/'usr/include/x86_64-linux-gnu'),
            '-I'+str(self.nvc/'include'),'-std=c++17','-O2','-fno-pie','-ffunction-sections','-fdata-sections']

    def write(self,name,value):
        path=self.root/name
        path.parent.mkdir(parents=True,exist_ok=True)
        if isinstance(value,str):path.write_text(value)
        else:path.write_bytes(jcs(value)+b'\n')
        return path

    def run(self,name,command,expected=0):
        result=subprocess.run(list(map(str,command)),capture_output=True,text=True,timeout=300)
        (self.root/(name+'.stdout')).write_text(result.stdout)
        (self.root/(name+'.stderr')).write_text(result.stderr)
        require(result.returncode==expected,name+' failed: '+result.stdout[-4096:]+result.stderr[-4096:])
        return result

    def file(self,path,kind=False):
        row=dict(path=str(path),digest=digest(path))
        if kind:row['kind']='object'
        return row

    def compile(self,name,source):
        path=self.write(name+'.cpp',source)
        output=self.root/(name+'.o')
        self.run('compile-'+name,[*self.cross,'-c',path,'-o',output])
        return output

    def prepare(self):
        gcc=pathlib.Path('usr/lib/gcc/x86_64-linux-gnu')/self.args.gcc_version
        libc=pathlib.Path('usr/lib/x86_64-linux-gnu')
        before=[libc/'crt1.o',libc/'crti.o',gcc/'crtbeginT.o']
        after=[gcc/'crtend.o',libc/'crtn.o']
        library=[gcc/'libstdc++.a',libc/'libm.a',gcc/'libgcc.a',gcc/'libgcc_eh.a',libc/'libc.a']
        extras=[libc/'libm-2.36.a',libc/'libmvec.a']
        for path in before+after+library+extras:
            source=self.sysroot/path
            require(source.is_file(),'fixed GNU SDK file absent: '+str(source))
            target=self.sdkroot/path;target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(source,target)
        runtime=self.root/'runtime.o'
        self.run('compile-real-runtime',[*self.cross,'-c',self.nvc/'runtime/src/Runtime.cpp','-o',runtime])
        runtime_rel=pathlib.Path('usr/lib/nova/libnova_runtime.a')
        runtime_archive=self.sdkroot/runtime_rel;runtime_archive.parent.mkdir(parents=True)
        self.run('archive-runtime',[self.args.ar,'rcs',runtime_archive,runtime])
        interface=self.root/'runtime-interface.json'
        self.run('runtime-interface',[sys.executable,pathlib.Path(__file__).with_name('runtime-interface.py'),
            '--include-root',self.nvc/'include','--cxx',self.args.cxx,'--nm',self.args.nm,'--archive',runtime_archive,'--output',interface])
        self.runtime_interface=json.loads(interface.read_text())
        self.runtime_write=next(e for e in self.runtime_interface['provides'] if e['contract']['symbol']=='__nova_rt_v1_write')
        template=dict(schema=1,target=self.target,triple='x86_64-unknown-linux-gnu',**{'runtime-version':'1.0.0',
            'crt-before':[dict(path='/'+str(p)) for p in before], 'crt-after':[dict(path='/'+str(p)) for p in after],
            'libraries':[{'group':[dict(path='/'+str(p)) for p in [runtime_rel,*library]]}],
            'provides':copy.deepcopy(self.runtime_interface['provides']), 'linker-symbols':[
                dict(name=prefix+section,section=section,boundary=boundary)
                for section in ['__libc_IO_vtables','__libc_atexit'] for prefix,boundary in [('__start_','start'),('__stop_','end')]]})
        for e in template['provides']:e['archive']='/'+str(runtime_rel)
        template_path=self.write('sdk-template.json',template)
        self.sdk=self.root/'sdk.json'
        self.run('bind-gnu-sdk',[self.bin/'nvld-sdk-bind',template_path,self.sdk,self.sdkroot])
        self.native_files=[self.sdkroot/p for p in before],self.sdkroot/runtime_rel,[self.sdkroot/p for p in library if p.name!='libm.a']+[self.sdkroot/p for p in extras],[self.sdkroot/p for p in after]
        self.materials=[self.file(self.sysroot/p) for p in before+after+library+extras]
        self.materials += [self.file(self.nvc/'include/nvc/runtime/ABI.h'),self.file(self.nvc/'runtime/src/Runtime.cpp')]

    def objects(self):
        names={name:'_NV4math6native'+str(len(name))+name+'_fE' for name in ['abs','sin','cos','sqrt']}
        constants={name:'_NV4math6native'+str(len(name))+name+'_E' for name in ['PI','E']}
        declarations='\n'.join('extern "C" double '+symbol+'(double);' for symbol in names.values())
        declarations+='\nextern "C" { '+''.join('extern const double '+symbol+';' for symbol in constants.values())+' }\n'
        math_source='#include <cmath>\n'+''.join('extern "C" double '+symbol+'(double x) {return std::'+('fabs' if name=='abs' else name)+'(x);}\n' for name,symbol in names.items())
        math_source+='extern "C" {\n'+''.join('extern const double '+symbol+' = '+('3.14159265358979323846' if name=='PI' else '2.71828182845904523536')+';\n' for name,symbol in constants.items())+'}\n'
        math_raw=self.compile('math',math_source)
        provided=[function('math','native',name,symbol,['float'],'float') for name,symbol in names.items()]
        for name,symbol in constants.items():
            provided.append(entity(dict(kind='storage',package='math',module='native',owner=None,name=name),
                dict(symbol=symbol,type='float',size=8,alignment=8,writable=False)))
        main_symbol='_NV4demo3app4main_vE'
        self.main_entity=function('demo','app','main',main_symbol,[],'int')
        checks=[f'std::fabs({names["abs"]}(-3.25)-3.25)<1e-12',f'std::fabs({names["sin"]}(x)-std::sin(x))<1e-12',
            f'std::fabs({names["cos"]}(x)-std::cos(x))<1e-12',f'std::fabs({names["sqrt"]}(4.0)-2.0)<1e-12',
            f'std::fabs({constants["PI"]}-3.141592653589793)<1e-12',f'std::fabs({constants["E"]}-2.718281828459045)<1e-12']
        self.app_source='''#include "nvc/runtime/ABI.h"
#include <cmath>
#include <vector>
'''+declarations+f'''extern "C" int {main_symbol}() {{
  volatile double x=0.5;
  std::vector<double> values; values.push_back(static_cast<double>(x));
  if (!({' && '.join(checks)})) return 99;
  nova::runtime::v1::Argument arguments[2]{{}};
  arguments[0].kind=5; arguments[0].value.string={{"runtime {{}}",10}};
  arguments[1].kind=3; arguments[1].value.integer=42;
  __nova_rt_v1_write(arguments,2,1);
  return 42;
}}
int main() {{return {main_symbol}();}}
'''
        app_raw=self.compile('app',self.app_source)
        runtime_need={k:v for k,v in self.runtime_write.items() if k!='archive'}
        entry=dict(id=self.main_entity['id'],symbol=main_symbol,execution='sync',params=[],result='int',**{'c-adapter':'main'})
        app_record=self.write('app.record.json',record('demo','app',self.target,[self.main_entity],[*provided,runtime_need],entry))
        math_record=self.write('math.record.json',record('math','native',self.target,provided,[]))
        self.app,self.math=self.root/'app.bound.o',self.root/'math.bound.o'
        self.run('bind-app',[self.bin/'nvld-object-bind',app_raw,app_record,self.app])
        self.run('bind-math',[self.bin/'nvld-object-bind',math_raw,math_record,self.math])
        self.app_record=app_record
        self.request=dict(schema=1,**{'request-id':'real-gnu-runtime-cxx','operation':'link','requires':['nvc-2.0-static-link'],
            'base-dir':str(self.root),'target':self.target,'product-kind':'executable','abi':self.target['abi'],'runtime':self.target['runtime'],
            'inputs':[self.file(self.app,True),self.file(self.math,True)],'exports':[], 'outputs':{'primary':str(self.root/'program')},
            'extensions':{'nvc-2.0-static-link':{'sdk':self.file(self.sdk),'root-package':'demo','roles':['application','package'],
                'optimizations':{'alignment-scan':{'mode':'on','block-size':16},'resolution-cache':{'mode':'read-write','directory':str(self.root/'cache')}}}}})

    def link(self,name,request,expected=0,expected_exit=42):
        path=self.write(name+'.request.json',request)
        trace=self.root/(name+'.trace.json');mapping=self.root/(name+'.map.json')
        result=self.run(name,[self.bin/'nvld','--request',path,'--trace',trace,'--map',mapping],expected)
        response=json.loads(result.stdout)
        if expected:
            require(response['status']=='error' and not response['outputs'],'invalid failure response')
            return response,None,None
        require(response['status']=='ok' and not [d for d in response['diagnostics'] if d['severity']=='error'],'link did not succeed')
        image=pathlib.Path(response['outputs'][0]['path'])
        require(response['outputs'][0]['digest']==digest(image),'published digest differs')
        evidence=dict(name=name,image=self.file(image),statistics=json.loads(trace.read_text())['statistics'],executed=False)
        if self.args.runner or (sys.platform.startswith('linux') and platform.machine()=='x86_64'):
            command=([self.args.runner] if self.args.runner else [])+[str(image)]
            executed=self.run(name+'-execution',command,expected_exit)
            require('runtime 42\n' in executed.stdout,'real Runtime output differs')
            evidence['executed']=True
        self.events.append(evidence)
        return response,json.loads(trace.read_text()),json.loads(mapping.read_text())

    def check(self):
        self.prepare();self.objects()
        baseline,trace,mapping=self.link('first',self.request)
        baseline_digest=baseline['outputs'][0]['digest']
        hit,hit_trace,_=self.link('hit',self.request)
        require(hit_trace['statistics']['n2']['status']=='hit' and hit['outputs'][0]['digest']==baseline_digest,'N2 replay differs')
        off=copy.deepcopy(self.request)
        off['outputs']['primary']=str(self.root/'program-off')
        off['extensions']['nvc-2.0-static-link']['optimizations']={'alignment-scan':{'mode':'off'}}
        baseline_off,_,_=self.link('off',off)
        require(baseline_off['outputs'][0]['digest']==baseline_digest,'N1 changes output bytes')
        # Generate an actual address-sample handoff for app/math ordinary RX/R units.
        samples=[]
        for object_ in mapping['objects']:
            if object_['snapshot-path'] not in [str(self.app),str(self.math)]:continue
            for section in object_['sections']:
                flags=int(section['flags'],16)
                if flags&1:continue
                for placement in section['placements']:
                    size=int(placement['input-size'],16)
                    if placement['orderable'] and size:
                        samples.append(dict(address=placement['address'],length=min(size,64),kind='code' if flags&4 else 'readonly'))
        require(samples,'no current orderable sample units')
        sample_path=self.write('samples.json',{'schema':1,'target':'x86_64-unknown-linux-gnu','image-digest':mapping['image']['digest'],
            'phases':[{'id':'startup','weight':1,'page-budget':3,'samples':samples}]})
        profile=self.root/'profile.json'
        self.run('profile-import',[self.bin/'nvld-profile-import',self.root/'first.map.json',sample_path,profile])
        joint=copy.deepcopy(self.request);joint['outputs']['primary']=str(self.root/'program-joint')
        joint['extensions']['nvc-2.0-static-link']['optimizations']['resolution-cache']['mode']='off'
        joint['extensions']['nvc-2.0-static-link']['optimizations']['startup-order']={'mode':'joint','profile':self.file(profile),'candidate-budget':8}
        _,joint_trace,_=self.link('joint',joint)
        require(joint_trace['statistics']['n3']['evaluated']<=8,'N3 exceeded candidate budget')
        # Current ABI must still be checked even when resolution controls are unchanged.
        altered=copy.deepcopy(json.loads(self.app_record.read_text()))
        need=next(e for e in altered['needs'] if e['identity']['name']=='sin')
        need['contract']['cc']='incompatible-calling-contract'
        need['contract-digest']='sha256:'+hashlib.sha256(jcs(need['contract'])).hexdigest()
        broken=self.write('app-bad.record.json',altered)
        raw=self.root/'app.o';bound=self.app
        # Keep the same occurrence path: path changes intentionally invalidate N2.
        self.run('bind-bad-abi',[self.bin/'nvld-object-bind',raw,broken,bound])
        bad=copy.deepcopy(self.request);bad['inputs'][0]=self.file(bound,True)
        self.link('bad-abi',bad,4)
        failed=json.loads((self.root/'bad-abi.trace.json').read_text())
        require(failed['failed-phase']=='abi' and failed['statistics']['n2']['status']=='hit', 'failure trace lost current cache/ABI boundary')
        require(digest(self.root/'program')==baseline_digest,'ABI failure changed old output')
        evidence={'schema':1,'scope':'real-GNU-Runtime-Cxx-closure-correctness-not-benchmark', 'host':platform.platform(),
            'target':'x86_64-unknown-linux-gnu','materials':self.materials,
            'runtime-interface':self.file(self.root/'runtime-interface.json'),'checks':self.events,
            'producer-scope':'explicit C++ caller/math ABI fixture; not NVC semantic record generation or language-level uni',
            'tool-identities':[self.file(self.bin/name) for name in ['nvld','nvld-object-bind','nvld-sdk-bind','nvld-profile-import']]}
        self.write('evidence.json',evidence)
        print(json.dumps(dict(success=True,checks=len(self.events),executed=all(e['executed'] for e in self.events),evidence=str(self.root/'evidence.json'))))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['sysroot','nvc-root','cxx','ar','nm','nvld-bin','work-dir']:
        parser.add_argument('--'+name,required=True)
    parser.add_argument('--gcc-version',default='12')
    parser.add_argument('--runner')
    args=parser.parse_args()
    Check(args).check()


if __name__=='__main__':
    try:main()
    except (ValueError,KeyError,OSError,subprocess.SubprocessError) as error:
        print(json.dumps(dict(success=False,error=str(error))))
        raise SystemExit(2)
