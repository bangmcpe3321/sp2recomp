"""Replay recorded render-graph metadata through the native boundary classifier. No gameplay."""
from pathlib import Path
import argparse,json,struct,subprocess,tempfile

root=Path(__file__).resolve().parents[3]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('captures',type=Path,nargs='+')
parser.add_argument('--shader-cache',type=Path,help='Optional runtime SPIR-V cache for consumer shaders omitted by the capture byte limit.')
args=parser.parse_args()
exe=root/'build/ray-query/reflection-scene-boundary-test.exe'
def posix(path):
    path=path.resolve();return '/mnt/'+path.drive[0].lower()+'/'+path.as_posix()[3:]
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-I'+posix(root/'runtime/src'),posix(root/'tools/tests/windows/reflection-scene-boundary-test.cpp'),'-o',posix(exe)],check=True)
subprocess.run([str(exe)],check=True)
results=[]
for capture_arg in args.captures:
    capture=capture_arg.resolve();draws=json.loads((capture/'scene.json').read_text())['draws']
    if not (capture/'shader-contract-validation.json').exists():
        subprocess.run(['python',str(root/'tools/tests/windows/test-reflection-contract.py'),str(capture)],check=True)
    proof=json.loads((capture/'shader-contract-validation.json').read_text())
    vertex=set(proof['matched_programs']);fragment=set(proof['full_coverage_fragment_candidates'])
    events=bytearray(struct.pack('<I',len(draws)))
    targets={};sampled={};cache_proofs={}
    for draw in draws:
        images=draw.get('target_images',[]);target=images[0] if images else {}
        target_id=int(target.get('image_key','0'),16)
        # Prior captures omitted the native depth identity. Guest depth handles
        # alias across passes and cannot be compared for native image equality.
        depth=int(draw.get('depth_image',{}).get('image_key','0'),16)
        if not depth and int(draw.get('depth','0'),16):depth=target_id
        sampled_ids=[int(t.get('image',{}).get('image_key','0'),16) for t in draw.get('textures',[])]
        viewport=draw['viewport'];width=target.get('width',0);height=target.get('height',0)
        coverage=draw['fs'] in fragment
        if not coverage and not draw.get('fs_file') and args.shader_cache and target.get('format') in (37,43,64) and viewport==[0,0,width,height]:
            program=draw['fs']
            if program not in cache_proofs:
                path=args.shader_cache.resolve()/program/(program+'.spv')
                accepted=False
                if path.is_file():
                    check=subprocess.run([str(root/'build/ray-query/reflection-contract-test.exe'),str(path)],capture_output=True,text=True,check=True)
                    accepted=check.stdout.startswith('OPAQUE-CANDIDATE ')
                cache_proofs[program]={'source':str(path),'full_fragment_coverage':accepted}
            coverage=cache_proofs[program]['full_fragment_coverage']
        complete=viewport==[0,0,width,height] and coverage
        # Old captures did not record blend/stencil/scissor. This validates graph
        # topology only; the live classifier separately checks all those states.
        admitted=draw['depth_test'] and draw['depth_write'] and draw['vs'] in vertex and draw['fs'] in fragment and complete
        fields=[draw['draw'],target.get('format',0),width,height,target.get('layers',1),target.get('levels',1),target.get('depth',1),target.get('samples',1),draw['depth_test'] or draw['depth_write'] or draw.get('stencil_test',False),draw.get('blending',False),complete,admitted,0,len(sampled_ids)]
        events+=struct.pack('<14I3Q',*fields,target_id,depth,0)+struct.pack('<'+'Q'*len(sampled_ids),*sampled_ids)
        targets[draw['draw']]=target_id;sampled[draw['draw']]=sampled_ids
    with tempfile.TemporaryDirectory(prefix='sp2-boundary-') as temp:
        data=Path(temp)/'events.bin';data.write_bytes(events)
        run=subprocess.run([str(exe),str(data)],capture_output=True,text=True,check=True)
    boundaries=[]
    for line in run.stdout.splitlines():
        if not line.startswith('BOUNDARY '):continue
        _,draw_id,source=line.split();draw_id=int(draw_id);source=int(source)
        last_depth=max(d['draw'] for d in draws if targets[d['draw']]==source and d['depth_test'])
        assert draw_id>last_depth,('early boundary',capture.name,draw_id,last_depth)
        early_reads=[d['draw'] for d in draws if source in sampled[d['draw']] and d['draw']<=last_depth]
        boundaries.append({'draw':draw_id,'source_image_key':hex(source),'last_depth_draw':last_depth,'early_reads_excluded':early_reads})
    assert boundaries,('no eligible boundary',capture)
    report={'result':'PASS','capture':str(capture),'draws':len(draws),'boundaries':boundaries,'shader_hashes_used_for_boundary':False,'consumer_coverage_proved_semantically':True,'supplemental_runtime_cache_proofs':cache_proofs,'topology_only':True,'old_capture_missing_states':['blend','stencil','scissor','alpha_test','color_mask','native_depth_identity'],'depth_alias_consistency_not_verified':True,'gameplay_started':False,'all_stages_verified':False}
    (capture/'scene-boundary-validation.json').write_text(json.dumps(report,indent=2)+'\n')
    results.append(report)
print(json.dumps(results,indent=2))
