"""Check native runtime material conversion against independent Python conversion."""
from pathlib import Path
import argparse
import collections
import json
import runpy
import struct
import subprocess
import tempfile
root=Path(__file__).resolve().parents[3]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('capture',type=Path)
args=parser.parse_args()
capture=args.capture.resolve()
out=root/'build/ray-query'
out.mkdir(exist_ok=True,parents=True)
exe=out/'reflection-material-convert.exe'
def posix(p):
    p=p.resolve()
    return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-I'+posix(root/'runtime/src'),posix(root/'tools/tests/windows/reflection-material-convert.cpp'),'-o',posix(exe)],check=True)
adapter=runpy.run_path(str(root/'tools/reflection-material-compute.py'))
files={d['fs']:d['fs_file'] for d in json.loads((capture/'scene.json').read_text())['draws'] if d['fs_file']}
output=capture/'native-material-contracts'
output.mkdir(exist_ok=True)
accepted=[]
refused=collections.Counter()
mutations=0

def convert(data,destination,mode):
    with tempfile.TemporaryDirectory(prefix='sp2-native-material-') as temp:
        temporary=Path(temp)
        (temporary/'input.spv').write_bytes(data)
        result=subprocess.run([str(exe),'input.spv','output.spv',mode],cwd=temporary,capture_output=True,text=True)
        if result.returncode==0:
            destination.write_bytes((temporary/'output.spv').read_bytes())
        else:
            assert not (temporary/'output.spv').exists()
        return result

def validate(data):
    with tempfile.TemporaryDirectory(prefix='sp2-native-val-') as temp:
        path=Path(temp)/'shader.spv';path.write_bytes(data)
        subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/spirv-val.exe','--target-env','vulkan1.2',str(path)],check=True)

with tempfile.TemporaryDirectory(prefix='sp2-native-owned-') as temp:
    source=Path(temp)/'fixture.frag';source.write_text('#version 450\nlayout(location=0) in vec4 value;layout(location=0) out vec4 color;layout(set=2,binding=128) uniform sampler2D image;void main(){color=texture(image,value.xy);}\n')
    code=source.with_suffix('.spv');subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/glslangValidator.exe','-V','--target-env','vulkan1.2',str(source),'-o',str(code)],check=True,capture_output=True)
    assert struct.unpack_from('<I',code.read_bytes(),4)[0]>=0x00010400
    for mode in ('lod0','quads','lod0-masked','quads-masked'):
        result=convert(code.read_bytes(),Path(temp)/'converted.spv',mode);assert result.returncode==0,result.stderr;validate((Path(temp)/'converted.spv').read_bytes())
for key,name in files.items():
    data=(capture/name).read_bytes()
    for mode in ('lod0','quads','lod0-masked','quads-masked'):
        quads=mode.startswith('quads')
        path=output/(key+'-'+mode+'.spv')
        run=convert(data,path,mode)
        if run.returncode==3:
            refused[run.stderr.strip()]+=1
            continue
        if run.returncode:
            raise RuntimeError(run.stderr)
        meta=json.loads(run.stdout)
        python,info=adapter['compute'](data,quads)
        assert [(i['location'],i['variable'],i['fragcoord']) for i in meta['inputs']]==[(i['location'],i['variable'],i['kind']=='fragcoord') for i in info['inputs']]
        assert meta['requires_derivative_quads']==quads
        assert meta['input_validity_mask']==mode.endswith('-masked')
        assert meta['abi_version']==(2 if mode.endswith('-masked') else 1)
        assert meta['lod_zero_replacements']==info['implicit_samples_forced_to_lod_zero']
        validate(path.read_bytes())
        accepted.append({'fs':key,'mode':mode,'bytes':path.stat().st_size})
        if key=='9fd52ea5b73a5bcd':
            words=list(struct.unpack('<'+str(len(data)//4)+'I',data))
            cases=[]
            for position in (0,3,4):
                bad=words.copy();bad[position]=0xffffffff;cases.append(bad)
            for op in (57,99,252,5380,224,333):
                cases.append(words+[1<<16|op])
            cases.append(words+[0])
            for n,bad in enumerate(cases):
                corrupt=output/('mutation-'+mode+'-'+str(n)+'.spv')
                corrupt.write_bytes(struct.pack('<'+str(len(bad))+'I',*bad))
                r=convert(corrupt.read_bytes(),corrupt.with_suffix('.out'),mode)
                assert r.returncode==3,(mode,n,r.stdout,r.stderr)
                assert not corrupt.with_suffix('.out').exists()
                mutations+=1
report={'result':'PASS','captured_programs':len(files),'accepted_modes':len(accepted),'accepted':accepted,
        'refused':dict(refused),'malformed_side_effect_mutations_rejected':mutations,'metadata_matches_independent_python':True,
        'all_emitted_modules_pass_spirv_val':True,'gameplay_started':False,'gamewide_complete':False}
report['project_owned_spirv14_plus_modes_validated']=4
(capture/'native-material-contracts.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps({k:v for k,v in report.items() if k!='accepted'},indent=2))
