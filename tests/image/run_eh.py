import pathlib
import subprocess
import sys
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-eh-') as temp:
    root=pathlib.Path(temp)
    src=root/'input.cpp'
    src.write_text('extern int may_throw();\nstruct Cleanup { ~Cleanup(); };\nint work(){ Cleanup c; return may_throw(); }\n')
    obj=root/'input.o'
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-fexceptions','-ffunction-sections','-c',str(src),'-o',str(obj)],check=True)
    subprocess.run([sys.argv[2],str(obj)],check=True)
