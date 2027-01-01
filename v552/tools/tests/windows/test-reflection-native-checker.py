"""Synthetic checker self-test with duplicate index traversal/baseVertex; not GPU/live proof."""
from pathlib import Path
import argparse, json, runpy, struct, uuid

root = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('capture', type=Path)
args = parser.parse_args()
scene = json.loads((args.capture / 'scene.json').read_text())
draw = next(d for d in scene['draws'] if d['vs'] == 'd1fa871e72b4c464')
out = root / 'build/ray-query' / ('native-checker-synthetic-' + uuid.uuid4().hex[:8])
out.mkdir()
original = (args.capture / draw['vs_file']).read_bytes()
(out / 'original.spv').write_bytes(original)
reference = runpy.run_path(str(root / 'tools/reflection-vertex-inputs.py'))
program = reference['Program'](original)
check = runpy.run_path(str(root / 'tools/check-reflection-native-vertex.py'))['check']
streams = {}
uniforms = {}
metadata = {'version': 1, 'live_input': False, 'instances': 1, 'first_instance': 0,
            'clip_z_applied': False, 'first_index': 0, 'indices': 6, 'index_width': 2, 'base_vertex': -1,
            'slots': sorted(program.outputs) + [0xffffffff], 'attributes': [], 'streams': [],
            'uniforms': [], 'world_supported': False}
metadata['stride'] = len(metadata['slots']) * 16
for r in draw['ranges']:
    if r['role'] != 'uniform' or not r['file'] or r.get('stage', 0) != 0:
        continue
    data = (args.capture / r['file']).read_bytes()
    name = 'uniform-' + str(r['slot']) + '.bin'
    (out / name).write_bytes(data)
    uniforms[r['slot']] = struct.unpack('<' + str(len(data)//4) + 'f', data)
    metadata['uniforms'].append({'file': name, 'bytes': len(data), 'bank': r['slot']+3})
for a in draw['attributes']:
    location = a.get('location', a.get('index'))
    if location not in program.inputs:
        continue
    binding = a['stream']
    stream = next(s for s in draw['streams'] if s['slot'] == binding)
    r = next(r for r in draw['ranges'] if r['role'] == 'vertex' and r['slot'] == binding)
    data = (args.capture / r['file']).read_bytes()
    streams[binding] = data
    name = 'stream-' + str(binding) + '.bin'
    (out / name).write_bytes(data)
    if not any(s['binding'] == binding for s in metadata['streams']):
        metadata['streams'].append({'binding': binding, 'file': name, 'bytes': len(data)})
    metadata['attributes'].append({'location': location, 'binding': binding,
                                   'offset': a['offset'], 'format': a['format'], 'stride': stream['stride']})
indices = [1, 2, 1, 3, 2, 1]  # duplicates AND nonzero negative baseVertex
(out / 'indices.bin').write_bytes(struct.pack('<6H', *indices))
output = bytearray()
for raw in indices:
    inputs = {a['location']: reference['attribute'](streams[a['binding']], (raw-1)*a['stride']+a['offset'], a['format']) for a in metadata['attributes']}
    result = program.execute(inputs, uniforms)
    for slot in metadata['slots']:
        values = result['position' if slot == 0xffffffff else str(slot)]
        output.extend(struct.pack('<4f', *(0 if x is None else x for x in values)))
(out / 'outputs.bin').write_bytes(output)
(out / 'native-vertex.json').write_text(json.dumps(metadata))
assert check(out)['passed'] and not check(out)['live_input']
# The selected VS declares this renderer-owned buffer but never loads it.
(out / 'support.bin').write_bytes(bytes(0x570))
metadata['uniforms'].append({'file': 'support.bin', 'bytes': 0x570, 'source': 'support_buffer',
                            'set': 0, 'binding': 0, 'bank': -1, 'index': -1})
(out / 'native-vertex.json').write_text(json.dumps(metadata))
assert check(out)['passed'] and 'support.bin' in check(out)['sha256']
bad = bytearray(output);struct.pack_into('<f', bad, 0, float('nan'))
(out / 'outputs.bin').write_bytes(bad)
try:
    check(out)
except AssertionError:
    pass
else:
    raise AssertionError('poisoned output admitted')
(out / 'outputs.bin').write_bytes(output)
metadata['clip_z_applied'] = True
for ordinal in range(6):
    slot = metadata['slots'].index(0xffffffff)
    at = ordinal*metadata['stride'] + slot*16
    p = list(struct.unpack_from('<4f', output, at))
    p[2] = reference['f32'](reference['f32'](p[2]+p[3])*.5)
    struct.pack_into('<4f', output, at, *p)
(out / 'outputs.bin').write_bytes(output)
(out / 'native-vertex.json').write_text(json.dumps(metadata))
assert check(out)['passed']
world = bytearray()
for raw in indices:
    a = next(a for a in metadata['attributes'] if a['location'] == 0)
    p = reference['attribute'](streams[a['binding']], (raw-1)*a['stride']+a['offset'], a['format'])
    m = uniforms[1]
    values = [reference['f32'](reference['fma'](p[2], m[r*4+2], reference['fma'](p[1], m[r*4+1], reference['f32'](p[0]*m[r*4]))) + m[r*4+3]) for r in range(3)]
    world.extend(struct.pack('<3f', *values))
metadata['world_supported'] = True
(out / 'world.bin').write_bytes(world)
(out / 'status.bin').write_bytes(struct.pack('<6I', *([1]*6)))
(out / 'native-vertex.json').write_text(json.dumps(metadata))
assert check(out)['passed']
def rejected():
    try:
        check(out)
    except (AssertionError, FileNotFoundError):
        return
    raise AssertionError('invalid fixture admitted')
(out / 'status.bin').write_bytes(bytes(24));rejected()
(out / 'status.bin').write_bytes(struct.pack('<6I', *([1]*6)))
bad = bytearray(world);struct.pack_into('<f', bad, 0, struct.unpack_from('<f', bad)[0]+1)
(out / 'world.bin').write_bytes(bad);rejected()
(out / 'world.bin').write_bytes(world)
metadata['uniforms'][-1]['bank'] = 3
(out / 'native-vertex.json').write_text(json.dumps(metadata));rejected()
metadata['uniforms'][-1]['bank'] = -1
metadata['uniforms'][-1]['source'] = 'driver_constants'
(out / 'native-vertex.json').write_text(json.dumps(metadata));rejected()
metadata['uniforms'][-1]['source'] = 'support_buffer'
metadata['uniforms'][0]['file'] = '../outside.bin'
(out / 'native-vertex.json').write_text(json.dumps(metadata));rejected()
print('PASS: synthetic checker support provenance, duplicate entries, negative baseVertex, clip-Z, world reference, poison/status/error/path rejection; NOT GPU/live proof:', out)
