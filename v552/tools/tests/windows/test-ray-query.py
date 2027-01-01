"""Compile/run bounded offline hardware-reflection tests. Never start gameplay."""
from pathlib import Path
import hashlib,json,os,subprocess,sys,time,uuid
from datetime import datetime,timezone,timedelta
root=Path(__file__).resolve().parents[3]
out=root/'build/ray-query';out.mkdir(parents=True,exist_ok=True)
sdk=Path(r'C:\VulkanSDK\1.4.363.1')
def posix(p):
    p=Path(p).resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
def run(args,**kwargs):
    result=subprocess.run([str(x) for x in args],capture_output=True,text=True,**kwargs)
    print(result.stdout,end='',flush=True)
    if result.stderr:print(result.stderr,end='',file=sys.stderr,flush=True)
    if result.returncode:raise RuntimeError(f'Command failed with exit {result.returncode}: {args[0]}')
    return result
processes=subprocess.check_output(['powershell','-NoProfile','-Command',
    "@(Get-Process -Name 'sp2-v552*' -ErrorAction SilentlyContinue).Count"],text=True).strip()
if processes!='0':raise SystemExit('Close the game normally before compiling GPU tests.')
compiler='/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++'
run([sys.executable,root/'tools/generate-reflection-shaders.py'])
flags=['-std=c++20','-O1','-static','-I'+posix(root/'runtime/src'),'-I/home/hexa/vkheaders/include']
shader=out/'ray_query_reflections.comp.spv'
run([sdk/'Bin/glslc.exe','--target-env=vulkan1.2','-O',root/'runtime/shaders/ray_query_reflections.comp','-o',shader])
run([sdk/'Bin/spirv-val.exe','--target-env','vulkan1.2',shader])
color_shader=out/'ray_query_reflection_color.comp.spv'
run([sdk/'Bin/glslc.exe','--target-env=vulkan1.2','-O',root/'runtime/shaders/ray_query_reflection_color.comp','-o',color_shader])
run([sdk/'Bin/spirv-val.exe','--target-env','vulkan1.2',color_shader])
run(['wsl','-d','Ubuntu','--',compiler,*flags,posix(root/'tools/tests/windows/ray-query-device-test.cpp'),'-o',posix(out/'ray-query-device-test.exe')])
device=run([out/'ray-query-device-test.exe'])
run(['wsl','-d','Ubuntu','--',compiler,*flags,posix(root/'tools/tests/windows/ray-query-reflections-test.cpp'),
     posix(root/'runtime/src/nvn/ray_query_reflections.cpp'),posix(root/'runtime/src/nvn/reflection_overlay.cpp'),posix(root/'runtime/src/nvn/reflection_image_capture.cpp'),posix(sdk/'Lib/vulkan-1.lib'),'-o',posix(out/'ray-query-reflections-test.exe')])
started=time.perf_counter()
empty_layers=out/'empty-implicit-layers';empty_layers.mkdir(exist_ok=True)
env=os.environ.copy()
# Isolate this offline test from third-party capture/overlay registrations.
# The explicit Khronos validation layer remains required by the test executable.
env['VK_IMPLICIT_LAYER_PATH']=str(empty_layers)
env['SP2_RT_COLOR_SHADER']=str(color_shader)
env['SP2_RT_OVERLAY_PREVIEW']=str(out/'overlay-filter')
env['SP2_RT_IMAGE_CAPTURE_OUTPUT']=str(out/('image-capture-fixture-'+uuid.uuid4().hex[:8]))
result=run([out/'ray-query-reflections-test.exe',shader,out/'reflections.ppm'],timeout=30,env=env)
report={'date':datetime.now(timezone(timedelta(hours=7))).date().isoformat(),'device_policy_test':device.stdout.strip(),'gpu_test':result.stdout.strip(),
        'gpu_seconds':round(time.perf_counter()-started,3),'validation_stderr':result.stderr,
        'shader_sha256':hashlib.sha256(shader.read_bytes()).hexdigest(),
        'color_shader_sha256':hashlib.sha256(color_shader.read_bytes()).hexdigest(),'backend_memory_limit_mib':64,
        'gameplay_started':False,'game_scene_connected':False,'published':False}
(out/'validation.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
