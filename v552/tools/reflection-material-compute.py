"""Diagnostic SPIR-V fragment-to-compute adaptation for explicit material samples.

Uses fixed LOD zero for implicit texture samples. Rejects derivatives, discard,
subgroups and other fragment-only behavior. Not a production filtering policy.
"""
from pathlib import Path
import runpy
import struct

helper = runpy.run_path(str(Path(__file__).with_name('reflection-vertex-inputs.py')))


def explicit_lod_zero(data):
    ops = list(helper['instructions'](data))
    types = {a[0]: (op, a[1:]) for op, a in ops if op in (22, 23)}
    scalar = next(i for i, value in types.items() if value == (22, (32,)))
    zero = next((a[1] for op, a in ops if op == 43 and a[0] == scalar and a[2] == 0), None)
    bound = struct.unpack_from('<I', data, 12)[0]
    declaration = []
    if zero is None:
        zero, bound = bound, bound + 1
        declaration = [(43, (scalar, zero, 0))]
    result, inserted, count = [], False, 0
    for op, a in ops:
        if op == 54 and not inserted:
            result.extend(declaration)
            inserted = True
        if op in (87, 89):
            fixed = 4 if op == 87 else 5
            if len(a) not in (fixed, fixed + 1) or (len(a) == fixed + 1 and a[-1] != 0):
                raise ValueError('implicit sample has nonempty image operands')
            result.append((88 if op == 87 else 90, (*a[:fixed], 2, zero)))
            count += 1
        else:
            result.append((op, a))
    return encode(data, result, bound), count


def encode(data, ops, bound):
    words = list(struct.unpack('<5I', data[:20]))
    words[3] = bound
    for op, a in ops:
        words += [((len(a)+1)<<16)|op, *a]
    return struct.pack('<'+str(len(words))+'I', *words)


