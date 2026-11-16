import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
clang, ar, nm, binder, generator, object_test, object_binder = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix='nvld-runtime-interface-') as temporary:
    root=pathlib.Path(temporary)
    include=root/'include/nvc/runtime';include.mkdir(parents=True)
    header=include/'ABI.h'
    header.write_text('''#pragma once
#include <cstdint>
#include <cstddef>
namespace nova::runtime::v1 {
inline constexpr unsigned abi_version=1;
struct String {const char* data; std::int64_t length;};
struct Argument; struct Task; struct Scope; struct Borrow;
using Resume=void(*)(void*);
}
#define NOVA_RUNTIME_NAME(name) __nova_rt_v1_##name
extern "C" {
bool NOVA_RUNTIME_NAME(poll)(nova::runtime::v1::String value,bool flag);
nova::runtime::v1::String NOVA_RUNTIME_NAME(format)(const nova::runtime::v1::Argument* args,std::int32_t count);
void __nova_exit(std::int32_t status);
}
''')
    assembly=root/'runtime.s'
    names=['__nova_rt_v1_poll','__nova_rt_v1_format','__nova_exit']
    assembly.write_text('.text\n'+''.join('.globl '+n+'\n.type '+n+',@function\n'+n+': ret\n' for n in names))
    obj=root/'runtime.o'
    subprocess.run([clang,'--target=x86_64-unknown-linux-gnu','-c',str(assembly),'-o',str(obj)],check=True)
    archive=root/'runtime.a'
    subprocess.run([ar,'rcs',str(archive),str(obj)],check=True)
    output=root/'interface.json'
    def generate(expected=0,destination=output):
        result=subprocess.run([sys.executable,generator,'--include-root',str(root/'include'),'--cxx',clang,
            '--nm',nm,'--archive',str(archive),'--output',str(destination)],text=True,capture_output=True)
        assert result.returncode==expected,(result.stdout,result.stderr)
        return json.loads(result.stdout)
    generated=generate()
    assert generated['success'] and generated['entities']==3
    value=json.loads(output.read_text())
    assert value['header-digest']=='sha256:'+hashlib.sha256(header.read_bytes()).hexdigest()
    entities={e['contract']['symbol']:e for e in value['provides']}
    poll=entities['__nova_rt_v1_poll']['contract']['physical']
    assert [p['type'] for p in poll['params']]==['ptr','i64','i1']
    assert poll['params'][2]['attributes']==['zeroext'] and poll['result']==dict(type='i1',attributes=['zeroext'])
    assert entities['__nova_rt_v1_format']['contract']['physical']['result']['type']=={'struct':['ptr','i64']}
    target={'profile':'x86_64-linux-gnu','os':'linux','arch':'x86_64','environment':'gnu','cpu-features':[],
        'minimum-os':'4.19','minimum-libc':'2.36','abi':'nvc-nova-2.0-elf-v1',
        'runtime':{'family':'nova-runtime-v1','minimum-version':'1.0.0'}}
    template={'schema':1,'target':target,'triple':'x86_64-unknown-linux-gnu','runtime-version':'1.0.0',
        'crt-before':[],'crt-after':[],'libraries':[{'path':str(archive.resolve())}],'provides':value['provides'],'linker-symbols':[]}
    config=root/'sdk-template.json';config.write_text(json.dumps(template))
    bound=root/'sdk.json'
    result=subprocess.run([binder,str(config),str(bound)],text=True,capture_output=True)
    assert result.returncode==0,(result.stdout,result.stderr)
    assert len(json.loads(bound.read_text())['provides'])==3
    # Compiler declarations consume only explicitly verified Runtime providers.
    app=root/'app.s';app_obj=root/'app.o';record=root/'record.json'
    app.write_text('.text\n'+''.join('.globl '+n+'\n.type '+n+',@function\n'+n+': ret\n' for n in ['main','_NV4demo3app4main_vE']))
    subprocess.run([clang,'--target=x86_64-unknown-linux-gnu','-c',str(app),'-o',str(app_obj)],check=True)
    subprocess.run([object_test,str(app_obj),str(record)],check=True)
    declarations=json.loads(record.read_text())
    declarations['extensions']['nvc-2.0-static-link']['runtime-requirements']=[
        {'symbol':'__nova_rt_v1_poll','physical':poll}]
    record.write_text(json.dumps(declarations));bound_obj=root/'bound.o'
    command=[object_binder,'--declarations','--runtime-interface',str(output),str(app_obj),str(record)]
    result=subprocess.run([*command,str(bound_obj)],text=True,capture_output=True)
    assert result.returncode==0,(result.stdout,result.stderr)
    old=bound_obj.read_bytes()
    # A different physical call signature must fail without replacing the object.
    declarations['extensions']['nvc-2.0-static-link']['runtime-requirements'][0]['physical']={'params':[],'result':{'type':'void','attributes':[]}}
    record.write_text(json.dumps(declarations))
    assert subprocess.run([*command,str(bound_obj)],capture_output=True).returncode==4
    assert bound_obj.read_bytes()==old
    # Archive snapshots are verified even when the requested interface is valid.
    declarations['extensions']['nvc-2.0-static-link']['runtime-requirements'][0]['physical']=poll
    record.write_text(json.dumps(declarations))
    archive_bytes=archive.read_bytes();archive.write_bytes(archive_bytes+b'changed')
    assert subprocess.run([*command,str(bound_obj)],capture_output=True).returncode==4
    assert bound_obj.read_bytes()==old
    archive.write_bytes(archive_bytes)
    assert subprocess.run([*command,str(archive)],capture_output=True).returncode==2
    assert archive.read_bytes()==archive_bytes
    before=output.read_bytes()
    assert generate()['success'] and output.read_bytes()==before
    assert not generate(2,archive)['success']
    # A new declaration without the actual definition is rejected, preserving old metadata.
    header.write_text(header.read_text().replace('void __nova_exit','void NOVA_RUNTIME_NAME(missing)();\nvoid __nova_exit'))
    assert not generate(2)['success'] and output.read_bytes()==before
print('passed')
