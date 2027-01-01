"""Check retained capture bounds and guarded CPU reads without the game or GPU."""
from pathlib import Path
import json,subprocess,uuid
root=Path(__file__).resolve().parents[3];out=root/'build/ray-query';out.mkdir(parents=True,exist_ok=True)
def posix(p):
    p=p.resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
exe=out/'reflection-scene-capture-test.exe'
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static',
    '-I'+posix(root/'runtime/include'),'-I'+posix(root/'runtime/src'),'-I/home/hexa/vkheaders/include',
    posix(root/'tools/tests/windows/reflection-scene-capture-test.cpp'),posix(root/'runtime/src/nvn/reflection_scene_capture.cpp'),posix(root/'runtime/src/nvn/reflection_image_capture.cpp'),'-o',posix(exe)],check=True)
for mode in ['small','budget']:
    fixture=out/('capture-fixture-'+mode+'-'+uuid.uuid4().hex[:8])
    subprocess.run([str(exe),str(fixture),mode],check=True)
    frames=list(fixture.glob('frame-*'));assert len(frames)==1
    data=json.loads((frames[0]/'scene.json').read_text())
    assert data['version']==1 and not data['world_geometry_verified'] and data['frame']==1
    assert data['captured_bytes']<=16<<20 and 1<=len(data['draws'])<=2048
    assert data['captured_bytes']==sum(p.stat().st_size for p in frames[0].glob('blob-*'))
    assert data['texture_payload_bytes']<=16<<20 and data['texture_payload_bytes']==sum(p.stat().st_size for p in frames[0].glob('texture-*'))
    first=data['draws'][0];assert len(first['streams'])==1
    assert first['target_images'][0]['width']==1280 and first['target_images'][0]['height']==720
    assert (frames[0]/first['vs_constants_file']).read_bytes()==b'\x3c'*16
    ranges=first['ranges'];bad=next(r for r in ranges if r['role']=='uniform' and r['slot']==1)
    written=next(r for r in ranges if r['role']=='uniform' and r['slot']==2)
    assert bad['file']=='' and written['file']=='' and written['gpu_written']
    valid=next(r for r in ranges if r['role']=='uniform' and r['slot']==0)
    assert (frames[0]/valid['file']).read_bytes()==(b'\0'*4+b'\x5a'*28 if mode=='budget' else b'\x5a'*32)
    assert first['vs_file'].endswith('.spv') and first['fs_file'].endswith('.spv')
    if mode=='budget':
        assert len(data['draws'])==2048 and data['captured_bytes']>15<<20
        assert data['texture_payload_bytes']==16<<20
        assert len(list(frames[0].glob('texture-*')))==8
        assert len({r['file'] for r in first['ranges'] if r['role']=='vertex'})==1
    else:
        assert len(data['draws'])==3
        textures=first['textures'];a,b=[t['source'] for t in textures[:2]]
        assert a['file']==b['file'] and (frames[0]/a['file']).read_bytes()==b'\x6b'*128
        assert a['first_observation_only'] and not a['cpu_gpu_coherence_verified']
        assert all(not t['source']['file'] for t in textures[2:])
        assert data['texture_payload_bytes']==128
        assert len({row['ranges'][0]['file'] for row in data['draws']})==1
        assert data['captured_bytes']<70000
for mode in ['native','native-immediate','native-mismatch','native-inconsistent']:
    fixture=out/('capture-fixture-'+mode+'-'+uuid.uuid4().hex[:8])
    subprocess.run([str(exe),str(fixture),mode],check=True)
print('PASS: capture frame/byte limits, JSON/blob consistency, exact CPU bytes, unmapped/GPU-written exclusion, bounded/deduplicated readonly texture snapshots, idempotent save, natural-pass/query native placement, immediate external recording, CB mismatch and inconsistent-query rejection; no gameplay')