def compute(data,derivative_quads=False):
    fixed,sample_count=(data,0) if derivative_quads else explicit_lod_zero(data)
    ops = list(helper['instructions'](fixed))
    forbidden = {57, 252, 4416, 5380, 218, 219, 220, 221}
    if any(op in forbidden or (not derivative_quads and 207 <= op <= 215) or 333 <= op <= 366 for op, _ in ops):
        raise ValueError('fragment behavior requires a separate evaluator')
    types, decorations, variables = {}, {}, {}
    entry = None
    for op, a in ops:
        if 19 <= op <= 33:
            types[a[0]] = op, a[1:]
        elif op == 71:
            decorations.setdefault(a[0], {})[a[1]] = a[2:]
        elif op == 59:
            variables[a[1]] = a[0], a[2]
        elif op == 15:
            if entry is not None or a[0] != 4:
                raise ValueError('not one fragment entry')
            entry = a[1]
        elif op == 16 and a[1] != 7:
            raise ValueError('unsupported fragment execution mode')
    if entry is None:
        raise ValueError('missing fragment entry')
    # No set 3 conflict with the sample buffers we add.
    if any(d.get(34) == (3,) for d in decorations.values()):
        raise ValueError('sample-buffer descriptor conflict')
    private = {var for var, (_, storage) in variables.items() if storage in (1, 3)}
    inputs, outputs = [], []
    for var in private:
        typ, storage = variables[var]
        pointee = types[typ][1][1]
        if types[pointee] != (23, (next(i for i, t in types.items() if t == (22, (32,))), 4)):
            raise ValueError('only vec4 fragment IO supported')
        d = decorations.get(var, {})
        if storage == 1:
            if 30 in d:
                inputs.append((d[30][0], var, 'location'))
            elif d.get(11) == (15,):
                inputs.append((0xffffffff, var, 'fragcoord'))
            else:
                raise ValueError('unsupported fragment builtin')
        elif d.get(30) != (0,):
            raise ValueError('only one color output supported')
        else:
            outputs.append(var)
    if len(outputs) != 1 or not inputs:
        raise ValueError('material IO shape')
    inputs.sort()
    bound = struct.unpack_from('<I', fixed, 12)[0]
    decl, annotation, wrapper = [], [], []
    def new():
        nonlocal bound
        value, bound = bound, bound + 1
        return value
    def emit(target, op, *a):
        target.append((op, a))
    def typ(op, *a):
        for result, value in types.items():
            if value == (op, a):
                return result
        result = new()
        types[result] = op, a
        emit(decl, op, result, *a)
        return result
    scalar, uint, void = typ(22, 32), typ(21, 32, 0), typ(19)
    vec4, vec3 = typ(23, scalar, 4), typ(23, uint, 3)
    function = typ(33, void)
    array = typ(29, vec4)
    block = typ(30, array)
    bufptr, vecptr = typ(32, 12, block), typ(32, 12, vec4)
    gidptr, intptr = typ(32, 1, vec3), typ(32, 1, uint)
    emit(annotation, 71, array, 6, 16)
    emit(annotation, 71, block, 2)
    emit(annotation, 72, block, 0, 35, 0)
    gid, incoming, outgoing, main = (new() for _ in range(4))
    emit(decl, 59, gidptr, gid, 1)
    emit(annotation, 71, gid, 11, 26 if derivative_quads else 28)
    local_index=None
    if derivative_quads:
        local_index=new()
        emit(decl,59,intptr,local_index,1)
        emit(annotation,71,local_index,11,29)
    for var, binding in ((incoming, 0), (outgoing, 1)):
        emit(decl, 59, bufptr, var, 12)
        emit(annotation, 71, var, 34, 3)
        emit(annotation, 71, var, 33, binding)
    constants = {}
    def constant(value):
        if value not in constants:
            constants[value] = new()
            emit(decl, 43, uint, constants[value], value)
        return constants[value]
    emit(wrapper, 54, void, main, 0, function)
    emit(wrapper, 248, new())
    ip, index, base = (new() for _ in range(3))
    emit(wrapper, 65, intptr, ip, gid, constant(0))
    if derivative_quads:
        group,local,group_base=new(),new(),new()
        emit(wrapper,61,uint,group,ip)
        emit(wrapper,61,uint,local,local_index)
        emit(wrapper,132,uint,group_base,group,constant(4))
        emit(wrapper,128,uint,index,group_base,local)
    else:
        emit(wrapper, 61, uint, index, ip)
    emit(wrapper, 132, uint, base, index, constant(len(inputs)))
    for slot, (_, variable, _) in enumerate(inputs):
        at, pointer, value = (new() for _ in range(3))
        emit(wrapper, 128, uint, at, base, constant(slot))
        emit(wrapper, 65, vecptr, pointer, incoming, constant(0), at)
        emit(wrapper, 61, vec4, value, pointer)
        emit(wrapper, 62, variable, value)
    emit(wrapper, 57, void, new(), entry)
    value, pointer = new(), new()
    emit(wrapper, 61, vec4, value, outputs[0])
    emit(wrapper, 65, vecptr, pointer, outgoing, constant(0), index)
    emit(wrapper, 62, pointer, value)
    emit(wrapper, 253)
    emit(wrapper, 56)
    result, annotated, declared,extension_added = [], False, False,False
    for op, a in ops:
        if derivative_quads and not extension_added and op!=17:
            emit(result,17,5288)
            name=b'SPV_NV_compute_shader_derivatives\0'
            name+=b'\0'*(-len(name)%4)
            emit(result,10,*struct.unpack('<'+str(len(name)//4)+'I',name))
            extension_added=True
        if not annotated and 19 <= op <= 39:
            result.extend(annotation)
            annotated = True
        if not declared and op == 54:
            result.extend(decl)
            declared = True
        if op == 15:
            name = b'reflection_material_samples\0'
            name += b'\0'*(-len(name)%4)
            version=struct.unpack_from('<I',fixed,4)[0]
            interface=[gid] if version<0x00010400 else [*[v for v,(_,storage) in variables.items() if storage!=7],gid,incoming,outgoing]
            if local_index is not None:
                interface.append(local_index)
            emit(result, 15, 5, main, *struct.unpack('<'+str(len(name)//4)+'I', name), *interface)
            emit(result, 16, main, 17, 2 if derivative_quads else 1,2 if derivative_quads else 1, 1)
            if derivative_quads:
                emit(result,16,main,5289)
            continue
        if op == 16:
            continue
        if op == 71 and a[0] in private and a[1] in (11, 13, 14, 15, 16, 17, 18, 30, 31, 32):
            continue
        if op == 32 and a[1] in (1, 3):
            a = (a[0], 6, a[2])
        if op == 59 and a[1] in private:
            a = (*a[:2], 6, *a[3:])
        emit(result, op, *a)
    result.extend(wrapper)
    return encode(fixed, result, bound), {'inputs': [{'location': loc, 'variable': var, 'kind': kind} for loc, var, kind in inputs],
                                         'implicit_samples_forced_to_lod_zero': sample_count,
                                         'derivatives_supported': derivative_quads,'quad_footprints_required':derivative_quads, 'material_complete': False}
