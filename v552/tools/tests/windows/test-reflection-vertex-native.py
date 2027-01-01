"""Audit native vertex-to-compute conversion without starting gameplay."""
import argparse
import collections
import json
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

root=Path(__file__).resolve().parents[3]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('capture',type=Path)
args=parser.parse_args();capture=args.capture.resolve()
helper=runpy.run_path(str(root/'tools/reflection-vertex-inputs.py'))
exe=root/'build/ray-query/reflection-vertex-convert.exe'
def posix(path):
    p=path.resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-I'+posix(root/'runtime/src'),posix(root/'tools/tests/windows/reflection-vertex-convert.cpp'),'-o',posix(exe)],check=True)

def convert(data,requested=None,feedback=False):
    with tempfile.TemporaryDirectory(prefix='sp2-vertex-convert-') as temp:
        path=Path(temp);(path/'input.spv').write_bytes(data)
        command=[str(exe),'input.spv','output.spv']
        if requested is not None:command.append(','.join(map(str,requested)))
        if feedback:command.append('--feedback')
        run=subprocess.run(command,cwd=path,capture_output=True,text=True)
        if run.returncode==3:
            assert not (path/'output.spv').exists();return run.stderr.strip(),None,None
        assert run.returncode==0,(run.returncode,run.stderr)
        subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/spirv-val.exe','--target-env','vulkan1.2',str(path/'output.spv')],check=True)
        return None,json.loads(run.stdout),(path/'output.spv').read_bytes()

owned=0
with tempfile.TemporaryDirectory(prefix='sp2-vertex-owned-') as temp:
    path=Path(temp)
    for target in ('vulkan1.0','vulkan1.2'):
        source=path/'owned.vert';source.write_text('#version 450\nlayout(location=0) in vec4 position;layout(location=1) in vec4 normal;layout(location=0) out vec4 value;void main(){gl_Position=position;value=normal*2.;}\n')
        output=path/'owned.spv';subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/glslangValidator.exe','-V','--target-env',target,str(source),'-o',str(output)],check=True,capture_output=True)
        reason,metadata,data=convert(output.read_bytes());assert reason is None,reason
        assert [i['location'] for i in metadata['inputs']]==[0,1] and [o['location'] for o in metadata['outputs']]==[0,0xffffffff]
        owned+=1
    reason,metadata,data=convert(output.read_bytes(),[0xffffffff,0]);assert reason is None and [o['location'] for o in metadata['outputs']]==[0xffffffff,0];owned+=1
    for requested in ([31],[0,0]):
        assert convert(output.read_bytes(),requested)[0] is not None;owned+=1
    for body in ('gl_Position=position+vec4(gl_VertexIndex);','if(position.x>0)gl_Position=position;else gl_Position=-position;'):
        source.write_text('#version 450\nlayout(location=0) in vec4 position;void main(){'+body+'}\n');subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/glslangValidator.exe','-V',str(source),'-o',str(output)],check=True,capture_output=True)
        assert convert(output.read_bytes())[0] is not None;owned+=1

programs={d['vs']:d['vs_file'] for d in json.loads((capture/'scene.json').read_text())['draws'] if d['vs_file']}
out=capture/'native-vertex-contracts';out.mkdir(exist_ok=True)
accepted=[];refused=collections.Counter();mutations=0
for key,name in programs.items():
    original=(capture/name).read_bytes();reason,meta,data=convert(original)
    if reason:
        refused[reason]+=1;continue
    (out/(key+'.spv')).write_bytes(data)
    feedback_reason,feedback_meta,feedback_code=convert(original,[o['location'] for o in meta['outputs']],True)
    assert feedback_reason is None,feedback_reason
    assert feedback_meta==meta
    (out/(key+'-feedback.spv')).write_bytes(feedback_code)
    try:
        program=helper['Program'](original)
    except ValueError:
        program=None
    if program:
        assert [i['location'] for i in meta['inputs']]==sorted(program.inputs)
        assert [o['location'] for o in meta['outputs']]==sorted(program.outputs)+[0xffffffff]
    accepted.append({'vs':key,'bytes':len(data),'inputs':meta['inputs'],'outputs':meta['outputs'],'scalar_reference_admitted':program is not None})
    if key=='d1fa871e72b4c464':
        words=list(struct.unpack('<'+str(len(original)//4)+'I',original));cases=[]
        for position in (0,3,4):
            bad=words.copy();bad[position]=0xffffffff;cases.append(bad)
        for op in (57,99,224,249,333,62):cases.append(words+[1<<16|op])
        cases.append(words+[0])
        for bad in cases:
            assert convert(struct.pack('<'+str(len(bad))+'I',*bad))[0] is not None;mutations+=1
assert any(row['vs']=='d1fa871e72b4c464' for row in accepted) and mutations==10
report={'result':'PASS','captured_programs':len(programs),'accepted_programs':len(accepted),'accepted':accepted,'refused':dict(refused),
        'owned_cases':owned,'malformed_side_effect_mutations_rejected':mutations,'all_emitted_modules_pass_spirv_val':True,
        'native_feedback_modules_validated':len(accepted),
        'gameplay_started':False,'gpu_vertex_evaluation_verified':False,'gamewide_complete':False}
(capture/'native-vertex-contracts.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps({k:v for k,v in report.items() if k!='accepted'},indent=2))
