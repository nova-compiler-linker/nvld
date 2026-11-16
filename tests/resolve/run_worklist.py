import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-worklist-') as temp:
    root=pathlib.Path(temp)
    def obj(name,text):
        src=root/(name+'.s');out=root/(name+'.o')
        src.write_text(text+'\n.section .note.GNU-stack,"",@progbits\n')
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(out)],check=True)
        return out
    obj('app','.text\n.globl _start\n_start: call f0\nret')
    members=[]
    for i in range(72):
        text=f'.text\n.globl f{i}\nf{i}: '
        text+=(f'call f{i+1}\nret' if i<71 else 'ret')
        for j in range(8):
            text+=f'\n.globl spare_{i}_{j}\n.set spare_{i}_{j},f{i}'
        members.append(obj(f'member-{i:03}',text))
    subprocess.run([sys.argv[2],'rcs',str(root/'chain.a'),*(str(m) for m in members)],check=True)
    subprocess.run([sys.argv[3],str(root)],check=True)
