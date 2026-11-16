import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-inspector-') as temp:
    root=pathlib.Path(temp)
    src=root/'input.s'
    src.write_text('''.text
.globl _start
_start: mov $60,%rax
xor %rdi,%rdi
syscall
.data
.quad _start
.bss
.zero 64
.section .note.GNU-stack,"",@progbits
''')
    obj=root/'input.o'; out=root/'reference'
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(obj)],check=True)
    subprocess.run([sys.argv[2],'-static','--image-base=0x400000','-o',str(out),str(obj)],check=True)
    subprocess.run([sys.argv[3],str(out)],check=True)
