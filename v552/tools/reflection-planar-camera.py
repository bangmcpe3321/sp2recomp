"""Verified planar-camera inputs for the offline material diagnostic.

This checks one documented camera ABI and refuses unknown accessed rows. It is
not a universal camera recognizer or a live reflection implementation.
"""
import math
import runpy
import struct
import subprocess
import tempfile
from pathlib import Path

helper = runpy.run_path(str(Path(__file__).with_name('reflection-vertex-inputs.py')))


def camera_accesses(data, stage):
    ops = list(helper['instructions'](data))
    if stage not in ('vs', 'fs') or [a[0] for op, a in ops if op == 15] != [0 if stage == 'vs' else 4]:
        raise ValueError('camera shader stage')
    names = {a[0]: helper['string'](a[1:]) for op, a in ops if op == 5}
    bindings = {a[0]: a[2] for op, a in ops if op == 71 and a[1] == 33}
    sets = {a[0]: a[2] for op, a in ops if op == 71 and a[1] == 34}
    types = {a[0]: (op, a[1:]) for op, a in ops if 19 <= op <= 33}
    constants = {a[1]: a[2] for op, a in ops if op == 43 and types[a[0]][0] == 21}
    name, binding = ('vp_c3', 4) if stage == 'vs' else ('fp_c3', 22)
    candidates = [a[1] for op, a in ops if op == 59 and a[2] == 2 and names.get(a[1]) == name]
    if len(candidates) != 1 or bindings.get(candidates[0]) != binding or sets.get(candidates[0]) != 0:
        raise ValueError('unrecognized camera uniform binding')
    camera = candidates[0]
    paths, accesses = {camera: ()}, []
    for op, a in ops:
        if op == 65 and a[2] in paths:
            path = paths[a[2]] + tuple(constants.get(index) for index in a[3:])
            if any(index is None for index in path):
                raise ValueError('dynamic camera access')
            paths[a[1]] = path
        elif op == 61 and a[2] in paths:
            path = paths[a[2]]
            if len(path) != 3 or path[0] != 0 or path[2] not in range(4):
                raise ValueError('unsupported camera load')
            accesses.append(path)
    rows = sorted({path[1] for path in accesses})
    # Rows 35..37 are retained world-lighting coordinates in this documented
    # diagnostic ABI. Projection 7..10, far parameters 15 and row 41 remain
    # unchanged. This admission alone does not prove arbitrary shader semantics.
    allowed = {0, 1, 2, 7, 8, 9, 10, 11, 12, 13, 35, 36, 37} if stage == 'vs' else {11, 12, 13, 15, 41}
    if not accesses or not set(rows) <= allowed:
        raise ValueError('unknown camera row contract: ' + str(rows))
    return {'binding': binding, 'rows': rows, 'scalar_loads': len(accesses)}


def reflected_camera(data, height, executable):
    if len(data) != 584*4 or not math.isfinite(height):
        raise ValueError('camera byte/plane bounds')
    values = struct.unpack('<' + str(len(data)//4) + 'f', data)
    with tempfile.TemporaryDirectory(prefix='sp2-planar-camera-') as temp:
        source, destination = Path(temp)/'source.bin', Path(temp)/'reflected.bin'
        source.write_bytes(data)
        subprocess.run([str(executable), str(source), str(destination), str(height)], check=True, capture_output=True, timeout=30)
        result = destination.read_bytes()
    out = struct.unpack('<' + str(len(values)) + 'f', result)
    eye = [values[(11+i)*4+3] for i in range(3)]
    mirror = [eye[0], 2*height-eye[1], eye[2]]
    expected = list(values)
    for i in range(3):
        for j in range(3):
            expected[i*4+j] = values[i*4+j] * (-1 if j == 1 else 1)
        expected[i*4+3] = -sum(expected[i*4+j]*mirror[j] for j in range(3))
    for i in range(3):
        for j in range(3):
            expected[(11+i)*4+j] = expected[j*4+i]
        expected[(11+i)*4+3] = mirror[i]
    changed = set(range(12)) | set(range(44, 56))
    assert len(result) == len(data) and all(math.isfinite(out[i]) for i in changed)
    assert all(out[i] == values[i] for i in range(len(values)) if i not in changed)
    error = max(abs(out[i]-expected[i]) for i in changed)
    assert error < .002
    return result, {'plane_y': height, 'eye': eye, 'reflected_eye': mirror,
                    'independent_double_reference_max_error': error,
                    'changed_rows_only': [0, 1, 2, 11, 12, 13],
                    'world_lighting_projection_retained': True,
                    'gamewide_camera_abi_verified': False}
