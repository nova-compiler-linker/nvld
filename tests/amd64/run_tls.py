import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-tls-') as temp:
    root=pathlib.Path(temp)
    src=root/'tls.c'
    src.write_text('__thread int value; int *get(void){return &value;}\n')
    cases=[('gd',[]),('gd-indirect',['-fno-plt']),('ld',['-ftls-model=local-dynamic']),('ld-indirect',['-ftls-model=local-dynamic','-fno-plt'])]
    for name,flags in cases:
        obj=root/(name+'.o')
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-O2','-fPIC',*flags,'-c',str(src),'-o',str(obj)],check=True)
        subprocess.run([sys.argv[2],str(obj),'ld' if name.startswith('ld') else 'gd'],check=True)
    asm=root/'desc.s'
    asm.write_text('.text\n.globl get\nget:\nleaq value@TLSDESC(%rip),%rax\ncall *value@TLSCALL(%rax)\nret\n.section .tbss,"awT",@nobits\n.globl value\nvalue: .zero 4\n')
    obj=root/'desc.o'
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(asm),'-o',str(obj)],check=True)
    subprocess.run([sys.argv[2],str(obj),'desc'],check=True)
