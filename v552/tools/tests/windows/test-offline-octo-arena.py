"""Check the real archive preset without launching the game or editing content."""
import importlib.util
from pathlib import Path
import tempfile
import os
import sys
import oead

spec = importlib.util.spec_from_file_location('arena', Path(__file__).parents[2] / 'prepare-offline-octo-arena.py')
arena = importlib.util.module_from_spec(spec)
spec.loader.exec_module(arena)
source = Path(sys.argv[1])
original_bytes = source.read_bytes()


def document(data):
    return oead.byml.from_binary(next(iter(oead.Sarc(oead.yaz0.decompress(data)).get_files())).data)


def rejects(call, error):
    try:
        call()
    except error:
        return
    raise AssertionError('Expected rejection')


before = document(original_bytes)
with tempfile.TemporaryDirectory(prefix='sp2-octo-arena-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temporary:
    destination = Path(temporary) / 'preset'
    report = arena.prepare(source, destination)
    after = document((destination / 'Map' / (arena.MAP + '.szs')).read_bytes())
    before_raw = bytes(next(iter(oead.Sarc(oead.yaz0.decompress(original_bytes)).get_files())).data)
    after_raw = bytes(next(iter(oead.Sarc(oead.yaz0.decompress((destination / 'Map' / (arena.MAP + '.szs')).read_bytes())).get_files())).data)
    assert len(before_raw) == len(after_raw)
    # Exactly twelve inline integer payloads may differ; all float bits stay intact.
    changed_words = {index // 4 for index, (a, b) in enumerate(zip(before_raw, after_raw)) if a != b}
    assert len(changed_words) == 8  # Four counts already equal 10000; all six delays change.
    by_id = {str(obj['Id']): obj for obj in after['Objs']}
    for obj in before['Objs']:
        if str(obj['Id']) not in arena.RESPAWNING:
            continue
        modified = by_id[str(obj['Id'])]
        assert int(modified['RespawnNum']) == 10000
        assert int(modified['RespawnWaitFrame']) == 300
        modified['RespawnNum'] = obj['RespawnNum']
        modified['RespawnWaitFrame'] = obj['RespawnWaitFrame']
    assert oead.byml.to_text(before) == oead.byml.to_text(after), 'Unexpected field/link/object change'
    assert len(report['enemies']) == 6 and report['intro_and_ai_unchanged']
    rejects(lambda: arena.prepare(source, destination), FileExistsError)
    rejects(lambda: arena.transform(b'not a verified map'), ValueError)
    rejects(lambda: arena.prepare(source, Path(temporary) / 'missing' / 'preset'), ValueError)
assert source.read_bytes() == original_bytes
print('PASS: six linked opponents respawn settings, exact remaining map preservation, source unchanged, exclusive destination; no gameplay')
