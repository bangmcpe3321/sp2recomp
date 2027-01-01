"""Export cost-ranked known recipes from one closed, feedback-enabled run.

Offline only. Requires a complete creation checkpoint with one graphics feedback
record per distinct creation, in checkpoint insertion order. Does not infer hits.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct


def read_recipes(path):
    if path.stat().st_size > 72 + 8192 * 816:
        raise ValueError('recipe file exceeds format limit')
    data = path.read_bytes()
    if len(data) < 72 or data[:8] != b'SP2PIPE1':
        raise ValueError('invalid recipe header')
    version, state, count, stride = struct.unpack_from('<4I', data, 8)
    if (version, state, stride) != (1, 704, 816) or count > 8192 or len(data) != 72 + count * stride:
        raise ValueError('unsupported recipe layout or size')
    checksum = 1469598103934665603
    for byte in data[72:]:
        checksum = ((checksum ^ byte) * 1099511628211) & ((1 << 64) - 1)
    if checksum != struct.unpack_from('<Q', data, 64)[0]:
        raise ValueError('recipe checksum mismatch')
    records = [data[i:i + stride] for i in range(72, len(data), stride)]
    if len(set(records)) != count:
        raise ValueError('duplicate recipes cannot be correlated')
    def hex_bytes(value):
        return all(c in b'0123456789abcdef' for c in value)
    for record in records:
        if not hex_bytes(record[704:720] + record[736:776]):
            raise ValueError('invalid vertex identity')
        if record[720:736] == bytes(16):
            if record[776:816] != bytes(40):
                raise ValueError('invalid absent fragment identity')
        elif not hex_bytes(record[720:736] + record[776:816]):
            raise ValueError('invalid fragment identity')
    return data, records


def select(known_path, checkpoint_path, log_path):
    known_bytes, known = read_recipes(known_path)
    _, created = read_recipes(checkpoint_path)
    if not created or not set(created) <= set(known):
        raise ValueError('creation checkpoint must be a nonempty subset of known recipes')
    if log_path.stat().st_size > 64 << 20:
        raise ValueError('log exceeds 64 MiB')
    log = log_path.read_text(errors='replace')
    if 'window closed' not in log.lower():
        raise ValueError('normal closed-run log required')
    marker = re.findall(r'resident pipelines: (\d+)/(\d+) built in this process, (\d+) unavailable, (\d+) failed[^\n]*\n', log)
    if len(marker) != 1 or marker[0][0] != marker[0][1] or marker[0][2:] != ('0', '0'):
        raise ValueError('one complete resident warmup required for order correlation')
    after = log.split('resident pipelines:', 1)[1].split('\n', 1)[1]
    before = log.split('resident pipelines:', 1)[0]
    if len(re.findall(r'PIPE_FEEDBACK frame=\d+ type=graphics ', before)) != int(marker[0][0]):
        raise ValueError('warmup feedback is incomplete')
    feedback = re.findall(r'PIPE_FEEDBACK frame=\d+ type=graphics .*?result=(-?\d+) host_ms=([\d.]+)', after)
    checkpoints = re.findall(r'pipeline preparation: checkpointed (\d+) confirmed native combinations', after)
    if len(feedback) != len(created) or any(result != '0' for result, _ in feedback) or not checkpoints or int(checkpoints[-1]) != len(created):
        raise ValueError('feedback/checkpoint order correlation incomplete or ambiguous')
    # ponytail: one distinct creation per checkpoint record; repeated/evicted
    # creations are rejected by the count check, not silently attributed.
    order = sorted(range(len(created)), key=lambda i: (-float(feedback[i][1]), i))
    records = [created[i] for i in order]
    output = bytearray(known_bytes[:72])
    struct.pack_into('<I', output, 16, len(records))
    output.extend(b''.join(records))
    checksum = 1469598103934665603
    for byte in output[72:]:
        checksum = ((checksum ^ byte) * 1099511628211) & ((1 << 64) - 1)
    struct.pack_into('<Q', output, 64, checksum)
    report = {
        'known_recipes': len(known), 'prioritized_recipes': len(records),
        'ranking': 'descending observed host pipeline creation time; stable first-creation tie break',
        'input_sha256': {str(p): hashlib.sha256(p.read_bytes()).hexdigest() for p in (known_path, checkpoint_path, log_path)},
        'top_512_observed_creation_ms': round(sum(float(feedback[i][1]) for i in order[:512]), 3),
        'total_observed_creation_ms': round(sum(float(ms) for _, ms in feedback), 3),
        'limitations': ['Creation checkpoint omits warmup cache hits, so this is not a complete route working set.',
                        'Order correlation relies on one successful graphics creation per checkpoint insertion; counts must match.',
                        'Creation times include feedback/logging overhead and do not predict saved frame time.',
                        'Runtime still warms at most 512 recipes and requires matching settings and known membership.'],
    }
    return bytes(output), report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('known', type=Path)
    parser.add_argument('checkpoint', type=Path)
    parser.add_argument('log', type=Path)
    parser.add_argument('output', type=Path, help='new output directory; never overwrite a cache')
    args = parser.parse_args()
    data, report = select(args.known, args.checkpoint, args.log)
    args.output.mkdir(parents=True, exist_ok=False)
    (args.output / 'resident-route-v1.bin').write_bytes(data)
    (args.output / 'REPORT.json').write_text(json.dumps(report, indent=2))
    print(json.dumps(report, indent=2))
