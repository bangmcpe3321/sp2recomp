"""Audit material dependencies in a private capture; does not render or launch gameplay.

Counts declared descriptors conservatively. Presence does not prove coherence,
lighting semantics, reachability, or correct shading of secondary rays.
"""
import argparse
import collections
import json
from pathlib import Path
import runpy

helper = runpy.run_path(str(Path(__file__).with_name('reflection-vertex-inputs.py')))


def summary(data):
    names, decorations, variables, constants, pointers = {}, {}, {}, {}, {}
    opcodes = collections.Counter()
    roots, reads = {}, collections.defaultdict(set)
    for op, a in helper['instructions'](data):
        opcodes[op] += 1
        if op == 5:
            names[a[0]] = helper['string'](a[1:])
        elif op == 71:
            decorations.setdefault(a[0], {})[a[1]] = a[2:]
        elif op == 43:
            constants[a[1]] = a[2]
        elif op == 59:
            variables[a[1]] = a[2]
            roots[a[1]] = a[1], ()
        elif op == 65 and a[2] in roots:
            root, path = roots[a[2]]
            roots[a[1]] = root, path + tuple(constants.get(i) for i in a[3:])
        elif op == 61 and a[2] in roots:
            root, path = roots[a[2]]
            if variables.get(root) == 1:
                reads[root].add(path[0] if path and path[0] in (0, 1, 2, 3) else 'whole_or_dynamic')
    inputs, descriptors = [], []
    for var, storage in variables.items():
        d = decorations.get(var, {})
        if storage == 1:
            inputs.append({'name': names.get(var, ''), 'location': d.get(30, [None])[0],
                           'builtin': d.get(11, [None])[0], 'read_components': sorted(reads[var], key=str)})
        if 33 in d:
            descriptors.append({'set': d.get(34, [0])[0], 'binding': d[33][0], 'name': names.get(var, ''), 'storage': storage})
    return {'inputs': inputs, 'declared_descriptors': descriptors, 'conditional_branches': opcodes[250],
            'implicit_lod_samples': sum(opcodes[i] for i in (87, 89, 91, 93)),
            'derivative_ops': sum(opcodes[i] for i in range(207, 216)),
            'discard_ops': sum(opcodes[i] for i in (252, 4416, 5380)), 'function_calls': opcodes[57],
            'uses_fragment_coordinates': any(i['builtin'] == 15 and i['read_components'] for i in inputs)}


def analyze(capture):
    scene = json.loads((capture / 'scene.json').read_text())
    shaders = json.loads((capture / 'shader-inputs.json').read_text())['shaders']
    programs = {key: summary((capture / value['file']).read_bytes()) for key, value in shaders.items() if 'fs' in value['stages'] and 'file' in value}
    producers, materials, all_status = {}, {}, collections.Counter()
    for draw in scene['draws']:
        key = draw['fs']
        material = materials.setdefault(key, {'draws': 0, 'depth_test_draws': 0, 'descriptor_observations': [], 'binding_status_counts': collections.Counter()})
        material['draws'] += 1
        material['depth_test_draws'] += int(draw['depth_test'])
        bindings = {(b['set'], b['binding']): b for b in draw['fragment_bindings']}
        textures = {(t.get('set'), t.get('binding')): t for t in draw['textures'] if t.get('shader') == key}
        for desc in programs.get(key, {}).get('declared_descriptors', []):
            binding = bindings.get((desc['set'], desc['binding']))
            status, observation = 'missing_binding_metadata', dict(desc)
            if binding:
                source = binding['source']
                if source == 1:
                    status = 'renderer_support_not_snapshotted'
                elif source == 3:
                    status = 'shader_constants_present' if draw['fs_constants_file'] else 'shader_constants_missing'
                elif source in (4, 5):
                    r = next((r for r in draw['ranges'] if r['role'] == 'uniform' and r['stage'] == 1 and r['slot'] == binding['index']), None)
                    status = 'uniform_present' if r and r['file'] and not r['gpu_written'] else 'uniform_missing_or_gpu_written'
                    if r and r['file'] and r['requested_bytes'] < r['declared_bytes']:
                        status = 'uniform_truncated'
                elif desc['storage'] == 0:
                    texture = textures.get((desc['set'], desc['binding']))
                    if texture:
                        image_key = texture['image'].get('image_key', '0')
                        observation.update(texture=texture['texture'], image=texture['image'], producer_draw=producers.get(image_key))
                        if image_key in producers:
                            status = 'gpu_produced_image_requires_snapshot'
                        elif texture['source'].get('file'):
                            status = 'readonly_cpu_texture_candidate'
                        elif texture['source'].get('stored_bytes'):
                            status = 'cpu_texture_budget_or_read_failure'
                        else:
                            status = 'texture_not_readonly_or_over_limit'
                    else:
                        status = 'texture_binding_missing'
                else:
                    status = 'unsupported_resource_source_' + str(source)
            observation.update(draw=draw['draw'], status=status)
            material['descriptor_observations'].append(observation)
            material['binding_status_counts'][status] += 1
            all_status[status] += 1
        # Track physical image identity only after the consuming draw's audit.
        for image in draw['target_images']:
            image_key = image.get('image_key', '0')
            if image_key != '0':
                producers[image_key] = draw['draw']
    for key, material in materials.items():
        material['shader'] = programs.get(key)
    report = {'materials': materials, 'fragment_programs': len(programs), 'captured_draws': len(scene['draws']),
              'descriptor_observation_counts': dict(all_status), 'declared_resources_are_conservative': True,
              'gpu_producer_identity_does_not_prove_complete_history': True,
              'cpu_gpu_coherence_verified': False, 'material_shading_complete': False, 'gameplay_started': False}
    (capture / 'material-dependencies.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    report = analyze(parser.parse_args().capture.resolve())
    print(json.dumps({k: v for k, v in report.items() if k != 'materials'}, indent=2))
