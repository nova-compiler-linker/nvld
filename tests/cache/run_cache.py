import pathlib
import subprocess
import sys
import shutil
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
    obj('app-weak','.text\n.globl _start\n_start: ret\n.data\n.weak optional\n.quad optional')
    other=obj('other' ,'.text\n.globl declined\ndeclined: ret')
    selected=obj('selected','.text\n.globl selected\nselected: mov $7,%eax\nret')
    replacement=obj('replacement','.text\n.globl selected\nselected: mov $9,%eax\nret')
    weak=obj('weak','.text\n.weak selected\nselected: ret')
    for name,members in [('A.a',[other]),('B.a',[selected]),('A-new.a',[other,replacement]),('A-weak.a',[weak])]:
        subprocess.run([sys.argv[2],'rcs',str(root/name),*(str(m) for m in members)],check=True)

    shutil.copyfile(root/'B.a',root/'B-original.a')
    edits=root/'edits';edits.mkdir()
    edited_source=edits/'selected.s';edited_object=edits/'selected.o'
    edited_source.write_text('.text\n.globl selected\nselected: mov $11,%eax\nret\n.section .note.GNU-stack,"",@progbits\n')
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(edited_source),'-o',str(edited_object)],check=True)
    subprocess.run([sys.argv[2],'rcs',str(root/'B-edited.a'),str(edited_object)],check=True)
    lying=(root/'A.a').read_bytes().replace(b'declined\0',b'selected\0',1)
    (root/'A-lying.a').write_bytes(lying)
    promoted=edits/'other.o';shutil.copyfile(replacement,promoted)
    subprocess.run([sys.argv[2],'rcs',str(root/'A-promoted.a'),str(promoted)],check=True)
    subprocess.run([sys.argv[3],str(root)],check=True)
