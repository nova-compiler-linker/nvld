import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-resource-') as temp:
    root=pathlib.Path(temp)
    src=root/'resource.s'
    src.write_text('''
.text
.globl _start
.type _start,@function
_start:
.cfi_startproc
  mov value@GOTPCREL(%rip),%rax
  mov value@GOTPCREL(%rip),%rcx
  mov tlsvalue@GOTTPOFF(%rip),%rax
  data16
  leaq tlsvalue@TLSGD(%rip),%rdi
  data16
  data16
  rex64
  call __tls_get_addr@PLT
  call dispatch
  ret
.cfi_endproc
.type resolver,@function
resolver: ret
.globl dispatch
.type dispatch,@gnu_indirect_function
.set dispatch,resolver
.data
.globl value
.type value,@object
value: .quad 7
.comm shared,64,32
.section .tbss,"awT",@nobits
.globl tlsvalue
.type tlsvalue,@tls_object
tlsvalue: .zero 8
.section .init_array.00200,"aw",@init_array
.p2align 3
.quad _start
.section .init_array.00100,"aw",@init_array
.p2align 3
.quad _start
.section .note.GNU-stack,"",@progbits
''')
    obj=root/'resource.o'
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(obj)],check=True)
    subprocess.run([sys.argv[2],str(obj)],check=True)
