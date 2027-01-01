"""Locate candidate AArch64 string references for scene-lifetime investigation.

Read-only analysis of the user's local flat executable. References are leads,
not verified hooks; this tool never patches code or launches gameplay.
"""
import argparse,bisect,json,re,struct
from pathlib import Path
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('image',type=Path);parser.add_argument('function_table',type=Path);parser.add_argument('output',type=Path)
parser.add_argument('--extract-candidates',type=Path,help='Generated function directory; copy only candidate functions beside the private report.')
parser.add_argument('--field-u8',type=lambda text:int(text,0),help='Also locate candidate byte loads/stores at a verified parameter-field offset.')
args=parser.parse_args()
assert args.image.stat().st_size<=512<<20
data=args.image.read_bytes()
functions=sorted({int(value,16) for value in re.findall(r'\{0x([0-9a-fA-F]+), main_',args.function_table.read_text())})
assert functions and functions[-1]<len(data)
names=['mIsViewFrustumCulling','mIsAreaCulling','IsAbleViewFrustumCulling','AabbForViewFrustumCulling','CullingArea','DesignerObjNoCulling','OcclusionCulling','NoCulling']
targets={}
for name in names:
    at=data.find(name.encode()+b'\0')
    if at>=0:targets[at]=name
pages={target&~4095 for target in targets}
instructions=memoryview(data).cast('I');references=[]
for pc in range(0,functions[-1],4):
    word=instructions[pc//4]
    if word&0x9f000000!=0x90000000:continue
    immediate=((word>>29)&3)|(((word>>5)&0x7ffff)<<2)
    if immediate&(1<<20):immediate-=1<<21
    page=(pc&~4095)+(immediate<<12)
    if page not in pages:continue
    register=word&31
    for delta in range(4,49,4):
        next_word=instructions[(pc+delta)//4]
        if next_word&0xff000000==0x91000000 and (next_word>>5)&31==register:
            value=page+((next_word>>10)&4095)*(4096 if next_word&(1<<22) else 1)
            if value in targets:
                function=functions[bisect.bisect_right(functions,pc)-1]
                references.append({'name':targets[value],'string_offset':hex(value),'adrp':hex(pc),'add':hex(pc+delta),'register':register,'candidate_function':'main_'+format(function,'08X'),'function_start':hex(function),'verified_hook':False})
        if next_word&0xfc000000 in (0x14000000,0x94000000):break
fields=[]
if args.field_u8 is not None:
    assert 0<=args.field_u8<4096
    for pc in range(0,functions[-1],4):
        word=instructions[pc//4]
        if word&0xffc00000 not in (0x39400000,0x39000000) or (word>>10)&4095!=args.field_u8 or (word>>5)&31==31:continue
        function=functions[bisect.bisect_right(functions,pc)-1]
        fields.append({'operation':'load' if word&0x400000 else 'store','pc':hex(pc),'base_register':(word>>5)&31,'candidate_function':'main_'+format(function,'08X'),'verified_hook':False})
if args.extract_candidates:
    paths=sorted(args.extract_candidates.glob('code_*.cpp'));starts=[]
    for path in paths:
        with path.open() as f:header=f.read(2048)
        match=re.search(r'void main_([0-9A-Fa-f]+)\(',header);assert match,path
        starts.append(int(match[1],16))
    assert starts==sorted(starts)
    destination=args.output.parent/'culling-candidates';destination.mkdir(exist_ok=True)
    for function in sorted({r['candidate_function'] for r in references+fields}):
        address=int(function[5:],16);path=paths[bisect.bisect_right(starts,address)-1];source=path.read_text();begin=source.index('void '+function+'(');end=source.find('\nvoid ',begin+1)
        body=source[begin:end if end>=0 else len(source)];assert len(body)<2<<20
        (destination/(function+'.cpp.txt')).write_text(body)
report={'image_bytes':len(data),'functions':len(functions),'strings':{name:hex(offset) for offset,name in targets.items()},'candidate_references':references,'field_offset':args.field_u8,'candidate_byte_accesses':fields,'verified_hooks':False,'patches_applied':False,'gameplay_started':False}
args.output.write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
