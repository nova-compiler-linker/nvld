import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-archive-') as temp:
    root=pathlib.Path(temp)
    source=root/'a.s'
    source.write_text('.text\n.globl answer\nanswer: mov $42,%eax\nret\n')
    for suffix in ('', 'x', 'xy'):
        objects=[root/('a_very_long_archive_member_file_name'+suffix+'.o'),root/'b.o']
        for obj in objects:
            subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(source),'-o',str(obj)],check=True)
        archive=root/('fixture'+suffix+'.a')
        subprocess.run([sys.argv[2],'rcs',str(archive),*(str(o) for o in objects)],check=True)
        subprocess.run([sys.argv[3],str(archive)],check=True)
