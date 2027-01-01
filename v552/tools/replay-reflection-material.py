"""Replay one private captured material with its original shaders in an offline Vulkan process.

This restores captured resources; it does not implement secondary-ray shading,
camera-independent lighting, or the original depth/blend/composition pass.
"""
import argparse
import hashlib
import json
import math
import os
import re
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
helper = runpy.run_path(str(root / 'tools/reflection-vertex-inputs.py'))
compute_adapter = runpy.run_path(str(root / 'tools/reflection-material-compute.py'))
camera_adapter = runpy.run_path(str(root / 'tools/reflection-planar-camera.py'))
PROBE_CLIP_W_LOCATION = 8


def validate_spirv(data):
    # SPIRV-Tools builds can still use MAX_PATH-limited input streams on Windows.
    with tempfile.TemporaryDirectory(prefix='sp2-spirv-validate-') as temp:
        shader = Path(temp)/'shader.spv'
        shader.write_bytes(data)
        subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/spirv-val.exe','--target-env','vulkan1.2',str(shader)],check=True)


def triangle_probe(data, program, positions):
    """Override only final Position. Retain original computation of all varyings."""
    import itertools
    area = lambda axes: abs((positions[1][axes[0]]-positions[0][axes[0]])*(positions[2][axes[1]]-positions[0][axes[1]])-
                            (positions[2][axes[0]]-positions[0][axes[0]])*(positions[1][axes[1]]-positions[0][axes[1]]))
    axes = max(itertools.combinations(range(3), 2), key=area)
    assert area(axes) > 1e-8
    bound = struct.unpack_from('<I', data, 12)[0]
    declarations, body = [], []
    def new():
        nonlocal bound
        result = bound
        bound += 1
        return result
    def emit(target, op, *args):
        target.append((op, args))
    def typ(op, args):
        return next(i for i, value in program.types.items() if value == (op, args))
    scalar = typ(22, (32,))
    input_ptr, output_ptr = typ(32, (1, scalar)), typ(32, (3, scalar))
    clip_w_output = new()
    emit(declarations, 59, output_ptr, clip_w_output, 3)
    integer_type = next(i for i, (op, args) in program.types.items() if op == 21 and args[0] == 32)
    def integer(value):
        for op, a in program.ops:
            if op == 43 and a[0] == integer_type and program.constants[a[1]] == value:
                return a[1]
        result = new()
        emit(declarations, 43, integer_type, result, value)
        return result
    def constant(value):
        bits = struct.unpack('<I', struct.pack('<f', value))[0]
        for op, a in program.ops:
            if op == 43 and a[0] == scalar and a[2] == bits:
                return a[1]
        result = new()
        emit(declarations, 43, scalar, result, bits)
        return result
    old_w_pointer, old_w = new(), new()
    emit(body, 65, output_ptr, old_w_pointer, program.position_var, integer(program.position[1]), integer(3))
    emit(body, 61, scalar, old_w, old_w_pointer)
    emit(body, 62, clip_w_output, old_w)
    for component in range(4):
        if component < 2:
            axis = axes[component]
            low, high = min(p[axis] for p in positions), max(p[axis] for p in positions)
            scale, bias = 1.6/(high-low), -.8-low*1.6/(high-low)
            pointer, value, scaled, result = (new() for _ in range(4))
            emit(body, 65, input_ptr, pointer, program.inputs[0], integer(axis))
            emit(body, 61, scalar, value, pointer)
            emit(body, 133, scalar, scaled, value, constant(scale))
            emit(body, 129, scalar, result, scaled, constant(bias))
        else:
            result = constant(.5 if component == 2 else 1.)
        pointer = new()
        emit(body, 65, output_ptr, pointer, program.position_var, integer(program.position[1]), integer(component))
        emit(body, 62, pointer, result)
    result, inserted, decorated = [], False, False
    for op, a in program.ops:
        if not decorated and 19 <= op <= 39:
            assert PROBE_CLIP_W_LOCATION not in program.outputs
            emit(result, 71, clip_w_output, 30, PROBE_CLIP_W_LOCATION)
            decorated = True
        if op == 54 and not inserted:
            result.extend(declarations)
            inserted = True
        if op == 253:
            result.extend(body)
        if op == 15:
            a = (*a, clip_w_output)
        emit(result, op, *a)
    words = list(struct.unpack('<5I', data[:20]))
    words[3] = bound
    for op, a in result:
        words += [((len(a)+1)<<16)|op, *a]
    return struct.pack('<'+str(len(words))+'I', *words), {'axes': axes, 'area': area(axes), 'positions': positions}


