import hashlib
import json
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
clang, test, tool = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix='nvld-object-bind-') as temp:
    root = pathlib.Path(temp)
    source, obj, record = root/'app.s', root/'app.o', root/'record.json'
    source.write_text('''.text
.globl _NV4demo3app4main_vE
.type _NV4demo3app4main_vE,@function
_NV4demo3app4main_vE:
mov $42,%eax
ret
.size _NV4demo3app4main_vE,.-_NV4demo3app4main_vE
.globl main
.type main,@function
main:
jmp _NV4demo3app4main_vE
.size main,.-main
.section .note.GNU-stack,"",@progbits
''')
    subprocess.run([clang,'--target=x86_64-unknown-linux-gnu','-c',str(source),'-o',str(obj)],check=True)
    subprocess.run([test,str(obj),str(record)],check=True)
    output=root/'bound.o'
    def invoke(input=obj, destination=output, expected=0):
        result=subprocess.run([tool,str(input),str(record),str(destination)],text=True,capture_output=True)
        assert result.returncode==expected,(result.stdout,result.stderr)
        return json.loads(result.stdout)
    result=invoke()
    data=output.read_bytes()
    assert result['digest']=='sha256:'+hashlib.sha256(data).hexdigest()
    assert not result['already-bound']
    assert not output.stat().st_mode & 0o111
    # Independent ELF table walk checks the actual attached canonical frame.
    offset=struct.unpack_from('<Q',data,40)[0]
    count,names=struct.unpack_from('<HH',data,60)
    string_header=struct.unpack_from('<IIQQQQIIQQ',data,offset+names*64)
    strings=data[string_header[4]:string_header[4]+string_header[5]]
    found=[]
    for i in range(count):
        h=struct.unpack_from('<IIQQQQIIQQ',data,offset+i*64)
        name=strings[h[0]:strings.index(b'\0',h[0])].decode()
        if name=='.nova.abi':
            frame=data[h[4]:h[4]+h[5]]
            assert h[1:4]==(1,0,0) and h[8]==1
            assert frame[:8]==b'NOVAABI1' and struct.unpack_from('<Q',frame,8)[0]==len(frame)-48
            assert frame[16:48]==hashlib.sha256(frame[48:]).digest()
            assert json.loads(frame[48:])==json.loads(record.read_text())
            found.append(i)
    assert len(found)==1
    again=root/'again.o'
    assert invoke(output,again)['already-bound'] and again.read_bytes()==data
    link=root/'alias.o'
    os.link(obj,link)
    assert invoke(destination=link,expected=2)['status']=='error'
    assert link.read_bytes()==obj.read_bytes()
    declarations=json.loads(record.read_text())
    for row in declarations['provides']:
        row.pop('id');row.pop('contract-digest')
    declarations['extensions']['nvc-2.0-static-link']['entry']['id']=declarations['provides'][0]['identity']
    draft=root/'declarations.json';draft.write_text(json.dumps(declarations))
    declared=root/'declared.o'
    completed=subprocess.run([tool,'--declarations',str(obj),str(draft),str(declared)],text=True,capture_output=True)
    assert completed.returncode==0,(completed.stdout,completed.stderr)
    assert declared.read_bytes()==data
    before=output.read_bytes()
    record.write_text('{}')
    assert invoke(expected=4)['status']=='error' and output.read_bytes()==before
print('passed')
