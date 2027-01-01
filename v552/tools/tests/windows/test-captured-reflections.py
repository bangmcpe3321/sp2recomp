"""Trace a private extracted static scene offscreen. No game launches or writes to saves."""
from pathlib import Path
import argparse,json,os,struct,subprocess,sys,time
root=Path(__file__).resolve().parents[3];out=root/'build/ray-query'
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('scene',type=Path)
parser.add_argument('--color',type=Path,help='Private matching PPM image; enables GPU screen-color composite')
args=parser.parse_args();scene=args.scene.resolve()
camera=json.loads((scene/'camera.json').read_text());vertices=(scene/'vertices.bin').read_bytes();indices=(scene/'indices.bin').read_bytes()
assert len(vertices)%12==len(indices)%12==0
rows=camera['view'];projection=camera['projection'];eye=camera['eye']
rays=[]
for y in range(128):
    for x in range(128):
        view=((2*(x+0.5)/128-1)/projection[0][0],(1-2*(y+0.5)/128)/projection[1][1],-1)
        direction=[sum(rows[j][i]*view[j] for j in range(3)) for i in range(3)]
        rays.append(struct.pack('<12f',*eye,40000,0,0,0,0,*direction,0))
packed=scene/'rt-scene.bin'
with packed.open('wb') as f:
    f.write(b'S2RTSCN1'+struct.pack('<3I',len(vertices)//12,len(indices)//4,len(rays)))
    f.write(vertices);f.write(indices)
    for ray in rays:f.write(ray)
env=os.environ.copy();layers=out/'empty-implicit-layers';layers.mkdir(exist_ok=True);env['VK_IMPLICIT_LAYER_PATH']=str(layers)
if args.color:
    from PIL import Image
    image=Image.open(args.color).convert('RGBA');width,height=image.size
    viewport=camera['viewport']
    camera_values=[*eye,40000,*[v for row in rows for v in row],*[v for row in projection for v in row],
                   *viewport,0.35,0.95,0.05,0.1]
    assert len(camera_values)==40
    color_input=scene/'rt-color.bin'
    color_input.write_bytes(b'S2RTCOL1'+struct.pack('<4I',width,height,320,180)+struct.pack('<40f',*camera_values)+image.tobytes())
    env['SP2_RT_CAPTURED_COLOR']=str(color_input)
    env['SP2_RT_COLOR_SHADER']=str(out/'ray_query_reflection_color.comp.spv')
started=time.perf_counter()
p=subprocess.run([str(out/'ray-query-reflections-test.exe'),str(out/'ray_query_reflections.comp.spv'),
    str(scene/'hardware-reflections.ppm'),str(packed)],env=env,capture_output=True,text=True,timeout=60)
print(p.stdout,end='');print(p.stderr,end='',file=sys.stderr)
report={'result':'PASS' if p.returncode==0 else 'FAIL','seconds':round(time.perf_counter()-started,3),
    'stdout':p.stdout,'stderr':p.stderr,'vertices':len(vertices)//12,'triangles':len(indices)//12,
    'camera_rays':len(rays),'gameplay_started':False,'materials_connected':False,'complete_scene':False,
    'screen_color_composite':bool(args.color),'pre_hud_source_verified':False}
(scene/('hardware-color-validation.json' if args.color else 'hardware-validation.json')).write_text(json.dumps(report,indent=2)+'\n')
if p.returncode:raise SystemExit(p.returncode)
