"""Offline scalar replay of supported captured vertex programs, including material varyings.

Rejects missing inputs and control flow instead of inventing UVs, normals or uniforms.
This is a diagnostic reference, not the runtime material implementation.
"""
import argparse
import collections
import ctypes
import json
import math
from pathlib import Path
import re
import struct


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


_crt = ctypes.CDLL('ucrtbase')
_fma = _crt.fmaf
_fma.argtypes = [ctypes.c_float] * 3
_fma.restype = ctypes.c_float


def fma(a, b, c):
    return float(_fma(a, b, c))


def instructions(data):
    if len(data) < 20 or len(data) > 4 << 20 or len(data) % 4:
        raise ValueError('SPIR-V byte bounds')
    words = struct.unpack('<' + str(len(data) // 4) + 'I', data)
    if words[0] != 0x07230203 or not 0 < words[3] <= 262144 or words[4]:
        raise ValueError('SPIR-V header')
    offset = 5
    while offset < len(words):
        size, op = words[offset] >> 16, words[offset] & 65535
        if not size or offset + size > len(words):
            raise ValueError('SPIR-V instruction bounds')
        yield op, words[offset + 1:offset + size]
        offset += size


def string(words):
    return struct.pack('<' + str(len(words)) + 'I', *words).split(b'\0')[0].decode('utf8')


class Program:
    def __init__(self, data):
        self.ops = list(instructions(data))
        self.names, self.types, self.constants, self.vars = {}, {}, {}, {}
        self.locations, self.builtins, self.imports = {}, {}, {}
        self.position = None
        functions, labels, entry = 0, 0, []
        active = False
        for op, a in self.ops:
            if op == 5:
                self.names[a[0]] = string(a[1:])
            elif op == 11:
                self.imports[a[0]] = string(a[1:])
            elif op == 15:
                entry.append(a[0])
            elif op == 71 and a[1] == 30:
                self.locations[a[0]] = a[2]
            elif op == 71 and a[1] == 11:
                self.builtins[a[0]] = a[2]
            elif op == 72 and a[2] == 11 and a[3] == 0:
                self.position = (a[0], a[1])
            elif op in (19, 20, 21, 22, 23, 28, 30, 32, 33):
                self.types[a[0]] = (op, a[1:])
            elif op == 43:
                kind, shape = self.types[a[0]]
                if kind not in (21, 22) or shape[0] != 32 or len(a) != 3:
                    raise ValueError('unsupported constant')
                self.constants[a[1]] = struct.unpack('<f' if kind == 22 else '<i' if shape[1] else '<I', struct.pack('<I', a[2]))[0]
            elif op == 59:
                self.vars[a[1]] = (a[0], a[2])
                if len(a) != 3:
                    raise ValueError('variable initializer unsupported')
            if op == 54:
                functions += 1
                active = True
            if active:
                if op not in (54, 56, 59, 61, 62, 65, 127, 129, 131, 133, 12, 248, 253):
                    raise ValueError('unsupported vertex operation ' + str(op))
                if op == 248:
                    labels += 1
                if op == 12 and (self.imports.get(a[2]) != 'GLSL.std.450' or a[3] not in (4, 32, 37, 40, 43, 50)):
                    raise ValueError('unsupported GLSL operation')
            if op == 56:
                active = False
        if functions != 1 or labels != 1 or entry != [0] or self.position is None:
            raise ValueError('not one straight-line vertex entry')
        if any(storage == 1 and variable not in self.locations for variable, (_, storage) in self.vars.items()):
            raise ValueError('builtin vertex inputs unsupported')
        self.inputs = {self.locations[v]: v for v, (_, s) in self.vars.items() if s == 1}
        self.outputs = {self.locations[v]: v for v, (_, s) in self.vars.items() if s == 3 and v in self.locations}
        self.position_var = next(v for v, (typ, storage) in self.vars.items() if storage == 3 and self.types[typ][1][1] == self.position[0])

    def execute(self, inputs, uniforms):
        values = dict(self.constants)
        pointers = {v: (v, ()) for v in self.vars}
        memory = {}

        def type_at(root, path):
            typ = self.types[self.vars[root][0]][1][1]
            for index in path:
                op, shape = self.types[typ]
                if op in (23, 28):
                    length = shape[1] if op == 23 else self.constants[shape[1]]
                    if not 0 <= index < length:
                        raise ValueError('composite index bounds')
                    typ = shape[0]
                elif op == 30 and 0 <= index < len(shape):
                    typ = shape[index]
                else:
                    raise ValueError('invalid pointer access')
            return typ

        def load(pointer):
            root, path = pointer
            typ = type_at(root, path)
            storage = self.vars[root][1]
            if storage == 1:
                value = inputs[self.locations[root]]
                for index in path:
                    value = value[index]
                return value
            if storage == 2:
                match = re.fullmatch('vp_c([0-9]+)', self.names.get(root, ''))
                if not match or len(path) != 3 or path[0] != 0:
                    raise ValueError('unsupported uniform access')
                slot, row, component = int(match[1]) - 3, path[1], path[2]
                if slot not in uniforms or row * 4 + component >= len(uniforms[slot]):
                    raise ValueError('missing uniform bytes')
                return uniforms[slot][row * 4 + component]
            if pointer in memory:
                return memory[pointer]
            # Only reconstruct fully initialized scalar components.
            op, shape = self.types[typ]
            if op == 23:
                return tuple(load((root, path + (i,))) for i in range(shape[1]))
            raise ValueError('uninitialized scalar read')

        def store(pointer, value):
            root, path = pointer
            if self.vars[root][1] not in (3, 7):
                raise ValueError('write to non-output/non-function storage')
            op, shape = self.types[type_at(root, path)]
            if op == 23:
                if not isinstance(value, tuple) or len(value) != shape[1]:
                    raise ValueError('vector store shape')
                for i, scalar in enumerate(value):
                    store((root, path + (i,)), scalar)
            elif op in (21, 22):
                if not isinstance(value, (float, int)) or not math.isfinite(value):
                    raise ValueError('nonfinite/scalar store')
                memory[pointer] = value
            else:
                raise ValueError('unsupported store type')

        active = False
        for op, a in self.ops:
            if op == 54:
                active = True
            if not active:
                continue
            if op == 65:
                root, path = pointers[a[2]]
                indexes = tuple(values[x] for x in a[3:])
                if any(not isinstance(x, int) for x in indexes):
                    raise ValueError('noninteger access chain')
                pointers[a[1]] = root, path + indexes
                type_at(root, path + indexes)
            elif op == 61:
                values[a[1]] = load(pointers[a[2]])
            elif op == 62:
                store(pointers[a[0]], values[a[1]])
            elif op in (127, 129, 131, 133):
                x = values[a[2]]
                y = values[a[3]] if op != 127 else 0
                if not isinstance(x, (float, int)) or not isinstance(y, (float, int)):
                    raise ValueError('vector arithmetic unsupported')
                values[a[1]] = f32(-x if op == 127 else x + y if op == 129 else x - y if op == 131 else x * y)
            elif op == 12:
                ext, x = a[3], [values[i] for i in a[4:]]
                if ext == 50:
                    result = fma(*x)
                elif ext == 32:
                    if x[0] <= 0:
                        raise ValueError('nonpositive inverse square root')
                    result = 1 / math.sqrt(x[0])
                elif ext == 4:
                    result = abs(x[0])
                elif ext in (37, 40):
                    result = (min if ext == 37 else max)(x)
                else:
                    result = min(max(x[0], x[1]), x[2])
                values[a[1]] = f32(result)
            elif op == 56:
                active = False
        # A vec4 varying may intentionally leave unused channels undefined.
        # Keep that state explicit; never supply invented zeros to a material.
        result = {}
        for location, var in self.outputs.items():
            typ = self.types[self.vars[var][0]][1][1]
            op, shape = self.types[typ]
            if op == 22:
                result[str(location)] = memory.get((var, ()))
                continue
            if op != 23:
                raise ValueError('unsupported output type')
            result[str(location)] = [memory.get((var, (i,))) for i in range(shape[1])]
        result['position'] = load((self.position_var, (self.position[1],)))
        return result


def attribute(data, offset, fmt):
    def snorm(value, bits):
        if value & (1 << (bits - 1)):
            value -= 1 << bits
        return f32(max(-1, value / ((1 << (bits - 1)) - 1)))
    shapes = {0x22: ('3f', 3), 0x2e: ('4f', 4), 0x11: ('2e', 2), 0x12: ('2H', 2), 0x13: ('2h', 2),
              0x0d: ('2B', 2), 0x0e: ('2b', 2),
              0x16: ('2f', 2), 0x25: ('4B', 4), 0x26: ('4b', 4)}
    required = 4 if fmt == 0x69 else struct.calcsize('<' + shapes[fmt][0]) if fmt in shapes else None
    if required is not None and (offset < 0 or offset + required > len(data)):
        raise ValueError('truncated vertex attribute')
    if fmt == 0x69:
        packed = struct.unpack_from('<I', data, offset)[0]
        value = [snorm(packed >> shift & ((1 << bits) - 1), bits) for shift, bits in ((0, 10), (10, 10), (20, 10), (30, 2))]
    elif fmt in shapes:
        shape, _ = shapes[fmt]
        value = list(struct.unpack_from('<' + shape, data, offset))
        if fmt in (0x12, 0x25, 0x0d):
            value = [f32(x / (65535 if fmt == 0x12 else 255)) for x in value]
        elif fmt in (0x13, 0x26, 0x0e):
            value = [f32(max(-1, x / (32767 if fmt == 0x13 else 127))) for x in value]
    else:
        raise ValueError('unsupported vertex format ' + hex(fmt))
    value += [0] * (3 - len(value)) + ([1] if len(value) < 4 else [])
    if len(value) != 4 or any(not math.isfinite(x) for x in value):
        raise ValueError('invalid attribute')
    return tuple(value)


def replay(capture):
    scene = json.loads((capture / 'scene.json').read_text())
    contracts = json.loads((capture / 'shader-contract-validation.json').read_text())
    matched = set(contracts['matched_programs'])
    cache, accepted, excluded = {}, [], collections.Counter()
    max_error, samples = 0, 0
    for draw in scene['draws']:
        if draw['vs'] not in matched:
            continue
        try:
            if draw['vs'] not in cache:
                try:
                    cache[draw['vs']] = Program((capture / draw['vs_file']).read_bytes())
                except (ValueError, KeyError, StopIteration):
                    cache[draw['vs']] = None
            program = cache[draw['vs']]
            if program is None:
                raise ValueError('unsupported full vertex program')
            if not draw['indexed'] or draw['command_i'][3] != 1:
                raise ValueError('unsupported topology/instancing')

            def payload(role, slot):
                r = next(r for r in draw['ranges'] if r['stage'] == 0 and r['role'] == role and r['slot'] == slot)
                if r['gpu_written'] or not r['file']:
                    raise ValueError('missing readonly input')
                name = r['file']
                if Path(name).name != name or '/' in name or '\\' in name:
                    raise ValueError('capture path')
                return (capture / name).read_bytes()

            uniforms = {}
            for r in draw['ranges']:
                if r['stage'] == 0 and r['role'] == 'uniform' and r['file'] and not r['gpu_written']:
                    block = payload('uniform', r['slot'])
                    if len(block) % 4:
                        raise ValueError('uniform alignment')
                    uniforms[r['slot']] = struct.unpack('<' + str(len(block) // 4) + 'f', block)
            count, base = draw['command_i'][:2]
            width = {0: 1, 1: 2, 2: 4}[draw['command_mask']]
            ib = payload('index', draw['command_mask'])
            if count <= 0 or count * width > len(ib):
                raise ValueError('truncated index input')
            ids = sorted(set(i + base for i in struct.unpack_from('<' + str(count) + {1: 'B', 2: 'H', 4: 'I'}[width], ib)))
            if ids[0] < 0:
                raise ValueError('negative vertex index')
            ids = sorted({ids[0], ids[len(ids) // 2], ids[-1]})
            input_streams = {}
            for location in program.inputs:
                a = next(a for a in draw['attributes'] if a['location'] == location)
                s = next(s for s in draw['streams'] if s['slot'] == a['stream'])
                if s['divisor'] or s['stride'] <= 0:
                    raise ValueError('instanced/zero-stride attribute')
                input_streams[location] = a, s, payload('vertex', s['slot'])
            results = []
            for index in ids:
                inputs = {loc: attribute(b, index * s['stride'] + a['offset'], a['format']) for loc, (a, s, b) in input_streams.items()}
                outputs = program.execute(inputs, uniforms)
                def affine(block, offset, p):
                    return tuple(f32(fma(p[2], block[n + 2], fma(p[1], block[n + 1], f32(p[0] * block[n]))) + block[n + 3]) for n in range(offset, offset + 12, 4))
                world = affine(uniforms[1], 0, inputs[0])
                view = affine(uniforms[0], 0, world)
                p = uniforms[0]
                clip = tuple(f32(fma(view[2], p[n + 2], fma(view[1], p[n + 1], f32(view[0] * p[n]))) + p[n + 3]) for n in range(28, 44, 4))
                error = max(abs(a - b) / max(1, abs(a), abs(b)) for a, b in zip(clip, outputs['position']))
                if error > 1e-5:
                    raise ValueError('position dependency mismatch')
                max_error = max(max_error, error)
                results.append({'vertex': index, 'inputs': inputs, 'outputs': outputs})
            accepted.append({'draw': draw['draw'], 'vs': draw['vs'], 'fs': draw['fs'], 'samples': results})
            samples += len(results)
        except (ValueError, KeyError, StopIteration, IndexError, struct.error, OverflowError) as error:
            excluded[str(error)] += 1
    report = {'sampled_draws': accepted, 'accepted_draws': len(accepted), 'sampled_vertices': samples,
              'max_relative_position_error': max_error, 'excluded': dict(excluded), 'accepted_draw_defined_varyings_evaluated': True,
              'varying_semantics_assigned': False, 'gpu_vertex_output_verified': False,
              'material_shading_complete': False, 'gameplay_started': False}
    (capture / 'vertex-inputs.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    report = replay(parser.parse_args().capture.resolve())
    print(json.dumps({k: v for k, v in report.items() if k != 'sampled_draws'}, indent=2))
