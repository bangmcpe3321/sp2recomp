"""Inspect a private RT capture and extract strictly matched static position draws.

The independent SPIR-V interpreter checks the captured vertex shader against
model/view/projection evaluation. This does not verify GPU input coherence,
material semantics, skinned geometry or complete scene coverage.
"""
from pathlib import Path
import argparse,collections,ctypes,json,math,re,struct

def f32(value):return struct.unpack('<f',struct.pack('<f',value))[0]
try:
    _fma=ctypes.CDLL('ucrtbase').fmaf
    _fma.argtypes=[ctypes.c_float]*3;_fma.restype=ctypes.c_float
    def fma(a,b,c):return float(_fma(a,b,c))
except (OSError,AttributeError):
    def fma(a,b,c):return f32(a*b+c)

class VertexProgram:
    def __init__(self,data):
        words=struct.unpack('<'+str(len(data)//4)+'I',data)
        if words[0]!=0x07230203:raise ValueError('shader magic')
        self.instructions=[];self.names={};self.constants={};self.storage={};self.locations={};self.types={};self.position=None
        at=5
        while at<len(words):
            count,op=words[at]>>16,words[at]&65535
            if not count or at+count>len(words):raise ValueError('instruction bounds')
            a=words[at+1:at+count];at+=count
            if op==5:self.names[a[0]]=struct.pack('<'+str(len(a)-1)+'I',*a[1:]).split(b'\0')[0].decode()
            if op==71 and a[1]==30:self.locations[a[0]]=a[2]
            if op==72 and a[2]==11 and a[3]==0:self.position=(a[0],a[1])
            if op in [21,22,23,28,30,32]:self.types[a[0]]=(op,a[1:])
            if op==43:
                typ=self.types[a[0]];self.constants[a[1]]=struct.unpack('<f',struct.pack('<I',a[2]))[0] if typ[0]==22 else a[2]
            if op==59:self.storage[a[1]]=a[2]
            self.instructions.append((op,a))
        inputs=[i for i in self.storage if self.storage[i]==1]
        if len(inputs)!=1 or self.locations.get(inputs[0])!=0:raise ValueError('not a position-only vertex shader')
        self.input=inputs[0]
        if self.position is None:raise ValueError('no position output')
        output_types=[i for i in self.storage if self.storage[i]==3]
        if len(output_types)!=1:raise ValueError('additional vertex outputs')
        self.output=output_types[0]
        used_banks=set()
        in_function=False
        allowed={54,56,59,61,62,65,129,133,12,248,253}
        for op,a in self.instructions:
            if op==54:in_function=True
            if in_function and op not in allowed:raise ValueError('unsupported vertex operation '+str(op))
            if in_function and op==12 and a[3]!=50:raise ValueError('not an FMA-only transform')
            if in_function and op==65 and a[2] in self.names:
                name=self.names[a[2]];match=re.fullmatch('vp_c([0-9]+)',name)
                if match:used_banks.add(int(match[1]))
        if used_banks!={3,4}:raise ValueError('not the supported two-matrix transform')

    def execute(self,vertex,uniforms):
        values=dict(self.constants);pointers={v:(v,()) for v in self.storage};memory={}
        def load(pointer):
            root,path=pointer
            if root==self.input:
                value=(*vertex,1.0)
                for n in path:value=value[n]
                return value
            if self.storage.get(root)==2:
                name=self.names.get(root,'');match=re.fullmatch('vp_c([0-9]+)',name)
                if not match or len(path)!=3 or path[0]!=0:raise ValueError('unknown uniform access')
                bank=int(match[1])-3;offset=path[1]*4+path[2]
                block=uniforms[bank]
                return block[offset] if offset<len(block) else 0.0
            return memory[(root,path)]
        active=False
        for op,a in self.instructions:
            if op==54:active=True
            if not active:continue
            if op==65:pointers[a[1]]=(pointers[a[2]][0],pointers[a[2]][1]+tuple(int(values[v]) for v in a[3:]))
            elif op==61:values[a[1]]=load(pointers[a[2]])
            elif op==62:memory[pointers[a[0]]]=values[a[1]]
            elif op==129:values[a[1]]=f32(values[a[2]]+values[a[3]])
            elif op==133:values[a[1]]=f32(values[a[2]]*values[a[3]])
            elif op==12:values[a[1]]=fma(values[a[4]],values[a[5]],values[a[6]])
        return tuple(memory[(self.output,(self.position[1],i))] for i in range(4))

def affine(matrix,vertex):
    x,y,z=vertex
    return tuple(f32(fma(z,row[2],fma(y,row[1],f32(x*row[0])))+row[3]) for row in matrix)

def analyze(directory):
    capture=json.loads((directory/'scene.json').read_text());programs={};excluded=collections.Counter();accepted=[]
    vertices=[];triangles=[];camera=None;max_error=0.0;checked=0;primitive_draws=[];seen_triangles=set();duplicates=0
    viewports=collections.Counter(tuple(d['viewport']) for d in capture['draws'] if d.get('depth_test',True))
    viewport=viewports.most_common(1)[0][0]
    for draw in capture['draws']:
        try:
            if tuple(draw['viewport'])!=viewport or not draw.get('depth_test',True):raise ValueError('other_viewport_or_no_depth')
            if draw['vs'] not in programs:
                try:programs[draw['vs']]=VertexProgram((directory/draw['vs_file']).read_bytes())
                except (ValueError,OSError):programs[draw['vs']]=None
            program=programs[draw['vs']]
            if program is None:raise ValueError('unsupported_shader')
            if draw['mode']!=4 or not draw['indexed'] or draw['command_i'][3]!=1:raise ValueError('unsupported_topology_or_instances')
            attrib=next(a for a in draw['attributes'] if a['location']==0)
            stream=next(s for s in draw['streams'] if s['slot']==attrib['stream'])
            if attrib['format']!=0x22 or stream['stride']!=12 or attrib['offset']!=0 or stream['divisor']!=0:raise ValueError('unsupported_vertex_layout')
            def payload(role,stage,slot):
                entry=next(r for r in draw['ranges'] if r['role']==role and r['stage']==stage and r['slot']==slot)
                if not entry['file'] or entry['gpu_written']:raise ValueError('missing_cpu_payload')
                return (directory/entry['file']).read_bytes()
            vb=payload('vertex',0,attrib['stream']);ib=payload('index',0,draw['command_mask'])
            count,base=draw['command_i'][:2];width={0:1,1:2,2:4}.get(draw['command_mask'])
            if not width or count%3 or count*width>len(ib):raise ValueError('truncated_indices')
            index=struct.unpack('<'+str(count)+{1:'B',2:'H',4:'I'}[width],ib[:count*width]);index=[i+base for i in index]
            if not index or min(index)<0 or (max(index)+1)*12>len(vb):raise ValueError('truncated_vertices')
            uniform={slot:struct.unpack('<'+str(len(b)//4)+'f',b) for slot in [0,1] for b in [payload('uniform',0,slot)]}
            model=[uniform[1][i*4:i*4+4] for i in range(3)]
            view=[uniform[0][i*4:i*4+4] for i in range(3)]
            projection=[uniform[0][i*4:i*4+4] for i in range(7,11)]
            if not all(math.isfinite(v) for m in [model,view,projection] for row in m for v in row):raise ValueError('nonfinite_transform')
            for i in sorted(set(index))[:3]:
                vertex=struct.unpack_from('<3f',vb,i*12);expected=program.execute(vertex,uniform)
                world=affine(model,vertex);camera_vertex=affine(view,world);actual=affine(projection,camera_vertex)
                error=max(abs(a-b)/max(1,abs(a),abs(b)) for a,b in zip(actual,expected));max_error=max(max_error,error)
                if error>1e-5:raise ValueError('shader_contract_mismatch')
                checked+=1
            if camera is None:
                orthogonal=max(abs(sum(view[i][k]*view[j][k] for k in range(3))-(i==j)) for i in range(3) for j in range(3))
                if orthogonal>1e-4:raise ValueError('nonrigid_camera')
                eye=[-sum(view[j][i]*view[j][3] for j in range(3)) for i in range(3)]
                camera={'view':view,'projection':projection,'eye':eye,'viewport':draw['viewport'],'rotation_orthogonality_error':orthogonal}
            if max(abs(view[i][j]-camera['view'][i][j]) for i in range(3) for j in range(4))>0.001:raise ValueError('different_view')
            transformed={}
            for i in set(index):
                position=affine(model,struct.unpack_from('<3f',vb,i*12))
                if not all(math.isfinite(v) for v in position):raise ValueError('nonfinite_world_vertex')
                transformed[i]=position
            pending=[]
            for n in range(0,len(index),3):
                source=index[n:n+3];positions=tuple(transformed[i] for i in source)
                key=tuple(sorted(positions))
                if key in seen_triangles:duplicates+=1;continue
                if len(set(positions))<3:continue
                seen_triangles.add(key);pending.append(source)
            remap={}
            for source in pending:
                for i in source:
                    if i not in remap:remap[i]=len(vertices);vertices.append(transformed[i])
                triangles.append(tuple(remap[i] for i in source));primitive_draws.append(draw['draw'])
            accepted.append(draw['draw'])
        except (ValueError,KeyError,StopIteration,IndexError) as e:excluded[str(e)]+=1
    require=bool(vertices and triangles and camera)
    if not require:raise RuntimeError('No supported static geometry could be verified')
    output=directory/'static-scene';output.mkdir(exist_ok=True)
    with (output/'vertices.bin').open('wb') as f:
        for v in vertices:f.write(struct.pack('<3f',*v))
    with (output/'indices.bin').open('wb') as f:
        for t in triangles:f.write(struct.pack('<3I',*t))
    (output/'camera.json').write_text(json.dumps(camera,indent=2)+'\n')
    (output/'primitive-draws.json').write_text(json.dumps(primitive_draws)+'\n')
    summary={'frame':capture['frame'],'captured_draws':len(capture['draws']),'supported_static_draws':len(accepted),'accepted_draws':accepted,
        'vertices':len(vertices),'triangles':len(triangles),'bounds':[[min(v[k] for v in vertices),max(v[k] for v in vertices)] for k in range(3)],
        'vertex_shader_reference_checks':checked,'max_relative_clip_error':max_error,'excluded':dict(excluded),'duplicate_triangles_removed':duplicates,
        'world_coordinates':'model/view/projection contract matches captured SPIR-V on sampled vertices',
        'complete_scene':False,'gpu_input_coherence_verified':False,'material_semantics_verified':False,'gameplay_started':False}
    (output/'analysis.json').write_text(json.dumps(summary,indent=2)+'\n');print(json.dumps(summary,indent=2));return summary

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('capture',type=Path);analyze(parser.parse_args().capture)
