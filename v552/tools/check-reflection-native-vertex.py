"""Independently compare one fenced native vertex diagnostic; never starts the game."""
from pathlib import Path
import argparse, hashlib, json, math, runpy, struct


def check(directory):
    directory = Path(directory).resolve(strict=True)
    evidence = {}
    def read(name, limit=64 << 20):
        assert isinstance(name, str) and name not in ('', '.', '..') and '/' not in name and '\\' not in name and ':' not in name
        path = directory / name
        assert not path.is_symlink() and path.resolve(strict=True).parent == directory
        assert path.stat().st_size <= limit, 'capture file exceeds bounded diagnostic size'
        data = path.read_bytes()
        evidence[name] = hashlib.sha256(data).hexdigest()
        return data
    metadata = json.loads(read('native-vertex.json', 1 << 20))
    assert metadata['version'] == 1 and metadata['instances'] == 1 and metadata['first_instance'] == 0 and metadata['first_index'] == 0
    assert not metadata['live_input'] or metadata['fence_retired']
    reference = runpy.run_path(str(Path(__file__).with_name('reflection-vertex-inputs.py')))
    program = reference['Program'](read('original.spv', 256 << 10))
    if metadata['live_input']:
        read('normalized.spv', 512 << 10)
        read('feedback.spv', 512 << 10)
    f32, fma, attribute = (reference[n] for n in ('f32', 'fma', 'attribute'))
    uniforms = {}
    seen_bindings = set()
    for u in metadata['uniforms']:
        data = read(u['file'], 65536)
        assert len(data) == u['bytes'] and len(data) % 4 == 0
        source = u.get('source', 'uniform_block')
        assert not metadata['live_input'] or 'source' in u
        assert not metadata['live_input'] or all(k in u for k in ('set', 'binding', 'index'))
        if 'set' in u and 'binding' in u:
            key = (u['set'], u['binding'])
            assert key not in seen_bindings
            seen_bindings.add(key)
        if source == 'support_buffer':
            assert u['set'] == 0 and u['binding'] == 0 and u['bank'] == -1 and u['index'] == -1 and len(data) == 0x570
            # Retain/hash the renderer snapshot, never alias it to a guest bank.
            # Program.execute still rejects any read of this unsupported buffer.
            continue
        assert source == 'uniform_block' and 3 <= u['bank'] < 21
        slot = u['bank'] - 3
        assert u.get('index', slot) == slot
        values = struct.unpack('<' + str(len(data) // 4) + 'f', data)
        assert slot not in uniforms or uniforms[slot] == values
        uniforms[slot] = values
    streams = {s['binding']: read(s['file'], 18 << 20) for s in metadata['streams']}
    assert len(streams) == len(metadata['streams'])
    assert all(len(streams[s['binding']]) == s['bytes'] for s in metadata['streams'])
    index_data = read('indices.bin')
    width, count = metadata['index_width'], metadata['indices']
    assert width in (2, 4) and 0 < count <= 196608 and count % 3 == 0 and len(index_data) == count * width
    indices = struct.unpack('<' + str(count) + ('H' if width == 2 else 'I'), index_data)
    output = read('outputs.bin')
    assert 0 < metadata['stride'] <= 512 and len(set(metadata['slots'])) == len(metadata['slots'])
    assert 0xffffffff in metadata['slots'] and len(output) == count * metadata['stride'] and metadata['stride'] == len(metadata['slots']) * 16
    world = read('world.bin') if metadata['world_supported'] else None
    if world is not None:
        assert len(world) == count * 12
        status = read('status.bin')
        assert len(status) == count * 4 and all(x == 1 for x in struct.unpack('<' + str(count) + 'I', status))
    maximum = world_maximum = 0.0
    compared = undefined = 0
    for ordinal, raw in enumerate(indices):  # deliberately preserves duplicate entries
        entry = raw + metadata['base_vertex']
        assert 0 <= entry <= 0xffffffff
        inputs = {}
        for a in metadata['attributes']:
            data = streams[a['binding']]
            if a['binding'] == 15:
                inputs[a['location']] = struct.unpack_from('<4f', data)
            else:
                inputs[a['location']] = attribute(data, entry * a['stride'] + a['offset'], a['format'])
        expected = program.execute(inputs, uniforms)
        if metadata['clip_z_applied']:
            p = list(expected['position']);p[2] = f32(f32(p[2] + p[3]) * .5);expected['position'] = p
        for slot, location in enumerate(metadata['slots']):
            values = expected['position' if location == 0xffffffff else str(location)]
            actual = struct.unpack_from('<4f', output, ordinal * metadata['stride'] + slot * 16)
            for a, b in zip(actual, values):
                assert math.isfinite(a)
                if b is None:
                    undefined += 1
                    assert a == 0, 'feedback adapter must zero undefined original components'
                    continue  # not proof of an originally defined varying
                assert math.isfinite(b)
                error = abs(a - b);maximum = max(maximum, error);compared += 1
                assert error < .001 and error / max(1, abs(b)) < 2e-6, (ordinal, location, a, b)
        if world is not None:
            # Independent model-space reference, NOT inversion of GPU Position.
            p, m = inputs[0], uniforms[1]
            expected_world = [f32(fma(p[2], m[r*4+2], fma(p[1], m[r*4+1], f32(p[0] * m[r*4]))) + m[r*4+3]) for r in range(3)]
            actual_world = struct.unpack_from('<3f', world, ordinal * 12)
            for a, b in zip(actual_world, expected_world):
                assert math.isfinite(a) and math.isfinite(b)
                world_maximum = max(world_maximum, abs(a-b));assert abs(a-b) < .001, (ordinal, a, b)
    return {'passed': True, 'live_input': metadata['live_input'], 'entries': count,
            'compared_defined_components': compared, 'adapter_zeroed_undefined_components': undefined,
            'max_output_abs_error': maximum, 'max_world_abs_error': world_maximum if world is not None else None,
            'material_safe_varyings_proven': False,
            'sha256': evidence,
             'limitations': ['One admitted synchronous draw only; not scene/material coverage or performance proof',
                             'Undefined original components are not validated material inputs',
                             'Shader transformation provenance is retained and hashed, not independently regenerated by this scalar checker']}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    print(json.dumps(check(args.directory), indent=2))
