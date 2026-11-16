import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-resolution-') as temp:
    root=pathlib.Path(temp)
    def obj(name,text):
        src=root/(name+'.s');src.write_text(text+'\n.section .note.GNU-stack,"",@progbits\n')
        out=root/(name+'.o')
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(out)],check=True)
        return out
    def archive(name,*objects):
        subprocess.run([sys.argv[2],'rcs',str(root/name),*(str(o) for o in objects)],check=True)
    obj('app','.text\n.globl _start\n_start: call b\nret')
    a=obj('a','.text\n.globl a\na: ret')
    b=obj('b','.text\n.globl b\nb: call a\nret')
    archive('A.a',a);archive('B.a',b)
    obj('weak-app','.text\n.globl _start\n_start: ret\n.data\n.weak optional\n.quad optional')
    optional=obj('optional','.text\n.globl optional\noptional: ret')
    archive('optional.a',optional)
    obj('comdat-app','.text\n.globl _start\n_start: call foo\nret')
    group='.section .text.foo,"axG",@progbits,signature,comdat\n.globl foo\nfoo: '
    obj('comdat-a',group+'ret')
    obj('comdat-b',group+'call missing\nret')
    obj('duplicate','.text\n.globl foo\nfoo: ret')
    obj('common-app','.text\n.globl _start\n_start: ret\n.comm shared,4,4')
    data=obj('data','.data\n.globl shared\n.type shared,@object\nshared: .long 7')
    archive('common.a',data)
    obj('stale-app','.text\n.globl _start\n_start: call foo\ncall bar\nret')
    both=obj('both','.text\n.globl foo,bar\nfoo: ret\nbar: ret')
    later=obj('later','.text\n.globl bar\nbar: ret')
    archive('stale.a',both,later)
    obj('tls-app','.text\n.globl _start\n_start:\ndata16\nleaq value@TLSGD(%rip),%rdi\ndata16\ndata16\nrex64\ncall __tls_get_addr@PLT\nret\n.section .tbss,"awT",@nobits\n.globl value\nvalue: .zero 4')
    subprocess.run([sys.argv[3],str(root)],check=True)
