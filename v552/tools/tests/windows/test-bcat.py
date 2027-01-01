"""Compile/test only the production BCAT handlers. Never launch the game."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
def wsl(path):
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]

processes = subprocess.check_output([
    'powershell', '-NoProfile', '-Command',
    "Get-Process | Where-Object { $_.ProcessName -match 'sp2-v552|pipeline-native-driver' } | Select-Object -ExpandProperty Id"
], text=True)
if processes.strip():
    raise SystemExit('Close the active game normally before compiling; no process was stopped.')

scratch = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
with tempfile.TemporaryDirectory(prefix='sp2-bcat-', dir=scratch) as directory:
    binary = Path(directory) / 'bcat-test.exe'
    build = subprocess.run([
        'wsl', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
        '-std=c++20', '-O2', '-static', '-I' + wsl(root / 'runtime/include'),
        '-I' + wsl(root / 'runtime/src'), wsl(Path(__file__).with_name('bcat-test.cpp')),
        '-lbcrypt', '-o', wsl(binary)
    ], capture_output=True, text=True)
    if build.returncode:
        raise SystemExit(build.stdout + build.stderr)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('NX_') and k.upper() != 'RECOMPLAUNCHER_DATA'}
    subprocess.run([str(binary), 'disabled'], env=env, check=True, timeout=30)
    data = Path(directory) / 'delivery'
    data.mkdir()
    env['NX_BCAT_ROOT'] = str(data)
    subprocess.run([str(binary), 'fixture'], env=env, check=True, timeout=30)
    outside = Path(directory) / 'outside'
    outside.mkdir()
    (outside / 'secret').write_bytes(b'never exposed')
    link = data / 'escape'
    subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(outside)], check=True, capture_output=True)
    try:
        subprocess.run([str(binary), 'escape'], env=env, check=True, timeout=30)
    finally:
        os.rmdir(link)
