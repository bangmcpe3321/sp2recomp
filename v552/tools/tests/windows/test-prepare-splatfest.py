"""Synthetic local-data checks only. No compiler, game or downloaded assets."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
from unittest.mock import patch

tool = Path(__file__).resolve().parents[2] / 'prepare-splatfest.py'
spec = importlib.util.spec_from_file_location('prepare_splatfest', tool)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def rejected(source, destination, exception):
    try:
        module.prepare(source, destination)
    except exception:
        return
    raise AssertionError('Invalid preparation was accepted')


scratch = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
with tempfile.TemporaryDirectory(prefix='sp2-fes-prepare-', dir=scratch) as directory:
    root = Path(directory)
    source = root / 'event'
    source.mkdir()
    (source / 'Festival.byaml').write_bytes(b'YB\x02\x00' + bytes(12))
    for name in ('HapTexture.bfres', 'IconTexture.bfres', 'PanelTexture.bfres', 'Fld_Deli_Octa01.szs',
                 'Fld_Deli_Octa24_Vss.bprm', 'Grf_Deli_Fes.Nin_NX_NVN.szs'):
        (source / name).write_bytes(name.encode('ascii'))
    before = {path.name: path.read_bytes() for path in source.iterdir()}
    destination = module.prepare(source, root / 'delivery')
    assert {path.name: path.read_bytes() for path in (destination / 'fesdata').iterdir()} == before
    assert {path.name: path.read_bytes() for path in source.iterdir()} == before
    rejected(source, destination, FileExistsError)
    rejected(source, source / 'nested', ValueError)
    assert not (source / 'nested').exists()
    with patch.object(module.shutil, 'copyfile', side_effect=OSError('synthetic copy failure')):
        rejected(source, root / 'failed-copy', OSError)
    assert not (root / 'failed-copy').exists()
    (source / 'unexpected.bin').write_bytes(b'unsupported')
    rejected(source, root / 'bad', ValueError)
    assert not (root / 'bad').exists()
    (source / 'unexpected.bin').unlink()
    (source / 'Festival.byaml').write_bytes(b'not a BYAML file')
    rejected(source, root / 'bad', ValueError)
    (source / 'Festival.byaml').write_bytes(before['Festival.byaml'])
    (source / 'HapTexture.bfres').unlink()
    rejected(source, root / 'bad', ValueError)
    (source / 'HapTexture.bfres').write_bytes(before['HapTexture.bfres'])
    link = root / 'linked-event'
    subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(source)], check=True, capture_output=True)
    try:
        rejected(link, root / 'bad', ValueError)
    finally:
        os.rmdir(link)
    assert not (root / 'bad').exists()
    assert not list(root.glob('.splatfest-*'))
print('PASS: unchanged fesdata preparation, no overwrite, invalid/incomplete data and junction rejection')