def fragment_probe_w(data):
    """Preserve original FragCoord.w = 1 / object-barycentric original clip W."""
    ops = list(helper['instructions'](data))
    bound = struct.unpack_from('<I', data, 12)[0]
    def new():
        nonlocal bound
        result = bound
        bound += 1
        return result
    scalar = next(a[0] for op, a in ops if op == 22 and a[1:] == (32,))
    pointer = next(a[0] for op, a in ops if op == 32 and a[1:] == (1, scalar))
    fragcoord = next(a[0] for op, a in ops if op == 71 and a[1:] == (11, 15))
    assert not any(op == 71 and a[1:] == (30, PROBE_CLIP_W_LOCATION) for op, a in ops)
    constants = {a[1]: a[2] for op, a in ops if op == 43}
    one = next(a[1] for op, a in ops if op == 43 and a[0] == scalar and a[2] == 0x3f800000)
    pointers = {a[1] for op, a in ops if op == 65 and a[2] == fragcoord and len(a) == 4 and constants.get(a[3]) == 3}
    # Refuse a shader needing other FragCoord components; those would also need
    # reconstruction from the original projection before such a probe is valid.
    assert all(a[1] in pointers for op, a in ops if op == 65 and a[2] == fragcoord)
    assert not any(op == 61 and a[2] == fragcoord for op, a in ops)
    variable = new()
    result, decorated, declared, replacements = [], False, False, 0
    for op, a in ops:
        if not decorated and 19 <= op <= 39:
            result.append((71, (variable, 30, PROBE_CLIP_W_LOCATION)))
            decorated = True
        if not declared and op == 54:
            result.append((59, (pointer, variable, 1)))
            declared = True
        if op == 15:
            a = (*a, variable)
        if op == 61 and a[2] in pointers:
            value = new()
            result.append((61, (scalar, value, variable)))
            result.append((136, (scalar, a[1], one, value)))
            replacements += 1
        else:
            result.append((op, a))
    assert replacements > 0
    words = list(struct.unpack('<5I', data[:20]))
    words[3] = bound
    for op, a in result:
        words += [((len(a)+1)<<16)|op, *a]
    return struct.pack('<'+str(len(words))+'I', *words), replacements


