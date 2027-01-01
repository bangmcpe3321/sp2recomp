"""Trace controlled reflected rays into one real captured material triangle, offline.

Uses constructed reflection origins to test the ray-hit-to-material boundary.
Not an automatic gameplay test or proof of complete scene coverage.
"""
import argparse
import json
import math
import os
from pathlib import Path
import runpy
import struct
import subprocess

root=Path(__file__).resolve().parents[1]
helper=runpy.run_path(str(root/'tools/reflection-vertex-inputs.py'))
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('capture',type=Path)
parser.add_argument('material',type=Path)
parser.add_argument('--quad-footprints',action='store_true')
parser.add_argument('--samples-dir',type=Path,help='Use samples from a particular diagnostic preparation.')
parser.add_argument('--reflection-plane',type=float,help='Controlled planar rays from the captured eye, via this world Y plane.')
args=parser.parse_args()
capture,material=args.capture.resolve(),args.material.resolve()
draw=next(d for d in json.loads((capture/'scene.json').read_text())['draws'] if d['draw']==json.loads((material/'bindings.json').read_text())['draw'])
out=args.samples_dir.resolve() if args.samples_dir else material/('offline-replay-quads' if args.quad_footprints else 'offline-replay')
assert out.parent == material and out.is_dir()
records=json.loads((out/'material.samples.json').read_text())
def payload(role,slot):
    item=next(r for r in draw['ranges'] if r['role']==role and r['stage']==0 and r['slot']==slot)
    assert item['file'] and not item['gpu_written']
    return (capture/item['file']).read_bytes()
attribute=next(a for a in draw['attributes'] if a['location']==0)
stream=next(s for s in draw['streams'] if s['slot']==attribute['stream'])
index=struct.unpack_from('<3'+('H' if draw['command_mask']==1 else 'I'),payload('index',draw['command_mask']))
model=struct.unpack('<64f',(material/'uniform-0-5.bin').read_bytes())
vertices=[]
for i in index:
    vertex=helper['attribute'](payload('vertex',stream['slot']),(i+draw['command_i'][1])*stream['stride']+attribute['offset'],attribute['format'])
    vertices.append(tuple(helper['f32'](helper['fma'](vertex[2],model[n+2],helper['fma'](vertex[1],model[n+1],helper['f32'](vertex[0]*model[n])))+model[n+3]) for n in (0,4,8)))
direction=[.15,1,.1]
norm=math.sqrt(sum(x*x for x in direction))
direction=[x/norm for x in direction]
rays=[]
planar_camera=None
if args.reflection_plane is not None:
    assert math.isfinite(args.reflection_plane)
    uniform=struct.unpack('<584f',(material/'uniform-0-4.bin').read_bytes())
    eye=[uniform[(11+i)*4+3] for i in range(3)]
    mirrored=[eye[0],2*args.reflection_plane-eye[1],eye[2]]
    assert eye[1]>args.reflection_plane, 'diagnostic requires camera above plane'
    preparation=json.loads((out/'preparation.json').read_text())
    assert preparation['planar_camera_diagnostic']['plane_y']==args.reflection_plane
    assert preparation['planar_camera_diagnostic']['reflected_eye']==mirrored
    planar_camera={'plane_y':args.reflection_plane,'eye':eye,'reflected_eye':mirrored}
expected_distances=[]
reflection_law_error=0
for record in records:
    target=[sum(record['barycentric'][i]*vertices[i][c] for i in range(3)) for c in range(3)]
    if planar_camera:
        assert target[1]>args.reflection_plane
        t=(args.reflection_plane-mirrored[1])/(target[1]-mirrored[1])
        assert 0<t<1
        origin=[mirrored[c]+t*(target[c]-mirrored[c]) for c in range(3)]
        to_target=[target[c]-origin[c] for c in range(3)]
        distance=math.sqrt(sum(v*v for v in to_target))
        direction=[v/distance for v in to_target]
        incoming=[origin[c]-eye[c] for c in range(3)]
        length=math.sqrt(sum(v*v for v in incoming))
        incoming=[v/length for v in incoming]
        reflected=[incoming[0],-incoming[1],incoming[2]]
        reflection_law_error=max(reflection_law_error,max(abs(a-b) for a,b in zip(reflected,direction)))
        assert reflection_law_error<1e-10 and abs(origin[1]-args.reflection_plane)<1e-9
    else:
        distance=100
        origin=[target[c]-direction[c]*distance for c in range(3)]
        incoming=[direction[0],-direction[1],direction[2]]
    expected_distances.append(distance)
    # The backend offsets the origin by epsilon along the reflection normal.
    # Compensate here so the controlled ray hits the intended interior point.
    origin[1]-=.05
    rays.append(struct.pack('<12f',*origin,distance+100,0,1,0,0,*incoming,0))
fixture=out/'material-rays.bin'
fixture.write_bytes(b'S2RTSCN1'+struct.pack('<3I',3,3,len(rays))+b''.join(struct.pack('<3f',*v) for v in vertices)+struct.pack('<3I',0,1,2)+b''.join(rays))
env=os.environ.copy()
env['VK_IMPLICIT_LAYER_PATH']=str(root/'build/ray-query/empty-implicit-layers')
env['SP2_RT_CAPTURE_SECONDARY']='1'
for key in ('SP2_RT_COLOR_SHADER','SP2_RT_IMAGE_CAPTURE_OUTPUT','SP2_RT_CAPTURED_COLOR'):
    env.pop(key,None)
run=subprocess.run([str(root/'build/ray-query/ray-query-reflections-test.exe'),str(root/'build/ray-query/ray_query_reflections.comp.spv'),str(out/'material-rays'),str(fixture)],env=env,capture_output=True,text=True,timeout=30)
print(run.stdout,run.stderr)
run.check_returncode()
data=(out/'material-rays.hits.bin').read_bytes()
assert len(data)==len(records)*32
hits=[]
maximum=0
distance_error=0
for n,record in enumerate(records):
    hit,primitive,instance,reserved,distance,u,v,unused=struct.unpack_from('<4I4f',data,n*32)
    assert hit==1 and primitive==instance==reserved==0
    bary=(1-u-v,u,v)
    maximum=max(maximum,max(abs(a-b) for a,b in zip(bary,record['barycentric'])))
    distance_error=max(distance_error,abs(distance-expected_distances[n]))
    hits.append({'pixel':record['pixel'],'barycentric':bary,'distance':distance,'primitive':primitive})
assert maximum<2e-5
assert distance_error<.001
report={'result':'PASS','frame':json.loads((capture/'scene.json').read_text())['frame'],'draw':draw['draw'],'hardware_hits':hits,'hardware_hit_count':len(hits),'maximum_barycentric_error':maximum,
        'world_vertices':vertices,'controlled_origins_not_gameplay_camera':True,'gameplay_started':False,'material_shading_complete':False,
        'quad_footprints':args.quad_footprints,
        'maximum_distance_error':distance_error,'reflection_law_max_error':reflection_law_error,
        'planar_camera':planar_camera,
        'stdout':run.stdout,'stderr':run.stderr}
(out/'material-rays.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps({k:v for k,v in report.items() if k not in ('hardware_hits','stdout','stderr')},indent=2))
