"""Recover immutable shader inputs for a private frame without loading a whole cache pack.

Never changes scene.json, game content, the cache pack, or installed builds.
Matching cache keys alone do not prove a translated module matches a live variant.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct


def digest(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return value


class Pack:
    def __init__(self, path):
        self.file = Path(path).open('rb')
        try:
            self.file.seek(0, 2)
            size = self.file.tell()
            if not 64 <= size <= 8 << 30:
                raise ValueError('pack size')
            self.file.seek(0)
            header = self.file.read(64)
            magic, version, count, payload, declared, checksum = struct.unpack_from('<8sIIQQQ', header)
            if magic != b'SP2PACK1' or version != 1 or not 0 < count <= 100000:
                raise ValueError('pack header')
            if payload != 64 + count * 32 or declared != size or any(header[40:]):
                raise ValueError('pack layout')
            index = self.file.read(count * 32)
            if len(index) != count * 32 or digest(index) != checksum:
                raise ValueError('pack index checksum')
            self.entries = {}
            end, previous = payload, -1
            for key, offset, spv, metadata, checksum in struct.iter_unpack('<QQIIQ', index):
                if key <= previous or offset != end or spv < 20 or spv % 4 or spv > 64 << 20 or metadata > 32 << 20:
                    raise ValueError('pack entry')
                end = offset + spv + metadata
                if end > size:
                    raise ValueError('pack payload bounds')
                self.entries[f'{key:016x}'] = offset, spv, metadata, checksum
                previous = key
            if end != size:
                raise ValueError('pack trailing bytes')
        except Exception:
            self.file.close()
            raise

    def read(self, key):
        if key not in self.entries:
            return None
        offset, size, metadata, checksum = self.entries[key]
        # Runtime resources may be JSON, rather than the small word-reader variant.
        # Keep each offline allocation bounded independently of the full pack.
        if size > 4 << 20 or metadata > 128 << 10:
            raise ValueError('shader exceeds bounded word reader')
        self.file.seek(offset)
        data = self.file.read(size + metadata)
        if len(data) != size + metadata or data[:4] != b'\x03\x02\x23\x07' or digest(data) != checksum:
            raise ValueError('shader payload checksum')
        return data[:size], data[size:]


def local_file(root, name):
    if not name or Path(name).name != name or '/' in name or '\\' in name:
        raise ValueError('capture file name')
    return root / name


def recover(capture, pack_path):
    scene = json.loads((capture / 'scene.json').read_text())
    output = capture / 'shader-inputs'
    output.mkdir(exist_ok=True)
    captured = {}
    for draw in scene['draws']:
        for stage in ('vs', 'fs'):
            key = draw[stage]
            if not re.fullmatch('[0-9a-f]{16}', key):
                continue
            item = captured.setdefault(key, {'stages': set(), 'files': set(), 'draws': 0})
            item['stages'].add(stage)
            item['draws'] += 1
            if draw[stage + '_file']:
                item['files'].add(draw[stage + '_file'])
    pack = Pack(pack_path)
    results = {}
    try:
        for key, item in sorted(captured.items()):
            payload = pack.read(key)
            recorded = [local_file(capture, name).read_bytes() for name in sorted(item['files'])]
            if any(data != recorded[0] for data in recorded[1:]):
                raise ValueError('multiple live modules under one shader identity')
            result = {'stages': sorted(item['stages']), 'draws': item['draws'], 'captured': bool(recorded)}
            if payload is not None:
                module, resources = payload
                result.update(pack_sha256=hashlib.sha256(module).hexdigest(), pack_metadata_bytes=len(resources))
                if recorded:
                    result['exact_live_match'] = module == recorded[0]
                else:
                    name = key + '.spv'
                    (output / name).write_bytes(module)
                    result.update(file='shader-inputs/' + name, bytes=len(module), exact_live_match=None)
            else:
                result['absent_from_pack'] = True
            if recorded:
                result.update(file=sorted(item['files'])[0], live_sha256=hashlib.sha256(recorded[0]).hexdigest())
            results[key] = result
    finally:
        pack.file.close()
    report = {'shaders': results, 'unique_shaders': len(results),
              'recovered_missing': sum(not i['captured'] and 'file' in i for i in results.values()),
              'live_pack_matches': sum(i.get('exact_live_match') is True for i in results.values()),
              'live_pack_mismatches': sum(i.get('exact_live_match') is False for i in results.values()),
              'missing': sum('file' not in i for i in results.values()),
              'pack_was_read_only': True, 'gameplay_started': False,
              'recovered_modules_are_live_variant_verified': False}
    (capture / 'shader-inputs.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('pack', type=Path)
    args = parser.parse_args()
    report = recover(args.capture.resolve(), args.pack.resolve())
    print(json.dumps({k: v for k, v in report.items() if k != 'shaders'}, indent=2))
