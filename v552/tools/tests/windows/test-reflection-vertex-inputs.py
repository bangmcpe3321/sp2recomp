"""Compare captured vertex material outputs against GPU execution, without gameplay.

Rewraps supported straight-line vertex math as a compute entry point. The original
arithmetic and uniform accesses remain intact. IO conversion is diagnostic only.
"""
from pathlib import Path
import argparse
import json
import math
import os
import re
import runpy
import struct
import subprocess

root = Path(__file__).resolve().parents[3]
reference = runpy.run_path(str(root / 'tools/reflection-vertex-inputs.py'))
Program = reference['Program']


def wrap(data, program):
    original = list(reference['instructions'](data))
    bound = struct.unpack_from('<I', data, 12)[0]
    types, decorations, declarations, body = [], [], [], []

    def identifier():
        nonlocal bound
        value = bound
        bound += 1
        return value

    def emit(target, op, *args):
        target.append((op, args))

    def typ(op, *args):
        for result, (old_op, old_args) in program.types.items():
            if old_op == op and old_args == args:
                return result
        value = identifier()
        emit(types, op, value, *args)
        return value

    void = typ(19)
    scalar = typ(22, 32)
    uint = typ(21, 32, 0)
    v4 = typ(23, scalar, 4)
    v3uint = typ(23, uint, 3)
    fn = typ(33, void)
    input_pointer = typ(32, 1, v3uint)
    input_scalar_pointer = typ(32, 1, uint)
    constants = {}

    def constant(number):
        if number not in constants:
            constants[number] = identifier()
            emit(types, 43, uint, constants[number], number)
        return constants[number]

    array = typ(29, v4)
    block = typ(30, array)
    storage_pointer = typ(32, 12, block)
    storage_v4_pointer = typ(32, 12, v4)
    private_v4_pointer = typ(32, 6, v4)
    emit(decorations, 71, array, 6, 16)  # ArrayStride
    emit(decorations, 71, block, 2)  # Block
    emit(decorations, 72, block, 0, 35, 0)  # Offset
    gid, incoming, outgoing, wrapper = (identifier() for _ in range(4))
    emit(declarations, 59, input_pointer, gid, 1)
    emit(decorations, 71, gid, 11, 28)  # GlobalInvocationId
    for value, binding in ((incoming, 0), (outgoing, 1)):
        emit(declarations, 59, storage_pointer, value, 12)
        emit(decorations, 71, value, 34, 3)
        emit(decorations, 71, value, 33, binding)
    inputs = sorted(program.inputs)
    outputs = [*sorted(program.outputs), 'position']
    old_function = next(a[1] for op, a in original if op == 54)
    emit(body, 54, void, wrapper, 0, fn)
    emit(body, 248, identifier())
    index_pointer, vertex, input_base, output_base = (identifier() for _ in range(4))
    emit(body, 65, input_scalar_pointer, index_pointer, gid, constant(0))
    emit(body, 61, uint, vertex, index_pointer)
    emit(body, 132, uint, input_base, vertex, constant(len(inputs)))
    emit(body, 132, uint, output_base, vertex, constant(len(outputs)))
    for slot, location in enumerate(inputs):
        index, pointer, value = (identifier() for _ in range(3))
        emit(body, 128, uint, index, input_base, constant(slot))
        emit(body, 65, storage_v4_pointer, pointer, incoming, constant(0), index)
        emit(body, 61, v4, value, pointer)
        emit(body, 62, program.inputs[location], value)
    emit(body, 57, void, identifier(), old_function)
    for slot, location in enumerate(outputs):
        variable = program.position_var if location == 'position' else program.outputs[location]
        source = variable
        if location == 'position':
            source = identifier()
            emit(body, 65, private_v4_pointer, source, variable, constant(program.position[1]))
        value, index, pointer = (identifier() for _ in range(3))
        emit(body, 61, v4, value, source)
        emit(body, 128, uint, index, output_base, constant(slot))
        emit(body, 65, storage_v4_pointer, pointer, outgoing, constant(0), index)
        emit(body, 62, pointer, value)
    emit(body, 253)
    emit(body, 56)
    private = {v for v, (_, storage) in program.vars.items() if storage in (1, 3)}
    private_structs = {program.types[program.vars[v][0]][1][1] for v in private}
    new = []
    annotated = declared = False
    for op, args in original:
        a = list(args)
        if not annotated and 19 <= op <= 39:
            new.extend(decorations)
            annotated = True
        if not declared and op == 54:
            new.extend(types)
            new.extend(declarations)
            declared = True
        if op == 15:
            name = b'reflection_vertex_replay\0'
            name += b'\0' * (-len(name) % 4)
            emit(new, 15, 5, wrapper, *struct.unpack('<' + str(len(name) // 4) + 'I', name), gid)
            emit(new, 16, wrapper, 17, 1, 1, 1)
            continue
        if op == 16:
            continue
        if op == 71 and a[0] in private and a[1] in (11, 13, 14, 15, 16, 17, 18, 30, 31, 32):
            continue
        if op == 71 and a[0] in private_structs and a[1] == 2:
            continue
        if op == 72 and a[0] in private_structs and a[2] in (11, 18):
            continue
        if op == 32 and a[1] in (1, 3):
            a[1] = 6  # Private
        if op == 59 and a[1] in private:
            a[2] = 6
        emit(new, op, *a)
    new.extend(body)
    words = list(struct.unpack('<5I', data[:20]))
    words[3] = bound
    for op, a in new:
        words += [((len(a) + 1) << 16) | op, *a]
    return struct.pack('<' + str(len(words)) + 'I', *words), inputs, outputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    args = parser.parse_args()
    capture = args.capture.resolve()
    if subprocess.check_output(['powershell', '-NoProfile', '-Command', "@(Get-Process -Name 'sp2-v552*' -ErrorAction SilentlyContinue).Count"], text=True).strip() != '0':
        raise SystemExit('Close gameplay before compiling/running offline GPU tests.')
    report = json.loads((capture / 'vertex-inputs.json').read_text())
    scene = json.loads((capture / 'scene.json').read_text())
    output = capture / 'vertex-gpu-validation'
    output.mkdir(exist_ok=True)
    sdk = Path('C:/VulkanSDK/1.4.363.1')
    exe = root / 'build/ray-query/reflection-vertex-replay.exe'

    def posix(path):
        p = path.resolve()
        return '/mnt/' + p.drive[0].lower() + '/' + p.as_posix()[3:]

    subprocess.run(['wsl', '-d', 'Ubuntu', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O1', '-static', '-I/home/hexa/vkheaders/include', posix(root / 'tools/tests/windows/reflection-vertex-replay.cpp'), posix(sdk / 'Lib/vulkan-1.lib'), '-o', posix(exe)], check=True)
    env = os.environ.copy()
    empty = root / 'build/ray-query/empty-implicit-layers'
    empty.mkdir(exist_ok=True)
    env['VK_IMPLICIT_LAYER_PATH'] = str(empty)
    cases, seen, checked, max_error = [], set(), 0, 0
    # One representative of every program that actually produces material varyings.
    for item in report['sampled_draws']:
        if item['vs'] in seen or len(item['samples'][0]['outputs']) <= 1:
            continue
        seen.add(item['vs'])
        draw = next(d for d in scene['draws'] if d['draw'] == item['draw'])
        data = (capture / draw['vs_file']).read_bytes()
        program = Program(data)
        converted, inputs, outputs = wrap(data, program)
        base = output / item['vs']
        raw = base.with_suffix('.raw.spv')
        raw.write_bytes(converted)
        shader = base.with_suffix('.comp.spv')
        subprocess.run([str(sdk / 'Bin/spirv-opt.exe'), '--remove-duplicates', str(raw), '-o', str(shader)], check=True)
        subprocess.run([str(sdk / 'Bin/spirv-val.exe'), '--target-env', 'vulkan1.2', str(shader)], check=True)
        bindings = {a[0]: a[2] for op, a in program.ops if op == 71 and a[1] == 33}
        blocks = []
        for var, (_, storage) in program.vars.items():
            match = re.fullmatch('vp_c([0-9]+)', program.names.get(var, '')) if storage == 2 else None
            if match:
                slot = int(match[1]) - 3
                r = next(r for r in draw['ranges'] if r['stage'] == 0 and r['role'] == 'uniform' and r['slot'] == slot)
                block = (capture / r['file']).read_bytes()
                blocks.append((bindings[var], block))
        fixture = base.with_suffix('.bin')
        payload = b'S2VTX001' + struct.pack('<4I', len(item['samples']), len(inputs), len(outputs), len(blocks))
        for binding, block in blocks:
            payload += struct.pack('<2I', binding, len(block)) + block
        for sample in item['samples']:
            for location in inputs:
                payload += struct.pack('<4f', *sample['inputs'][str(location)])
        fixture.write_bytes(payload)
        result = base.with_suffix('.out.bin')
        run = subprocess.run([str(exe), str(shader), str(fixture), str(result)], capture_output=True, text=True, env=env, timeout=30)
        if run.returncode:
            print(run.stdout, run.stderr, flush=True)
            run.check_returncode()
        actual = struct.unpack('<' + str(len(result.read_bytes()) // 4) + 'f', result.read_bytes())
        at, comparisons = 0, 0
        for sample in item['samples']:
            for location in outputs:
                expected = sample['outputs'][str(location)]
                for component in range(4):
                    value, reference_value = actual[at], expected[component]
                    at += 1
                    if reference_value is None:
                        continue
                    relative = abs(value - reference_value) / max(1, abs(reference_value), abs(value))
                    if not math.isfinite(value) or relative > 3e-5:
                        raise AssertionError((item['vs'], location, component, value, reference_value, relative))
                    max_error = max(max_error, relative)
                    comparisons += 1
        checked += comparisons
        cases.append({'vs': item['vs'], 'draw': item['draw'], 'vertices': len(item['samples']), 'defined_components_checked': comparisons, 'stdout': run.stdout, 'stderr': run.stderr})
        print(run.stdout.strip(), flush=True)
    result = {'result': 'PASS', 'programs': len(cases), 'defined_output_components_checked': checked,
              'max_relative_error': max_error, 'cases': cases, 'original_shader_arithmetic_preserved': True,
              'vertex_fetch_was_cpu_decoded': True, 'gameplay_started': False, 'material_shading_complete': False}
    (capture / 'vertex-gpu-validation.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps({k: v for k, v in result.items() if k != 'cases'}, indent=2))


if __name__ == '__main__':
    main()
