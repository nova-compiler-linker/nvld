import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-elf-') as temp:
    root = pathlib.Path(temp)
    source = root / 'fixture.cpp'
    source.write_text('extern int external();\nthread_local int tls_value=3;\nint bss[16];\ntemplate<class T> T twice(T x){return x+x;}\nint main(){return twice(external())+tls_value+bss[0];}\n')
    obj = root / 'fixture.o'
    subprocess.run([sys.argv[1], '--target=x86_64-unknown-linux-gnu', '-ffunction-sections', '-fdata-sections', '-c', str(source), '-o', str(obj)],check=True)
    subprocess.run([sys.argv[2], str(obj)],check=True)
