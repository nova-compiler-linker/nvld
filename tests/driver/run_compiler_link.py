"""Protocol builder + ordinary self-contained NVLD session, using a fixture SDK."""
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import tempfile
clang, fixture, binder, sdk_binder, linker=sys.argv[1:]
with tempfile.TemporaryDirectory(prefix='nvld-compiler-link-') as temporary:
    root=pathlib.Path(temporary)
    def assemble(name,text):
        source=root/(name+'.s');source.write_text(text)
        obj=root/(name+'.o')
        subprocess.run([clang,'--target=x86_64-unknown-linux-gnu','-c',str(source),'-o',str(obj)],check=True)
        return obj
    app=assemble('app','.text\n.globl main\n.type main,@function\nmain: jmp _NV4demo3app4main_vE\n.globl _NV4demo3app4main_vE\n.type _NV4demo3app4main_vE,@function\n_NV4demo3app4main_vE: mov $42,%eax; ret\n')
    crt=assemble('crt','.text\n.globl _start\n.type _start,@function\n_start: call main; mov %eax,%edi; mov $60,%eax; syscall\n')
    record=root/'record.json';subprocess.run([fixture,str(app),str(record)],check=True)
    bound=root/'bound.o';subprocess.run([binder,str(app),str(record),str(bound)],check=True,capture_output=True)
    target=json.loads(record.read_text())['target']
    template=root/'template.json';sdk=root/'sdk.json';program=root/'program'
    template.write_text(json.dumps({'schema':1,'target':target,'triple':'x86_64-unknown-linux-gnu','runtime-version':'1.0.0',
        'crt-before':[{'path':str(crt)}],'crt-after':[],'libraries':[],'provides':[],'linker-symbols':[]}))
    subprocess.run([sdk_binder,str(template),str(sdk)],check=True,capture_output=True)
    command=[linker,'--sdk',str(sdk),'--root-package','demo','--output',str(program),'--application',str(bound)]
    def run(args=(),expected=0):
        result=subprocess.run([*command,*args],text=True,capture_output=True)
        assert result.returncode==expected,(result.stdout,result.stderr)
        return json.loads(result.stdout)
    request=run(['--print-request'])
    assert request['extensions']['nvc-2.0-static-link']['roles']==['application']
    assert request['inputs'][0]['digest']=='sha256:'+hashlib.sha256(bound.read_bytes()).hexdigest()
    assert not program.exists()
    assert run(['--check-output',str(root/'future.o')])['checked-outputs']==1 and not program.exists()
    assert run(['--check-output',str(crt)],2)['status']=='error'
    sdk_alias=root/'sdk-alias';os.link(crt,sdk_alias)
    assert run(['--check-output',str(sdk_alias)],2)['status']=='error'
    assert run(['--check-output',str(root/'future.o'),'--print-request'],2)['status']=='error'
    cache=root/'cache';trace=root/'trace.json';map_file=root/'map.json'
    opts=['--cache-directory',str(cache),'--trace',str(trace),'--map',str(map_file),'--alignment-scan','on','--threads','2']
    assert run(opts)['status']=='ok'
    first=program.read_bytes();assert first[:4]==b'\x7fELF'
    assert run(opts)['status']=='ok' and program.read_bytes()==first
    assert json.loads(trace.read_text())['statistics']['n2']['status']=='hit'
    assert run(['--alignment-scan','wrong'],2)['status']=='error' and program.read_bytes()==first
    assert run(['--threads','0'],2)['status']=='error'
    alias=root/'alias';os.link(bound,alias)
    assert run(['--output',str(alias)],2)['status']=='error' # duplicate singleton option
    # A separately constructed request must also protect physical aliases.
    rejected=subprocess.run([linker,'--sdk',str(sdk),'--root-package','demo','--output',str(alias),'--application',str(bound)],capture_output=True)
    assert rejected.returncode==2 and alias.read_bytes()==bound.read_bytes()
    native=subprocess.run([linker,'--sdk',str(sdk),'--root-package','demo','--output',str(program),'--native',str(bound)],capture_output=True)
    assert native.returncode==2 and program.read_bytes()==first,(native.returncode,native.stdout,native.stderr)
    if sys.platform.startswith('linux'):
        assert subprocess.run([str(program)]).returncode==42
print('explicit compiler request, cache replay, role validation and atomic output checks passed')
