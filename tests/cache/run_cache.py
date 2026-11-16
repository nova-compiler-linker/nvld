import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-cache-') as temp:
    root=pathlib.Path(temp)
    def obj(name,text):
        src=root/(name+'.s');out=root/(name+'.o')
        src.write_text(text+'\n.section .note.GNU-stack,"",@progbits\n')
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(out)],check=True)
        return out
    app=obj('app','.text\n.globl _start\n_start: call selected\nret')
    obj('app-edited','.text\n.globl _start\n_start: nop\ncall selected\nret')
    other=obj('other','.text\n.globl unused\nunused: ret')
    selected=obj('selected','.text\n.globl selected\nselected: mov $7,%eax\nret')
    replacement=obj('replacement','.text\n.globl selected\nselected: mov $9,%eax\nret')
    weak=obj('weak','.text\n.weak selected\nselected: ret')
    for name,members in [('A.a',[other]),('B.a',[selected]),('A-new.a',[other,replacement]),('A-weak.a',[weak])]:
        subprocess.run([sys.argv[2],'rcs',str(root/name),*(str(m) for m in members)],check=True)
    subprocess.run([sys.argv[3],str(root)],check=True)
