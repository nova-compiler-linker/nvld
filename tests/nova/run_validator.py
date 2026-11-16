import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-abi-') as temp:
    root=pathlib.Path(temp)
    subprocess.run([sys.argv[2],'emit',str(root)],check=True)
    def obj(name,body,record=None):
        source='.text\n'+body+'\n.section .note.GNU-stack,"",@progbits\n'
        if record:
            source+='\n.section .nova.abi,"",@progbits\n.incbin "'+str(root/record)+'"\n'
        src=root/(name+'.s');src.write_text(source)
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(root/(name+'.o'))],check=True)
    obj('crt','.globl _start\n.type _start,@function\n_start: call main\nmov %eax,%edi\nmov $60,%eax\nsyscall')
    obj('app','.globl main,_NV4demo3app4main_vE\n.type main,@function\n.type _NV4demo3app4main_vE,@function\nmain: jmp _NV4demo3app4main_vE\n_NV4demo3app4main_vE: call _NV4demo3lib4help_vE\nret','app.abi')
    for variant in ['a','b','c','missing','wrong']:
        body='.globl _NV4demo3lib4help_vE\n.type _NV4demo3lib4help_vE,@function\n_NV4demo3lib4help_vE: mov $42,%eax\nret'
        if variant=='c':
            body+='\n.globl _NV4demo3lib6unused_vE\n.type _NV4demo3lib6unused_vE,@function\n_NV4demo3lib6unused_vE: ret'
        obj('lib-'+variant,body,'lib-'+variant+'.abi')
    subprocess.run([sys.argv[2],'run',str(root)],check=True)
