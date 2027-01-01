"""Decode private captured texture candidates; no gameplay, shaders or saved-game changes."""
from pathlib import Path
import argparse,json,subprocess,struct,hashlib
from PIL import Image,ImageDraw
root=Path(__file__).resolve().parents[1];out=root/'build/ray-query';out.mkdir(parents=True,exist_ok=True)
parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('capture',type=Path);args=parser.parse_args();capture=args.capture.resolve()
if subprocess.check_output(['powershell','-NoProfile','-Command',"@(Get-Process -Name 'sp2-v552*' -ErrorAction SilentlyContinue).Count"],text=True).strip()!='0':raise SystemExit('Close gameplay before compiling this analysis tool.')
def posix(p):
    p=p.resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
exe=out/'reflection-texture-decode.exe'
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-DVK_USE_PLATFORM_WIN32_KHR',
    '-I'+posix(root/'runtime/src'),'-I'+posix(root/'runtime/include'),'-I/home/hexa/vkheaders/include',posix(root/'tools/tests/windows/reflection-texture-decode.cpp'),
    posix(root/'runtime/src/nvn/nvn_tiling.cpp'),posix(root/'runtime/src/nvn/nvn_bc.cpp'),'-o',posix(exe)],check=True)
scene=json.loads((capture/'scene.json').read_text());textures={}
for draw in scene['draws']:
    for texture in draw['textures']:
        source=texture.get('source',{})
        if source.get('file'):textures.setdefault(source['file'],source)
decoded=capture/'decoded-textures';decoded.mkdir(exist_ok=True);results=[];thumbnails=[]
for name,source in textures.items():
    path=capture/name
    if Path(name).name!=name or not name.startswith('texture-'):raise ValueError('texture path outside private capture')
    output=decoded/(path.stem+'.tex');fields=[source[k] for k in ('format','width','height','depth','levels','flags','stride','block_height_gobs','target')]
    p=subprocess.run([str(exe),str(path),str(output),*map(str,fields)],capture_output=True,text=True)
    item={'source':name,'metadata':source,'result':'PASS' if not p.returncode else 'UNSUPPORTED','message':p.stdout.strip() or p.stderr.strip()}
    if p.returncode:results.append(item);continue
    data=output.read_bytes();assert data[:8]==b'S2TEX001';w,h,channels,fmt=struct.unpack_from('<4I',data,8);pixels=data[24:]
    assert len(pixels)==w*h*channels
    item.update(decoded_bytes=len(pixels),decoded_sha256=hashlib.sha256(pixels).hexdigest(),signed=fmt in (0x4a,0x4c),srgb=fmt in (0x37,0x38,0x45,0x46,0x47,0x48,0x4e))
    # Preview only. Preserve native signed/linear channel bytes in the .tex file.
    preview=pixels
    if item['signed']:preview=bytes(round(((x if x<128 else x-256)/127+1)*127.5) if x!=128 else 0 for x in pixels)
    mode={1:'L',2:'LA',4:'RGBA'}[channels];image=Image.frombytes(mode,(w,h),preview)
    if channels==2:
        r,g=image.split();image=Image.merge('RGB',(r,g,Image.new('L',(w,h),128)))
    elif channels==4:
        bg=Image.new('RGBA',(w,h),(60,60,60,255));bg.alpha_composite(image);image=bg.convert('RGB')
    else:image=image.convert('RGB')
    image.save(decoded/(path.stem+'.png'));image.thumbnail((120,100));thumbnails.append((name,fmt,image));results.append(item)
width=8*140;height=((len(thumbnails)+7)//8)*130;sheet=Image.new('RGB',(width,max(130,height)),(24,24,24));draw=ImageDraw.Draw(sheet)
for i,(name,fmt,image) in enumerate(thumbnails):
    x=(i%8)*140;y=(i//8)*130;sheet.paste(image,(x+5,y+22));draw.text((x+5,y+5),f'{name} f={fmt:x}',fill='white')
sheet.save(decoded/'contact-sheet.png')
report={'textures':results,'decoded':sum(r['result']=='PASS' for r in results),'unsupported':sum(r['result']!='PASS' for r in results),
        'native_channel_bytes_preserved':True,'cpu_gpu_coherence_verified':False,'material_shading_complete':False,'gameplay_started':False}
(decoded/'decode-report.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps({k:v for k,v in report.items() if k!='textures'},indent=2))
