"""Offline exporter checks; synthetic records, no GPU or guest."""
from pathlib import Path
import runpy
import struct
import uuid

root = Path(__file__).resolve().parents[3]
api = runpy.run_path(str(root / 'tools/select-resident-route.py'))
select, read = api['select'], api['read_recipes']
out = root / 'build/ai-hooks' / ('route-selection-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)


def encode(records):
    data = bytearray(72)
    data[:8] = b'SP2PIPE1'
    struct.pack_into('<4I', data, 8, 1, 704, len(records), 816)
    data[24:64] = b'a' * 40
    data.extend(b''.join(records))
    checksum = 1469598103934665603
    for byte in data[72:]:
        checksum = ((checksum ^ byte) * 1099511628211) & ((1 << 64) - 1)
    struct.pack_into('<Q', data, 64, checksum)
    return data


records = []
for i in range(3):
    state = bytearray(704)
    state[0] = i
    records.append(bytes(state) + b'b' * 16 + bytes(16) + b'c' * 40 + bytes(40))
known, checkpoint, log = (out / name for name in ('known.bin', 'checkpoint.bin', 'game.log'))
known.write_bytes(encode(records))
checkpoint.write_bytes(encode(records[1:]))
prefix = 'PIPE_FEEDBACK frame=0 type=graphics recipe=w result=0 host_ms=2.0\nresident pipelines: 1/1 built in this process, 0 unavailable, 0 failed\n'
rows = 'PIPE_FEEDBACK frame=1 type=graphics recipe=x result=0 host_ms=1.0\nPIPE_FEEDBACK frame=2 type=graphics recipe=y result=0 host_ms=9.0\n'
suffix = 'pipeline preparation: checkpointed 2 confirmed native combinations\nwindow closed\n'
log.write_text(prefix + rows + suffix)
data, report = select(known, checkpoint, log)
result = out / 'route.bin'
result.write_bytes(data)
assert read(result)[1] == [records[2], records[1]]
assert data[24:64] == known.read_bytes()[24:64]
assert report['prioritized_recipes'] == 2 and report['top_512_observed_creation_ms'] == 10


def rejected(call):
    try:
        call()
    except ValueError:
        return
    raise AssertionError('invalid evidence accepted')


for bad in [prefix + rows, prefix + rows + rows + suffix,
            prefix + rows.replace('result=0', 'result=-1', 1) + suffix,
            prefix + rows + suffix.replace('checkpointed 2', 'checkpointed 1'),
            prefix.replace('0 failed', '1 failed') + rows + suffix]:
    log.write_text(bad)
    rejected(lambda: select(known, checkpoint, log))
log.write_text(prefix + rows + suffix)
checkpoint.write_bytes(encode([records[0], records[0]]))
rejected(lambda: select(known, checkpoint, log))
checkpoint.write_bytes(encode(records[1:]))
known.write_bytes(encode(records[:1]))
rejected(lambda: select(known, checkpoint, log))
known.write_bytes(encode(records))
bad = bytearray(known.read_bytes())
bad[-1] ^= 1
known.write_bytes(bad)
rejected(lambda: read(known))
print('PASS route export: stable cost ranking, settings preservation, checksum/subset/feedback/closure rejection')
print(out)
