"""Build a production-HLE fixture; never boot or send input to the game."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
compiler = '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++'

def wsl(path):
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]

processes = subprocess.check_output([
    'powershell', '-NoProfile', '-Command',
    "Get-Process | Where-Object { $_.ProcessName -match 'sp2-v552|pipeline-native-driver' } | Select-Object -ExpandProperty Id"
], text=True)
if processes.strip():
    raise SystemExit('Close the active game normally before compiling this fixture; no process was stopped.')

scratch = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
with tempfile.TemporaryDirectory(prefix='sp2-romfs-mods-', dir=scratch) as directory:
    binary = Path(directory) / 'romfs-mods-test.exe'
    build = subprocess.run(['wsl', '--', compiler, '-std=c++20', '-O2', '-static',
                    '-DNX_SHADERS_STANDALONE', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    '-I' + wsl(root / 'runtime/include'), '-I' + wsl(root / 'runtime/src'),
                    wsl(Path(__file__).with_name('romfs-mods-test.cpp')),
                    wsl(root / 'runtime/src/romfs_mods.cpp'),
                    wsl(root / 'runtime/src/nvn/nvn_shaders.cpp'),
                    wsl(root / 'runtime/src/nvn/nvn_spirv_reflect.cpp'), '-o', wsl(binary)],
                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if build.returncode:
        raise SystemExit(build.stdout + build.stderr)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('NX_') and k.upper() != 'RECOMPLAUNCHER_DATA'}
    env['NX_TEST_DATA'] = str(Path(directory) / 'data')
    for fast in ('0', '1'):
        env['NX_FS_METADATA_FAST'] = fast
        env['NX_TEST_DATA'] = str(Path(directory) / ('data-' + fast))
        subprocess.run([str(binary)], env=env, timeout=30, check=True)
    def identity():
        return subprocess.check_output([str(binary), 'identity'], env=env, text=True, timeout=30).strip()
    first = identity()
    asset = Path(env['NX_TEST_DATA']) / 'mods/10-low/romfs/Map/shared.bin'
    stat = asset.stat()
    asset.write_bytes(b'LOW')  # Same size and timestamp, different bytes.
    os.utime(asset, ns=(stat.st_atime_ns, stat.st_mtime_ns))
    assert identity() != first, 'Changed mod bytes must invalidate the graphics cache'
    env['NX_MODS_ROOT'] = str(Path(directory) / 'missing-mods')
    assert identity() == '', 'No mods must retain the original cache identity'
    print('PASS mod-byte cache invalidation and no-mod identity')
    del env['NX_MODS_ROOT']
    data = Path(env['NX_TEST_DATA'])
    link = data / 'mods/90-high/atmosphere/contents/01003BC0000A0000/romfs/escape'
    subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(data / 'outside')],
                   check=True, capture_output=True)
    try:
        subprocess.run([str(binary), 'escape-check'], env=env, timeout=30, check=True)
    finally:
        os.rmdir(link)  # Remove this fixture junction only; never traverse its target.
