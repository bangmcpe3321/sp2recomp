"""Summarize private numerical material replay and make an explicitly diagnostic preview."""
import argparse
import array
import hashlib
import json
import math
from pathlib import Path
from PIL import Image,ImageDraw

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('replay',type=Path)
args=parser.parse_args()
directory=args.replay.resolve()
metadata=json.loads((directory/'replay.json').read_text())
width,height=metadata['viewport']
assert 0<width<=1920 and 0<height<=1080
labels=['original','zero-color-map','neutral-screen-input','zero-screen-input']
panels=[]
for label in labels:
    data=(directory/(label+'.rgba32f')).read_bytes()
    assert len(data)==width*height*16
    values=array.array('f',data)
    assert all(math.isfinite(v) for v in values)
    rgb=bytearray(width*height*3)
    for pixel in range(width*height):
        at=pixel*4
        if values[at]==-1 and values[at+1]==-1 and values[at+2]==-1 and values[at+3]==-1:
            rgb[pixel*3:pixel*3+3]=bytes((24,24,24))
        else:
            for c in range(3):
                linear=max(0.,min(1.,values[at+c]*16))
                encoded=linear*12.92 if linear<=.0031308 else 1.055*linear**(1/2.4)-.055
                rgb[pixel*3+c]=round(max(0.,min(1.,encoded))*255)
    preview=Image.frombytes('RGB',(width,height),bytes(rgb))
    preview.save(directory/(label+'-preview.png'))
    preview.thumbnail((640,360))
    panels.append((label,preview))
sheet=Image.new('RGB',(1280,850),(15,15,15))
draw=ImageDraw.Draw(sheet)
draw.text((16,12),'Material sample diagnostic - surface chart, exposure 16x',fill='white')
draw.text((16,32),('Diagnostic mirrored camera' if metadata.get('planar_camera_diagnostic') else 'Captured-camera material inputs')+'; not a gameplay reflection screenshot.',fill=(180,180,180))
for n,(label,image) in enumerate(panels):
    x=(n%2)*640
    y=64+(n//2)*390
    draw.text((x+10,y),label.replace('-',' '),fill='white')
    sheet.paste(image,(x,y+20))
sheet.save(directory/'material-comparison.png')
pixels=array.array('f',(directory/'original.rgba32f').read_bytes())
report={'result':'PASS','shaded_chart_pixels':sum(any(pixels[n+c]!=-1 for c in range(4)) for n in range(0,len(pixels),4)),
        'native_runtime_material_converter':metadata['native_runtime_material_converter'],
        'sample_barycentrics_from_hardware_ray_hits':metadata['sample_barycentrics_from_hardware_ray_hits'],
        'filtering':metadata['filtering'],'material_samples_compared':metadata['compute_raster_material_samples_compared'],
        'compute_raster_max_absolute_error':metadata['compute_raster_max_absolute_error'],
        'exact_raster_input_reference_errors':metadata.get('exact_raster_input_reference_errors',{}),
        'hardware_hit_error_by_input':metadata.get('hardware_hit_error_by_input',{}),
        'planar_camera_diagnostic':metadata.get('planar_camera_diagnostic'),
        'gpu_input_validation':metadata.get('gpu_input_validation'),
        'material_sample_abi':metadata.get('material_sample_abi',1),
        'material_input_validity_mask':metadata.get('material_input_validity_mask',False),
        'repeat_is_byte_identical':metadata['repeat_is_byte_identical'],
        'interventions':metadata['interventions'],'source_view_identity_verified':metadata['native_image_view_identity_independently_verified'],
        'camera_independent_shading':False,'gamewide_complete':False,'gameplay_started':False,
        'comparison_image':'material-comparison.png','preview_exposure':16,
        'material_fixture_sha256':metadata['fixture_sha256'],
        'original_output_sha256':hashlib.sha256((directory/'original.rgba32f').read_bytes()).hexdigest()}
(directory/'validation.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
