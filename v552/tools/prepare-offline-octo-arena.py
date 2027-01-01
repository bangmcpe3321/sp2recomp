"""Make a private Far Out Station respawn preset; never edit installed content."""
import argparse
import hashlib
import json
from pathlib import Path
import stat
import struct
import tempfile

MAP = 'Fld_OctAmida01Hoko_OctMsn'
SOURCE_SHA256 = '9ade2cc5c3f82b309a53ab7464259f6ea43526a7ef5398d3ef282a96c534f6e8'
ENEMIES = {'obj289', 'obj290', 'obj291', 'obj292', 'obj372', 'obj426', 'obj430', 'obj486'}
RESPAWNING = ENEMIES - {'obj292', 'obj426'}


def transform(data):
    import oead
    if hashlib.sha256(data).hexdigest() != SOURCE_SHA256:
        raise ValueError('Expected the verified USA 5.5.2 Far Out Station archive')
    archive = oead.Sarc(oead.yaz0.decompress(data))
    files = list(archive.get_files())
    if len(files) != 1 or files[0].name != MAP + '.byaml':
        raise ValueError('Unexpected map archive entries')
    original = bytes(files[0].data)
    if original[:4] != b'YB\x03\x00':
        raise ValueError('Expected little-endian BYAML version 3')
    document = oead.byml.from_binary(original)
    objects = document['Objs']
    enemies = [obj for obj in objects if str(obj['UnitConfigName']).startswith('Enm_Rival')]
    if {str(obj['Id']) for obj in enemies} != ENEMIES or len(enemies) != 8:
        raise ValueError('Unexpected Octoling roster')
    linked = {str(link['DestUnitId']) for obj in objects
              if obj['UnitConfigName'] == 'RivalRespawnPos' and obj['LayerConfigName'] == 'Cmn'
              for link in obj['Links'].get('OctaSpawner', [])}
    if ENEMIES & linked != RESPAWNING:
        raise ValueError('Unexpected opponent respawn links')
    changes = []
    for obj in enemies:
        if str(obj['Id']) not in RESPAWNING:
            continue
        changes.append(dict(id=str(obj['Id']), actor=str(obj['UnitConfigName']),
                            previous_count=int(obj['RespawnNum']),
                            previous_wait_frames=int(obj['RespawnWaitFrame'])))
        obj['RespawnNum'] = oead.S32(10000)
        obj['RespawnWaitFrame'] = oead.S32(300)
    # Only these two designer fields change. Intro/switch/AI/objective links stay original.
    # oead serialization folds signed zero values. Patch only the pinned scalar
    # payloads instead, preserving every other BYAML byte, including float bits.
    encoded = bytearray(original)
    key_table = struct.unpack_from('<I', original, 4)[0]
    root = struct.unpack_from('<I', original, 12)[0]
    def count(offset):
        return int.from_bytes(original[offset + 1:offset + 4], 'little')
    keys = []
    for index in range(count(key_table)):
        offset = key_table + struct.unpack_from('<I', original, key_table + 4 + index * 4)[0]
        keys.append(original[offset:original.index(b'\0', offset)].decode('utf-8'))
    def fields(offset):
        if original[offset] != 0xc1:
            raise ValueError('Expected BYAML hash')
        return {keys[int.from_bytes(original[pos:pos + 3], 'little')]: pos
                for pos in range(offset + 4, offset + 4 + count(offset) * 8, 8)}
    objects_offset = struct.unpack_from('<I', original, fields(root)['Objs'] + 4)[0]
    if original[objects_offset] != 0xc0 or count(objects_offset) != len(objects):
        raise ValueError('Unexpected object array')
    values_offset = (objects_offset + 4 + len(objects) + 3) & ~3
    for index, obj in enumerate(objects):
        if str(obj['Id']) not in RESPAWNING:
            continue
        if original[objects_offset + 4 + index] != 0xc1:
            raise ValueError('Expected object hash')
        offset = struct.unpack_from('<I', original, values_offset + index * 4)[0]
        entries = fields(offset)
        for key, value in [('RespawnNum', 10000), ('RespawnWaitFrame', 300)]:
            position = entries[key]
            if original[position + 3] != 0xd1:
                raise ValueError('Expected signed integer respawn setting')
            struct.pack_into('<i', encoded, position + 4, value)
    if oead.byml.to_text(oead.byml.from_binary(encoded)) != oead.byml.to_text(document):
        raise ValueError('Unexpected BYAML modification')
    writer = oead.SarcWriter.from_sarc(archive)
    writer.files[files[0].name] = oead.Bytes(encoded)
    _, packed = writer.write()
    result = bytes(oead.yaz0.compress(packed))
    verify_archive = oead.Sarc(oead.yaz0.decompress(result))
    verify = oead.byml.from_binary(next(iter(verify_archive.get_files())).data)
    if oead.byml.to_text(verify) != oead.byml.to_text(document):
        raise ValueError('Map round-trip verification failed')
    return result, changes


def prepare(source, destination):
    source, destination = Path(source), Path(destination)
    info = source.lstat()
    if not stat.S_ISREG(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
        raise ValueError('Source must be an ordinary file, not a link/reparse point')
    if destination.exists() or destination.is_symlink():
        raise FileExistsError(destination)
    if not destination.parent.is_dir():
        raise ValueError('Destination parent must already exist')
    data = source.read_bytes()
    result, changes = transform(data)
    report = dict(map=MAP, source_sha256=SOURCE_SHA256,
                  archive_sha256=hashlib.sha256(result).hexdigest(), enemies=changes,
                  respawn_count=10000, respawn_wait_frames=300,
                  intro_and_ai_unchanged=True, separate_match_backend=False,
                  damage_and_respawn_verified=False)
    with tempfile.TemporaryDirectory(prefix='octo-arena-', dir=destination.parent) as temporary:
        staged = Path(temporary) / 'preset'
        (staged / 'Map').mkdir(parents=True)
        (staged / 'Map' / (MAP + '.szs')).write_bytes(result)
        (staged / 'PRESET.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
        if destination.exists() or destination.is_symlink():
            raise FileExistsError(destination)
        staged.rename(destination)
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    print(json.dumps(prepare(args.source, args.destination), indent=2))
