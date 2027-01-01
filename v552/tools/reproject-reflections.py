"""Offline hybrid-reflection diagnostic using GPU intersections and captured color.

Reflected geometry is hardware ray traced. Radiance is looked up only when the
hit projects to a visible surface in the captured camera. This is not material
shading or a complete in-game effect. The floor test is an explicit diagnostic
assumption, never an inferred Splatoon ink/material classification.
"""
from pathlib import Path
import argparse,json,math,struct
from PIL import Image,ImageDraw

def sub(a,b):return tuple(x-y for x,y in zip(a,b))
def dot(a,b):return sum(x*y for x,y in zip(a,b))
def cross(a,b):return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])
def transform(rows,position):return tuple(dot(row[:3],position)+row[3] for row in rows)
def normal(vertices,indices,primitive):
    a,b,c=(vertices[indices[primitive*3+k]] for k in range(3));n=cross(sub(b,a),sub(c,a));length=math.sqrt(dot(n,n))
    return tuple(v/length for v in n) if length>1e-12 else (0,0,0)
def srgb_linear(value):
    value=value/255
    return value/12.92 if value<=0.04045 else ((value+0.055)/1.055)**2.4
def srgb_encode(value):return round(255*(value*12.92 if value<=0.0031308 else 1.055*value**(1/2.4)-0.055))

def main(scene,color_path):
    camera=json.loads((scene/'camera.json').read_text())
    vertices=list(struct.iter_unpack('<3f',(scene/'vertices.bin').read_bytes()))
    raw=(scene/'indices.bin').read_bytes();indices=struct.unpack('<'+str(len(raw)//4)+'I',raw)
    hits=list(struct.iter_unpack('<4I4f',(scene/'hardware-reflections.ppm.hits.bin').read_bytes()))
    width=height=128
    if len(hits)!=width*height:raise ValueError('unexpected ray-grid size')
    source=Image.open(color_path).convert('RGB');vx,vy,vw,vh=camera['viewport']
    if vx<0 or vy<0 or vx+vw>source.width or vy+vh>source.height:raise ValueError('scene viewport outside captured image')
    base=source.crop((vx,vy,vx+vw,vy+vh)).resize((width,height),Image.Resampling.BILINEAR)
    output=base.copy();mask=Image.new('RGB',(width,height));counts={'no_hit':0,'not_horizontal':0,'offscreen':0,'occluded':0,'used':0}
    for i,hit in enumerate(hits):
        x,y=i%width,i//width
        if not hit[0] or not hit[3]:counts['no_hit']+=1;continue
        n=normal(vertices,indices,hit[3]-1)
        if abs(n[1])<0.95:counts['not_horizontal']+=1;continue
        a,b,c=(vertices[indices[hit[1]*3+k]] for k in range(3));u,v=hit[5:7]
        position=tuple(a[k]*(1-u-v)+b[k]*u+c[k]*v for k in range(3))
        view=transform(camera['view'],position);clip=transform(camera['projection'],view)
        if not math.isfinite(clip[3]) or clip[3]<=0:counts['offscreen']+=1;continue
        uv=((clip[0]/clip[3]+1)/2,(1-clip[1]/clip[3])/2)
        if not all(0<=q<1 for q in uv):counts['offscreen']+=1;continue
        sample=hits[min(height-1,int(uv[1]*height))*width+min(width-1,int(uv[0]*width))]
        distance=math.sqrt(dot(sub(position,camera['eye']),sub(position,camera['eye'])))
        # Conservative visibility gate against the primary traced depth. It
        # cannot validate omitted/skinned geometry or the final image's HUD.
        if not sample[3] or abs(sample[7]-distance)>max(0.2,distance*0.005):counts['occluded']+=1;continue
        reflect_color=source.getpixel((vx+min(vw-1,int(uv[0]*vw)),vy+min(vh-1,int(uv[1]*vh))))
        original=base.getpixel((x,y));strength=0.35
        output.putpixel((x,y),tuple(max(0,min(255,srgb_encode(srgb_linear(a)*(1-strength)+srgb_linear(b)*strength))) for a,b in zip(original,reflect_color)))
        mask.putpixel((x,y),(40,220,120));counts['used']+=1
    display_size=(640,round(640*vh/vw))
    images=[base.resize(display_size,Image.Resampling.NEAREST),output.resize(display_size,Image.Resampling.NEAREST),mask.resize(display_size,Image.Resampling.NEAREST)]
    canvas=Image.new('RGB',(display_size[0]*3,display_size[1]+35),(20,20,24));draw=ImageDraw.Draw(canvas)
    labels=['Captured color (128 x 128 sample grid)','Experimental RT hits + screen-color lookup','Accepted reflection samples (green)']
    for n,(im,label) in enumerate(zip(images,labels)):
        canvas.paste(im,(n*display_size[0],35));draw.text((n*display_size[0]+8,10),label,fill='white')
    canvas.save(scene/'reflection-lookup-preview.png')
    report={'mode':'offline screen-color lookup prototype','ray_intersections':'hardware ray query',
        'crop':camera['viewport'],'samples':len(hits),'coverage':counts,'diagnostic_floor_normal_y':0.95,'diagnostic_strength':0.35,
        'radiance_offscreen':False,'actual_material_classification':False,'pre_hud_color':False,'complete_scene':False,'gameplay_started':False}
    (scene/'reflection-lookup.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('scene',type=Path);parser.add_argument('color',type=Path)
    args=parser.parse_args();main(args.scene,args.color)
