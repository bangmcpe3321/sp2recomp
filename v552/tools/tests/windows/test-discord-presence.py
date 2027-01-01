"""Build and run production IPC against a simulated pipe, never Discord or gameplay."""
from pathlib import Path
import os,subprocess,tempfile
root=Path(__file__).resolve().parents[3]
compiler='/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++'
def wsl(path):return '/mnt/'+path.drive[0].lower()+path.as_posix()[2:]
with tempfile.TemporaryDirectory(prefix='sp2-discord-presence-') as directory:
    binary=Path(directory)/'presence-test.exe'
    subprocess.run(['wsl','--',compiler,'-std=c++20','-O2','-static',
                    '-I'+wsl(root/'runtime/include'),'-I'+wsl(root/'runtime/src'),
                    wsl(Path(__file__).with_name('discord-presence-test.cpp')),'-o',wsl(binary)],check=True)
    env={k:v for k,v in os.environ.items() if not k.upper().startswith('NX_')}
    subprocess.run([str(binary)],env=env,timeout=20,check=True)