def build_fixture(capture, material, output, probe=False,ray_hits=None,derivative_quads=False,native_adapter=None,planar_height=None,gpu_ray_chain=False,gpu_vertices=False,native_feedback=False,gpu_geometry=False):
    assert not gpu_ray_chain or native_adapter, 'GPU ray chain requires the native masked material converter'
    assert not gpu_geometry or (native_feedback and gpu_vertices and gpu_ray_chain and planar_height is not None), 'GPU geometry requires the verified native planar probe camera'
    scene = json.loads((capture / 'scene.json').read_text())
    manifest = json.loads((material / 'bindings.json').read_text())
    images = json.loads((material / 'images.json').read_text())
    assert manifest['frame'] == scene['frame'] and images['fence_retired']
    draw = next(d for d in scene['draws'] if d['draw'] == manifest['draw'])
    hardware_hits={}
    if ray_hits is not None:
        report=json.loads(ray_hits.read_text())
        assert report['result']=='PASS' and report['frame']==scene['frame'] and report['draw']==draw['draw']
        hardware_hits={tuple(hit['pixel']):hit for hit in report['hardware_hits']}
    assert draw['fs'] == manifest['fs'] and draw['mode'] == 4 and draw['indexed'] and draw['command_i'][3] == 1
    assert draw['viewport'][:2] == [0, 0]
    vertex = helper['Program']((capture / draw['vs_file']).read_bytes())
    vertex_data = (capture / draw['vs_file']).read_bytes()
    fragment_data = (capture / draw['fs_file']).read_bytes()
    compute_shader, compute_info = compute_adapter['compute'](fragment_data,derivative_quads)
    if native_adapter:
        destination=output.with_suffix('.native.compute.spv')
        with tempfile.TemporaryDirectory(prefix='sp2-material-convert-') as temp:
            temporary=Path(temp)
            (temporary/'input.spv').write_bytes((capture/draw['fs_file']).read_bytes())
            mode=('quads' if derivative_quads else 'lod0')+('-masked' if gpu_ray_chain else '')
            converted=subprocess.run([str(native_adapter),'input.spv','output.spv',mode],cwd=temporary,capture_output=True,text=True)
            if converted.returncode:
                raise RuntimeError('native material conversion failed: '+converted.stderr)
            destination.write_bytes((temporary/'output.spv').read_bytes())
        native_info=json.loads(converted.stdout)
        assert native_info.get('input_validity_mask',False)==gpu_ray_chain
        assert [(i['location'],i['variable'],i['fragcoord']) for i in native_info['inputs']]==[(i['location'],i['variable'],i['kind']=='fragcoord') for i in compute_info['inputs']]
        compute_shader=destination.read_bytes()
    sample_records, vertex_results, vertex_attributes = [], [], []
    vertex_compute = vertex_compute_info = None
    if gpu_vertices:
        assert gpu_ray_chain, 'GPU vertices require the GPU ray/material chain'
        with tempfile.TemporaryDirectory(prefix='sp2-vertex-prepare-') as temp:
            temporary=Path(temp);(temporary/'input.spv').write_bytes(vertex_data)
            locations=','.join(str(i['location']) for i in compute_info['inputs'])
            command=[str(root/'build/ray-query/reflection-vertex-convert.exe'),'input.spv','output.spv',locations]
            if native_feedback:command.append('--feedback')
            converted=subprocess.run(command,cwd=temporary,capture_output=True,text=True)
            if converted.returncode:
                raise RuntimeError('native vertex conversion failed: '+converted.stderr)
            vertex_compute=(temporary/'output.spv').read_bytes();vertex_compute_info=json.loads(converted.stdout)
        assert [o['location'] for o in vertex_compute_info['outputs']]==[i['location'] for i in compute_info['inputs']]
        validate_spirv(vertex_compute)
    fs = list(helper['instructions']((capture / draw['fs_file']).read_bytes()))
    types = {a[0]: (op, a[1:]) for op, a in fs if 19 <= op <= 33}
    bindings = {a[0]: a[2] for op, a in fs if op == 71 and a[1] == 33}
    shapes = {}
    for op, a in fs:
        if op == 59 and a[2] == 0:
            pointed = types[types[a[0]][1][1]]
            assert pointed[0] == 27
            image_type = types[pointed[1][0]]
            assert image_type[0] == 25
            shapes[bindings[a[1]]] = image_type[1]

    def path(directory, name):
        assert name and Path(name).name == name and '/' not in name and '\\' not in name
        return directory / name

    def range_bytes(role, slot):
        r = next(r for r in draw['ranges'] if r['role'] == role and r['stage'] == 0 and r['slot'] == slot)
        assert r['file'] and not r['gpu_written']
        return path(capture, r['file']).read_bytes()

    probe_info = None
    if probe:
        width = {1: 2, 2: 4}[draw['command_mask']]
        indices = struct.unpack_from('<3' + ('H' if width == 2 else 'I'), range_bytes('index', draw['command_mask']))
        a = next(a for a in draw['attributes'] if a['location'] == 0)
        stream = next(s for s in draw['streams'] if s['slot'] == a['stream'])
        positions = [helper['attribute'](range_bytes('vertex', a['stream']), (i+draw['command_i'][1])*stream['stride']+a['offset'], a['format'])[:3] for i in indices]
        vertex_data, probe_info = triangle_probe(vertex_data, vertex, positions)
        fragment_data, replacements = fragment_probe_w(fragment_data)
        if not derivative_quads:
            fragment_data, _ = compute_adapter['explicit_lod_zero'](fragment_data)
        probe_info['fragment_reciprocal_w_replacements'] = replacements
        probe_shader = output.with_suffix('.probe.vert.spv')
        probe_shader.write_bytes(vertex_data)
        validate_spirv(vertex_data)
        probe_shader = output.with_suffix('.probe.frag.spv')
        probe_shader.write_bytes(fragment_data)
        validate_spirv(fragment_data)

    uniform = {}
    for u in manifest['uniforms']:
        assert u['set'] == 0
        data = path(material, u['file']).read_bytes()
        assert len(data) == u['bytes'] and 0 < len(data) <= 65536
        if u['binding'] in uniform:
            assert uniform[u['binding']] == data
        uniform[u['binding']] = data
    assert sum(map(len, uniform.values())) <= 1 << 20
    assert not gpu_ray_chain or (probe and ray_hits and derivative_quads), 'GPU ray chain needs verified quad footprints and a triangle probe'
    planar_info = None
    if planar_height is not None:
        assert probe, 'planar camera is restricted to the diagnostic chart'
        assert uniform[4] == uniform[22], 'vertex/fragment cameras disagree'
        contracts = {stage: camera_adapter['camera_accesses']((capture/draw[stage+'_file']).read_bytes(), stage) for stage in ('vs', 'fs')}
        uniform[4], planar_info = camera_adapter['reflected_camera'](uniform[4], planar_height, root/'build/ray-query/reflection-camera-uniform-test.exe')
        uniform[22] = uniform[4]
        planar_info['access_contracts'] = contracts
        if ray_hits:
            assert report.get('planar_camera', {}).get('plane_y') == planar_height
            assert report['planar_camera']['reflected_eye'] == planar_info['reflected_eye']
    if probe:
        bindings = {a[0]: a[2] for op, a in vertex.ops if op == 71 and a[1] == 33}
        constants = {}
        primary_constants = {}
        for var, (_, storage) in vertex.vars.items():
            match = re.fullmatch('vp_c([0-9]+)', vertex.names.get(var, '')) if storage == 2 else None
            if match:
                data = uniform[bindings[var]]
                constants[int(match[1])-3] = struct.unpack('<'+str(len(data)//4)+'f', data)
                primary_data = (material/next(u['file'] for u in manifest['uniforms'] if u['binding'] == bindings[var])).read_bytes()
                primary_constants[int(match[1])-3] = struct.unpack('<'+str(len(primary_data)//4)+'f', primary_data)
        chart = helper['Program'](vertex_data)
        for index in indices:
            inputs = {}
            for location in vertex.inputs:
                a = next(a for a in draw['attributes'] if a['location'] == location)
                s = next(s for s in draw['streams'] if s['slot'] == a['stream'])
                inputs[location] = helper['attribute'](range_bytes('vertex', a['stream']), (index+draw['command_i'][1])*s['stride']+a['offset'], a['format'])
            original, projected = vertex.execute(inputs, constants), chart.execute(inputs, constants)
            if gpu_vertices:
                assert [i['location'] for i in vertex_compute_info['inputs']]==sorted(inputs)
                vertex_attributes.extend(value for item in vertex_compute_info['inputs'] for value in inputs[item['location']])
            if planar_info:
                primary = vertex.execute(inputs, primary_constants)
                # Authored UVs, normal/tangent and world position stay unchanged.
                for location in ('0', '1', '2', '3'):
                    assert original[location] == primary[location]
                assert original['4'][:3] == primary['4'][:3]
                delta = [original['4'][c]-planar_info['reflected_eye'][c] for c in range(3)]
                assert max(abs(original['5'][c]-delta[c]) for c in range(3)) < .0002
            assert all(original[k] == projected[k] for k in original if k != 'position')
            assert projected[str(PROBE_CLIP_W_LOCATION)] == original['position'][3]
            assert projected['position'][2:] == (.5, 1.) and all(abs(v) < .8001 for v in projected['position'][:2])
            vertex_results.append((original, projected))
        probe_info['sampled_vertex_varying_and_original_w_checks'] = len(indices)
        if planar_info:
            planar_info['verified_vertices'] = len(indices)
            planar_info['unchanged_varying_locations'] = [0,1,2,3]
            planar_info['world_position_unchanged'] = True
            planar_info['view_direction_checked_against_reflected_eye'] = True
        # Sample pixel centers well inside the diagnostic triangle. The chart W
        # is one, so its varying interpolation is object-barycentric and affine.
        w, h = draw['viewport'][2:]
        screen = [((b['position'][0]+1)*w/2, (1-b['position'][1])*h/2) for a, b in vertex_results]
        def barycentric(x, y):
            (ax, ay), (bx, by), (cx, cy) = screen
            denominator = (by-cy)*(ax-cx)+(cx-bx)*(ay-cy)
            a = ((by-cy)*(x-cx)+(cx-bx)*(y-cy))/denominator
            b = ((cy-ay)*(x-cx)+(ax-cx)*(y-cy))/denominator
            return a, b, 1-a-b
        # Verify any undefined VS channels are not loaded by this FS.
        fsops = list(helper['instructions']((capture / draw['fs_file']).read_bytes()))
        iconst = {a[1]: a[2] for op, a in fsops if op == 43}
        locations = {a[0]: a[2] for op, a in fsops if op == 71 and a[1] == 30}
        input_ids = {a[1] for op, a in fsops if op == 59 and a[2] == 1}
        accesses = {a[1]: (a[2], iconst.get(a[3])) for op, a in fsops if op == 65 and len(a) == 4 and a[2] in input_ids}
        for op, a in fsops:
            if op == 61 and a[2] in accesses:
                var, component = accesses[a[2]]
                if var in locations:
                    assert component in range(4) and all(v[0][str(locations[var])][component] is not None for v in vertex_results)
            elif op == 61 and a[2] in input_ids and a[2] in locations:
                assert all(x is not None for v in vertex_results for x in v[0][str(locations[a[2]])])
        for y in range(24, h, 48):
            for x in range(24, w, 48):
                weights = barycentric(x+.5, y+.5)
                if min(weights) < .08:
                    continue
                points=[(x,y),(x+1,y),(x,y+1),(x+1,y+1)] if derivative_quads else [(x,y)]
                for px,py in points:
                    raster_weights=weights=barycentric(px+.5,py+.5)
                    if hardware_hits:
                        hit=hardware_hits[px,py]
                        assert hit['primitive']==0 and min(hit['barycentric'])>=0 and abs(sum(hit['barycentric'])-1)<1e-5
                        weights=hit['barycentric']
                    data = []
                    for entry in compute_info['inputs']:
                        if entry['kind'] == 'fragcoord':
                            old_w = sum(weight*v[0]['position'][3] for weight, v in zip(weights, vertex_results))
                            data += [px+.5, py+.5, .5, 1/old_w]
                        else:
                            channel = [v[0][str(entry['location'])] for v in vertex_results]
                            data += [sum(weight*(value[c] if value[c] is not None else 0.) for weight, value in zip(weights, channel)) for c in range(4)]
                    sample_records.append({'pixel': [px, py], 'barycentric': weights,'raster_barycentric':raster_weights, 'inputs': data})
        assert len(sample_records) >= 20
        compute_path = output.with_suffix('.compute.spv')
        compute_path.write_bytes(compute_shader)
        validate_spirv(compute_shader)
    texture_state = {(t['set'], t['binding']): t for t in draw['textures'] if t.get('shader') == draw['fs']}
    textures = [dict(i, path=path(material, i['file'])) for i in images['images']]
    descriptors, inferred = [], []
    for binding in manifest['bindings']:
        number = binding['binding']
        assert binding['set'] == 2
        _, dim, depth, arrayed, ms, _, _ = shapes[number]
        assert dim in (1, 3) and not ms
        view_type = (6 if arrayed else 3) if dim == 3 else (5 if arrayed else 1)
        if binding['dummy']:
            assert not manifest['dummy_magenta']
            layers = 6 if dim == 3 else 1
            data = struct.pack('<f', 1.) * layers if depth else b'\0' * (4 * layers)
            textures.append({'format': 126 if depth else 37, 'width': 1, 'height': 1, 'levels': 1, 'layers': layers,
                             'aspect': 2 if depth else 1, 'mips': [{'level': 0, 'offset': 0, 'width': 1, 'height': 1}], 'data': data})
            index = len(textures) - 1
            mapping, base, levels, layer, count = [0] * 4, 0, 1, 0, layers
            fmt = textures[index]['format']
        else:
            index = binding['image']
            image, view = textures[index], binding['view']
            # Explicit pool views are recorded. For default views only the image's
            # native mapping was captured, so report that reconstruction boundary.
            if view['has_swizzle'] or view['swizzle']:
                mapping = [((view['swizzle'] >> (8 * i)) & 255) + 1 for i in range(4)]
                assert all(1 <= x <= 6 for x in mapping)
            else:
                mapping = binding['native_swizzle']
                inferred.append(number)
            formats = {0x25: 37, 0x37: 43, 0x38: 43, 0x46: 134, 0x49: 139, 0x4b: 141, 0x4c: 142}
            if view['format'] and view['format'] not in formats and 'actual_view' not in binding:
                raise ValueError('view format needs exact native metadata')
            fmt = formats.get(view['format'],image['format'])
            base = min(view['base_level'], image['levels'] - 1)
            levels = min(view['levels'] or image['levels'] - base, image['levels'] - base)
            layer = min(view['min_layer'], image['layers'] - 1)
            count = min(view['layers'] or image['layers'] - layer, image['layers'] - layer)
            if view_type == 1:
                count = 1
            elif view_type == 3:
                count = 6
            elif view_type == 6:
                count -= count % 6
            if 'actual_view' in binding:
                actual=binding['actual_view']
                view_type,fmt,mapping,base,levels,layer,count=actual['type'],actual['format'],actual['components'],actual['base_level'],actual['levels'],actual['min_layer'],actual['layers']
                if number in inferred:
                    inferred.remove(number)
                assert actual['aspect']==image['aspect']
        s = texture_state[2, number]['sampler']
        m = s['min_filter']
        wrap = lambda value: {1: 0, 2: 4, 3: 4, 4: 4, 5: 3, 6: 1}.get(value, 2)
        lod_min = 0. if m <= 1 else max(0., s['lod_min'])
        lod_max = 0.25 if m <= 1 else max(lod_min, s['lod_max'])
        border = 4 if s['border'][3] > .5 and s['border'][0] > .5 else 2 if s['border'][3] > .5 else 0
        descriptors.append({'words': [number, index, view_type, fmt, *mapping, base, levels, layer, count,
                                      int(m in (1, 3, 5)), int(s['mag_filter'] == 1), int(m in (4, 5)), *map(wrap, s['wrap'])],
                            'floats': [s['lod_bias'], lod_min, lod_max, min(16., s['anisotropy'])],
                            'tail': [int(binding['shadow']), max(0, min(7, s['compare_func'] - 1)) if binding['shadow'] else 7, border]})
    with output.open('wb') as f:
        def words(*values):
            f.write(struct.pack('<' + str(len(values)) + 'I', *values))
        def blob(data):
            words(len(data))
            f.write(data)
        f.write(b'S2MAT007' if gpu_geometry else b'S2MAT006' if native_feedback else b'S2MAT005' if gpu_vertices else b'S2MAT004' if gpu_ray_chain else b'S2MAT002')
        words(*draw['viewport'][2:])
        blob(vertex_data)
        blob(fragment_data)
        words(len(uniform))
        for number, data in sorted(uniform.items()):
            words(number)
            blob(data)
        words(len(textures))
        for image in textures:
            words(image['format'], image['width'], image['height'], image['layers'], image['levels'], image['aspect'], len(image['mips']))
            for mip in image['mips']:
                words(mip['offset'], mip['width'], mip['height'])
            blob(image['data'] if 'data' in image else image['path'].read_bytes())
        words(len(descriptors))
        for desc in descriptors:
            words(*desc['words'])
            f.write(struct.pack('<4f', *desc['floats']))
            words(*desc['tail'])
        attributes, streams = [], {}
        formats = {0x22: 106, 0x69: 65, 0x26: 38, 0x11: 83, 0x12: 77, 0x13: 78, 0x16: 103, 0x0d: 16, 0x0e: 17}
        for location in vertex.inputs:
            a = next(a for a in draw['attributes'] if a['location'] == location)
            s = next(s for s in draw['streams'] if s['slot'] == a['stream'])
            assert not s['divisor'] and 0 < s['stride'] <= 256
            streams[s['slot']] = s['stride'], range_bytes('vertex', s['slot'])
            attributes.append((location, s['slot'], formats[a['format']], a['offset']))
        words(len(streams))
        for slot, (stride, data) in sorted(streams.items()):
            words(slot, stride)
            blob(data)
        words(len(attributes))
        for a in attributes:
            words(*a)
        count, base, first, instances = draw['command_i']
        assert instances == 1 and draw['command_mask'] in (1, 2)
        words(draw['command_mask'] - 1, 3 if probe else count, base & 0xffffffff, first)
        blob(range_bytes('index', draw['command_mask']))
        words(len(sample_records), len(compute_info['inputs']))
        if sample_records:
            blob(compute_shader)
            blob(b''.join(struct.pack('<'+str(len(s['inputs']))+'f', *s['inputs']) for s in sample_records))
        if gpu_ray_chain:
            assembler = root/'build/ray-query/reflection_material_inputs.comp.spv'
            subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/glslangValidator.exe','-V','--target-env','vulkan1.2',str(root/'runtime/shaders/reflection_material_inputs.comp'),'-o',str(assembler)],check=True,capture_output=True)
            subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/spirv-val.exe','--target-env','vulkan1.2',str(assembler)],check=True)
            fragcoord = next((n for n,entry in enumerate(compute_info['inputs']) if entry['kind']=='fragcoord'),0xffffffff)
            words(fragcoord)
            blob((root/'build/ray-query/ray_query_reflections.comp.spv').read_bytes())
            blob(assembler.read_bytes())
            ray_data=ray_hits.with_suffix('.bin').read_bytes()
            assert ray_data[:8]==b'S2RTSCN1' and struct.unpack_from('<3I',ray_data,8)==(3,3,len(sample_records))
            blob(ray_data)
            varying_values=[]
            for original,chart in vertex_results:
                for entry in compute_info['inputs']:
                    value=(original['position'] if gpu_vertices else [0,0,0,original['position'][3]]) if entry['kind']=='fragcoord' else original[str(entry['location'])]
                    varying_values.extend(0 if x is None else x for x in value)
            vertex_output_bytes=struct.pack('<'+str(len(varying_values))+'f',*varying_values)
            blob(vertex_output_bytes)
            output.with_suffix('.vertex-outputs.bin').write_bytes(vertex_output_bytes)
            if gpu_vertices:
                words(len(vertex_compute_info['inputs']))
                blob(vertex_compute)
                blob(struct.pack('<'+str(len(vertex_attributes))+'f',*vertex_attributes))
            if gpu_geometry:
                assert native_feedback and planar_info is not None, 'GPU geometry fixture requires the verified native camera contract'
                shader=root/'build/ray-query/reflection_geometry_inputs.comp.spv'
                subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/glslangValidator.exe','-V','--target-env','vulkan1.2',str(root/'runtime/shaders/reflection_geometry_inputs.comp'),'-o',str(shader)],check=True,capture_output=True)
                subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/spirv-val.exe','--target-env','vulkan1.2',str(shader)],check=True)
                blob(shader.read_bytes())
                camera=struct.unpack('<'+str(len(uniform[4])//4)+'f',uniform[4])
                blob(struct.pack('<4I16f',3,len(compute_info['inputs']),fragcoord,0,*camera[:12],camera[28],camera[33],0,0))
    if sample_records:
        output.with_suffix('.samples.json').write_text(json.dumps(sample_records, indent=2)+'\n')
    return {'frame': scene['frame'], 'draw': draw['draw'], 'vs': draw['vs'], 'fs': draw['fs'], 'viewport': draw['viewport'][2:],
            'images': len(textures), 'uniform_descriptors': len(uniform), 'sampled_descriptors': len(descriptors),
            'default_view_mapping_reconstructed_from_native_image': inferred,
            'native_image_view_identity_independently_verified': not inferred,
            'original_depth_blend_composition_replayed': False, 'camera_independent_shading': False,
            'diagnostic_triangle_projection': probe_info, 'original_vertex_position_overridden': probe,
            'explicit_material_samples': len(sample_records), 'compute_adapter': compute_info,
            'sample_barycentrics_from_hardware_ray_hits': bool(hardware_hits),
            'filtering':'implicit derivatives in 2x2 compute quads' if derivative_quads else 'diagnostic fixed LOD zero',
            'native_runtime_material_converter':bool(native_adapter),
            'planar_camera_diagnostic':planar_info,
            'gpu_ray_hit_to_material_inputs':gpu_ray_chain,
            'material_input_validity_mask':gpu_ray_chain,
            'material_sample_abi':2 if gpu_ray_chain else 1,
            'gpu_vertex_evaluation':gpu_vertices,'vertex_compute':vertex_compute_info,
            'native_vertex_fetch':native_feedback,
            'gpu_geometry_assembly':gpu_geometry,
            'fixture_abi':7 if gpu_geometry else 6 if native_feedback else 5 if gpu_vertices else 4 if gpu_ray_chain else 2,
            'fixture_bytes': output.stat().st_size, 'fixture_sha256': hashlib.sha256(output.read_bytes()).hexdigest()}


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('material', type=Path)
    parser.add_argument('--prepare-only', action='store_true')
    parser.add_argument('--triangle-probe', action='store_true', help='Test material varyings on a chart when captured geometry is outside the camera.')
    parser.add_argument('--ray-hits',type=Path,help='Use verified hardware-hit barycentrics from trace-reflection-material.py.')
    parser.add_argument('--derivative-quads',action='store_true',help='Preserve implicit texture filtering using supported compute derivative quads.')
    parser.add_argument('--native-adapter',type=Path,help='Use the runtime C++ material converter executable, checked against the reference input layout.')
    parser.add_argument('--planar-height',type=float,help='Diagnostic mirrored camera plane; requires triangle probe, not a live/gamewide mode.')
    parser.add_argument('--gpu-ray-chain',action='store_true',help='Trace rays, interpolate material inputs and shade them in one GPU submission; offline only.')
    parser.add_argument('--gpu-vertices',action='store_true',help='Evaluate the original vertex shader on GPU before the ray/material handoff; attributes are still CPU decoded.')
    parser.add_argument('--native-feedback',action='store_true',help='Use native GPU attribute fetch and the original vertex execution model; requires supported transform feedback.')
    parser.add_argument('--gpu-geometry',action='store_true',help='Assemble ray-tracing geometry from native GPU vertex outputs; requires the verified planar probe camera.')
    args = parser.parse_args()
    if args.gpu_geometry:args.native_feedback=True;args.gpu_ray_chain=True
    if args.native_feedback:args.gpu_vertices=True
    output = args.material.resolve() / (('offline-ray-replay' if args.ray_hits else 'offline-replay')+('-quads' if args.derivative_quads else '')+('-native' if args.native_adapter else '')+('-planar' if args.planar_height is not None else '')+('-gpu' if args.gpu_ray_chain else '')+('-fetch' if args.native_feedback else '-vertices' if args.gpu_vertices else '')+('-geometry' if args.gpu_geometry else ''))
    output.mkdir(exist_ok=True)
    result = build_fixture(args.capture.resolve(), args.material.resolve(), output / 'material.bin', args.triangle_probe,args.ray_hits,args.derivative_quads,args.native_adapter.resolve() if args.native_adapter else None,args.planar_height,args.gpu_ray_chain,args.gpu_vertices,args.native_feedback,args.gpu_geometry)
    (output / 'preparation.json').write_text(json.dumps(result, indent=2) + '\n')
    if not args.prepare_only:
        if subprocess.check_output(['powershell', '-NoProfile', '-Command', "@(Get-Process -Name 'sp2-v552*' -ErrorAction SilentlyContinue).Count"], text=True).strip() != '0':
            raise SystemExit('Close gameplay before compiling/running the offline material replay.')
        def posix(path):
            p = path.resolve()
            return '/mnt/' + p.drive[0].lower() + '/' + p.as_posix()[3:]
        sdk = Path('C:/VulkanSDK/1.4.363.1')
        exe = root / 'build/ray-query/reflection-material-replay.exe'
        subprocess.run(['wsl', '-d', 'Ubuntu', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O1', '-static', '-I/home/hexa/vkheaders/include', '-I'+posix(root/'runtime/src'), '-I'+posix(root/'runtime/include'), posix(root / 'tools/tests/windows/reflection-material-replay.cpp'), posix(root/'runtime/src/nvn/reflection_image_capture.cpp'),posix(root/'runtime/src/nvn/reflection_material_inputs.cpp'),posix(root/'runtime/src/nvn/reflection_geometry_inputs.cpp'),posix(root/'runtime/src/nvn/reflection_vertex_capture.cpp'),posix(root/'runtime/src/nvn/ray_query_reflections.cpp'), posix(root/'runtime/src/nvn/nvn_spirv_patch.cpp'), posix(sdk / 'Lib/vulkan-1.lib'), '-o', posix(exe)], check=True)
        env = os.environ.copy()
        env['VK_IMPLICIT_LAYER_PATH'] = str(root / 'build/ray-query/empty-implicit-layers')
        runs = []
        for label, zero_image in (('original', -1), ('repeat', -1), ('zero-color-map', 6), ('zero-screen-input', 3), ('neutral-screen-input', -5)):
            # Native iostream paths still obey MAX_PATH on some Windows builds.
            # Run inside the private output folder instead of lengthening paths
            # with absolute worktree/capture prefixes.
            command=[str(exe), 'material.bin', label + '.rgba32f', str(zero_image)]
            if args.derivative_quads:
                command.append('quads')
            r = subprocess.run(command, cwd=output, capture_output=True, text=True, env=env, timeout=60)
            print(r.stdout, r.stderr, flush=True)
            r.check_returncode()
            runs.append({'label': label, 'zero_image': zero_image, 'stdout': r.stdout, 'stderr': r.stderr})
        import array
        original = (output/'original.rgba32f').read_bytes()
        samples = array.array('f', (output/'original.rgba32f.samples.bin').read_bytes())
        pixels = array.array('f', original)
        assert original == (output/'repeat.rgba32f').read_bytes()
        assert (output/'original.rgba32f.samples.bin').read_bytes() == (output/'repeat.rgba32f.samples.bin').read_bytes()
        records = json.loads((output/'material.samples.json').read_text())
        gpu_input_validation = None
        if args.gpu_ray_chain:
            hits=(output/'original.rgba32f.hits.bin').read_bytes()
            inputs=array.array('f',(output/'original.rgba32f.inputs.bin').read_bytes())
            vertices=array.array('f',(output/'material.vertex-outputs.bin').read_bytes())
            gpu_vertex_validation=None
            gpu_geometry_validation=None
            if args.gpu_vertices:
                actual_vertices=array.array('f',(output/'original.rgba32f.vertices.bin').read_bytes())
                assert len(actual_vertices)==len(vertices) and actual_vertices.tobytes()==(output/'repeat.rgba32f.vertices.bin').read_bytes()
                vertex_error=max(abs(a-b) for a,b in zip(actual_vertices,vertices))
                vertex_relative=max(abs(a-b)/max(1.,abs(b)) for a,b in zip(actual_vertices,vertices))
                assert all(math.isfinite(v) for v in actual_vertices) and vertex_error<.001 and vertex_relative<2e-6
                gpu_vertex_validation={'vertices':3,'maximum_scalar_error':vertex_error,'maximum_normalized_scalar_error':vertex_relative,'cpu_vertex_outputs_poisoned':True,'repeat_byte_identical':True,'attributes_cpu_decoded':not args.native_feedback,'native_gpu_fetch':args.native_feedback}
                vertices=actual_vertices
            if args.gpu_geometry:
                world=(output/'original.rgba32f.world.bin').read_bytes()
                assert len(world)==36 and world==(output/'repeat.rgba32f.world.bin').read_bytes()
                reference=struct.unpack_from('<9f',args.ray_hits.with_suffix('.bin').read_bytes(),20)
                positions=struct.unpack('<9f',world)
                world_error=max(abs(a-b) for a,b in zip(positions,reference))
                assert all(math.isfinite(v) for v in positions) and world_error<.001
                assert all('3 GPU geometry NaN/infinity/overflow rejection cases' in r['stdout'] for r in runs)
                gpu_geometry_validation={'vertices':3,'maximum_world_position_error':world_error,'repeat_byte_identical':True,'cpu_as_vertices_initialized_degenerate':True,'world_positions_assembled_on_gpu':True,'no_intermediate_host_readback':True,'api_rejection_cases':12,'gpu_rejection_cases':3,'finite_position_checks':36,'fenced_as_rebuild_and_retrace_passed':True}
            stride=len(result['compute_adapter']['inputs'])
            assert len(hits)==len(records)*32 and len(inputs)==len(records)*stride*4 and len(vertices)==3*stride*4
            assert hits==(output/'repeat.rgba32f.hits.bin').read_bytes()
            assert inputs.tobytes()==(output/'repeat.rgba32f.inputs.bin').read_bytes()
            error=relative_error=conditioned_error=bary_error=0.
            for n,record in enumerate(records):
                hit,primitive,instance,reserved,distance,u,v,unused=struct.unpack_from('<4I4f',hits,n*32)
                assert hit==1 and primitive==instance==reserved==0
                weights=(1-u-v,u,v)
                bary_error=max(bary_error,max(abs(a-b) for a,b in zip(weights,record['barycentric'])))
                for slot,entry in enumerate(result['compute_adapter']['inputs']):
                    expected=[sum(weights[vertex]*vertices[(vertex*stride+slot)*4+c] for vertex in range(3)) for c in range(4)]
                    magnitude=[sum(abs(weights[vertex]*vertices[(vertex*stride+slot)*4+c]) for vertex in range(3)) for c in range(4)]
                    if entry['kind']=='fragcoord':
                        magnitude=[*map(abs,record['inputs'][slot*4:slot*4+3]),magnitude[3]/(expected[3]*expected[3])]
                        expected=[*record['inputs'][slot*4:slot*4+3],1/expected[3]]
                    for c in range(4):
                        actual=inputs[(n*stride+slot)*4+c]
                        assert math.isfinite(actual)
                        delta=abs(actual-expected[c])
                        error=max(error,delta);relative_error=max(relative_error,delta/max(1.,abs(expected[c])))
                        conditioned_error=max(conditioned_error,delta/max(1.,magnitude[c]))
            # Normalize against the magnitude of the weighted source terms.
            # Dividing by the small final value alone is not a floating-point
            # forward-error bound when terms cancel near the camera plane.
            assert bary_error<2e-6 and conditioned_error<2e-6 and error<.001
            assert all('11 GPU material-input' in r['stdout'] and '3696 statuses and masked colors checked' in r['stdout'] for r in runs)
            gpu_input_validation={'samples':len(records),'vec4_slots_per_sample':stride,'maximum_scalar_error':error,'maximum_normalized_scalar_error':relative_error,
                                  'maximum_conditioned_scalar_error':conditioned_error,
                                  'maximum_barycentric_difference_from_reference_run':bary_error,'cpu_precomputed_inputs_poisoned':True,
                                  'no_intermediate_host_readback':True,'repeat_hits_and_inputs_byte_identical':True,
                                  'gpu_rejection_cases':11,'gpu_status_and_masked_color_checks':3696,'api_rejection_cases':10,
                                  'synchronization_validation_enabled':True,'vertex_outputs_cpu_replayed_not_gpu_generated':not args.gpu_vertices,
                                  'gpu_vertex_validation':gpu_vertex_validation,'gpu_geometry_validation':gpu_geometry_validation}
        differences = []
        encoded_differences = []
        def srgb(value):
            value = max(0., min(1., value))
            return (12.92*value if value <= .0031308 else 1.055*value**(1/2.4)-.055)*255
        for i, record in enumerate(records):
            x, y = record['pixel']
            at = (y*result['viewport'][0]+x)*4
            differences.extend(abs(samples[i*4+c]-pixels[at+c]) for c in range(4))
            encoded_differences.extend(abs(srgb(samples[i*4+c])-srgb(pixels[at+c])) for c in range(3))
        assert len(samples)==len(records)*4
        raster_reference_errors = {}
        hardware_errors = {}
        if args.ray_hits:
            # Ray intersections return rounded barycentrics, not the exact
            # chart pixel's coordinates. Prove conversion separately with exact
            # raster weights; then bound the propagated hit error in linear and
            # display units instead of claiming the coordinates are identical.
            reference = build_fixture(args.capture.resolve(),args.material.resolve(),output/'raster-reference.bin',
                                      args.triangle_probe,None,args.derivative_quads,args.native_adapter.resolve() if args.native_adapter else None,args.planar_height)
            reference_records = json.loads((output/'raster-reference.samples.json').read_text())
            for label, image in (('original',-1),('neutral-screen-input',-5)):
                command=[str(exe),'raster-reference.bin','reference-'+label+'.rgba32f',str(image)]
                if args.derivative_quads:
                    command.append('quads')
                r=subprocess.run(command,cwd=output,capture_output=True,text=True,env=env,timeout=60)
                print(r.stdout,r.stderr,flush=True)
                r.check_returncode()
                ref_samples=array.array('f',(output/('reference-'+label+'.rgba32f.samples.bin')).read_bytes())
                ref_pixels=array.array('f',(output/('reference-'+label+'.rgba32f')).read_bytes())
                assert len(ref_samples)==len(reference_records)*4
                error=max(abs(ref_samples[i*4+c]-ref_pixels[(record['pixel'][1]*result['viewport'][0]+record['pixel'][0])*4+c]) for i,record in enumerate(reference_records) for c in range(4))
                assert error<1e-5, ('exact raster-input material mismatch',label,error)
                raster_reference_errors[label]=error
                hit_samples=array.array('f',(output/(label+'.rgba32f.samples.bin')).read_bytes())
                linear_error=max(abs(hit_samples[i*4+c]-ref_pixels[(record['pixel'][1]*result['viewport'][0]+record['pixel'][0])*4+c]) for i,record in enumerate(records) for c in range(4))
                encoded_error=max(abs(srgb(hit_samples[i*4+c])-srgb(ref_pixels[(record['pixel'][1]*result['viewport'][0]+record['pixel'][0])*4+c])) for i,record in enumerate(records) for c in range(3))
                assert linear_error<1e-4 and encoded_error<.5, ('hardware hit error exceeded half an sRGB8 code value',label,linear_error,encoded_error)
                hardware_errors[label]={'linear_absolute':linear_error,'srgb8_code':encoded_error}
        else:
            assert max(differences)<1e-5
        interventions = {}
        for label in ('zero-color-map', 'zero-screen-input', 'neutral-screen-input'):
            changed = array.array('f', (output/(label+'.rgba32f')).read_bytes())
            delta = [max(abs(pixels[n+c]-changed[n+c]) for c in range(3)) for n in range(0,len(pixels),4) if pixels[n]!=-1]
            interventions[label] = {'changed_pixels': sum(d>1e-6 for d in delta), 'max_rgb_delta': max(delta), 'mean_max_rgb_delta': sum(delta)/len(delta)}
        result.update(runs=runs, gpu_replay_completed=True, production_module_normalization_used=True,
                      repeat_is_byte_identical=True, compute_raster_material_samples_compared=len(records),
                      compute_raster_max_absolute_error=max(differences),
                      hardware_hit_max_srgb8_code_error=max(encoded_differences) if args.ray_hits else None,
                      exact_raster_input_reference_errors=raster_reference_errors,
                      hardware_hit_error_by_input=hardware_errors,
                      gpu_input_validation=gpu_input_validation,
                      hardware_error_budget={'linear_absolute':1e-4,'srgb8_code':.5} if args.ray_hits else None,
                      interventions=interventions, gameplay_started=False)
        (output / 'replay.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))
