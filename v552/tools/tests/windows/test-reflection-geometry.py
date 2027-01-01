"""Validate the live static adapter against separately reconstructed private scene geometry."""
from pathlib import Path
import argparse,json,struct,subprocess
root=Path(__file__).resolve().parents[3];out=root/'build/ray-query';out.mkdir(parents=True,exist_ok=True)
parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('capture',type=Path,nargs='?');args=parser.parse_args()
def posix(p):
    p=p.resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
if subprocess.check_output(['powershell','-NoProfile','-Command',"@(Get-Process -Name 'sp2-v552*' -ErrorAction SilentlyContinue).Count"],text=True).strip()!='0':raise SystemExit('Close the game before compiling.')
exe=out/'reflection-geometry-test.exe'
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-I'+posix(root/'runtime/src'),'-I/home/hexa/vkheaders/include',posix(root/'tools/tests/windows/reflection-geometry-test.cpp'),'-o',posix(exe)],check=True)
if not args.capture:subprocess.run([str(exe)],check=True);raise SystemExit()
capture=args.capture.resolve();scene=capture/'static-scene';analysis=json.loads((scene/'analysis.json').read_text());draws=json.loads((capture/'scene.json').read_text())['draws']
fixture=scene/'live-adapter-input.bin';result=scene/'live-adapter-output.bin'
with fixture.open('wb') as f:
    f.write(b'S2RTGEO1'+struct.pack('<I',len(analysis['accepted_draws'])))
    for number in analysis['accepted_draws']:
        d=draws[number];a=next(a for a in d['attributes'] if a['location']==0)
        def payload(role,slot):return (capture/next(r['file'] for r in d['ranges'] if r['role']==role and r['stage']==0 and r['slot']==slot)).read_bytes()
        vertex=payload('vertex',a['stream']);vertex=vertex[:len(vertex)//12*12];count,base=d['command_i'][:2];width={0:1,1:2,2:4}[d['command_mask']]
        index=struct.unpack('<'+str(count)+{1:'B',2:'H',4:'I'}[width],payload('index',d['command_mask'])[:count*width]);index=[i+base for i in index]
        f.write(struct.pack('<4I',len(vertex)//12,count,*d['viewport'][2:]));f.write(payload('uniform',1)[:48]);f.write(payload('uniform',0)[:176]);f.write(vertex);f.write(struct.pack('<'+str(count)+'I',*index))
subprocess.run([str(exe),str(fixture),str(result)],check=True)
data=result.read_bytes();nv,ni=struct.unpack_from('<2I',data);offset=8;vertices=data[offset:offset+nv*12];offset+=nv*12;indices=data[offset:offset+ni*4];offset+=ni*4
assert len(data)==offset+160
def triangle_set(v,i):
    points=[v[n:n+12] for n in range(0,len(v),12)];index=struct.unpack('<'+str(len(i)//4)+'I',i)
    return {tuple(sorted(points[j] for j in index[n:n+3])) for n in range(0,len(index),3) if len(set(points[j] for j in index[n:n+3]))==3}
actual=triangle_set(vertices,indices);expected=triangle_set((scene/'vertices.bin').read_bytes(),(scene/'indices.bin').read_bytes())
assert actual==expected,(len(actual),len(expected),len(actual-expected),len(expected-actual))
report={'result':'PASS','captured_draws':len(analysis['accepted_draws']),'distinct_triangles':len(actual),'exact_float_coordinate_match':True,'gameplay_started':False,'gpu_upload_coherence_tested':False}
(scene/'live-adapter-validation.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
