import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-startup-') as temp:
    root=pathlib.Path(temp)
    src=root/'input.s'
    text='.section .fini,"ax",@progbits\n.globl _start\n.type _start,@function\n_start: ret\n'
    for prefix,flags in [('text.c','ax'),('rodata.d','a')]:
        for i in range(4):
            text+=f'.section .{prefix}{i},"{flags}",@progbits\n.p2align 11\n.zero 2048\n'
    text+='.section .note.GNU-stack,"",@progbits\n'
    src.write_text(text)
    obj=root/'input.o'
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(obj)],check=True)
    subprocess.run([sys.argv[2],str(obj)],check=True)
