import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-cache-semantics-') as temp:
    root=pathlib.Path(temp)
    def obj(name,text):
        src=root/(name+'.s');out=root/(name+'.o')
        src.write_text(text+'\n.section .note.GNU-stack,"",@progbits\n')
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(out)],check=True)
        return out
    obj('common','.text\n.globl _start\n_start: ret\n.comm shared,4,4')
    obj('common-more','.comm shared,32,16')
    strong=obj('common-strong','.data\n.globl shared\n.type shared,@object\nshared: .quad 42')
    subprocess.run([sys.argv[2],'rcs',str(root/'common.a'),str(strong)],check=True)
    obj('comdat-app','.text\n.globl _start\n_start: call foo\nret')
    group='.section .text.foo,"axG",@progbits,signature,comdat\n.globl foo\n.type foo,@function\nfoo: '
    obj('group-a',group+'ret\n.section .rodata.link,"ao",@progbits,.text.foo\n.quad foo')
    obj('group-b',group+'call missing\nret\n.section .rodata.link,"ao",@progbits,.text.foo\n.quad missing_link')
    obj('cycle-app','.text\n.globl _start\n_start: call b\nret')
    a=obj('cycle-a','.text\n.globl a\na: ret')
    b=obj('cycle-b','.text\n.globl b\nb: call a\nret')
    for name,member in [('G1.a',a),('G2.a',b)]:
        subprocess.run([sys.argv[2],'rcs',str(root/name),str(member)],check=True)
    obj('tls-gd','.text\n.globl _start\n.type _start,@function\n_start:\ndata16\nleaq value@TLSGD(%rip),%rdi\ndata16\ndata16\nrex64\ncall __tls_get_addr@PLT\nret\n.section .tbss,"awT",@nobits\n.globl value\n.type value,@tls_object\nvalue: .zero 4')
    subprocess.run([sys.argv[3],str(root)],check=True)
