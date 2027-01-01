"""Check shader contracts against private captured programs. Never start gameplay."""
from pathlib import Path
import argparse,json,subprocess
root=Path(__file__).resolve().parents[3];out=root/'build/ray-query';out.mkdir(parents=True,exist_ok=True)
parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('capture',type=Path);args=parser.parse_args();capture=args.capture.resolve()
if subprocess.check_output(['powershell','-NoProfile','-Command',"@(Get-Process -Name 'sp2-v552*' -ErrorAction SilentlyContinue).Count"],text=True).strip()!='0':raise SystemExit('Close the game before compiling.')
def posix(p):
    p=p.resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
exe=out/'reflection-contract-test.exe'
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-I'+posix(root/'runtime/src'),posix(root/'tools/tests/windows/reflection-contract-test.cpp'),'-o',posix(exe)],check=True)
draws=json.loads((capture/'scene.json').read_text())['draws'];files={d['vs']:capture/d['vs_file'] for d in draws if d['vs_file']}
fragments={d['fs']:capture/d['fs_file'] for d in draws if d['fs_file']}
p=subprocess.run([str(exe),*[str(f) for f in files.values()],*[str(f) for f in fragments.values()]],capture_output=True,text=True)
if p.returncode:print(p.stdout);print(p.stderr)
p.check_returncode()
matched={path for line in p.stdout.splitlines() if line.startswith('MATCH ') for path in [line[6:]]}
opaque={line[len('OPAQUE-CANDIDATE '):] for line in p.stdout.splitlines() if line.startswith('OPAQUE-CANDIDATE ')}
report={'result':'PASS','programs':len(files),'matched_programs':[k for k,v in files.items() if str(v) in matched],
        'matched_draws':sum(str(capture/d['vs_file']) in matched for d in draws if d['vs_file']),
        'fragment_programs':len(fragments),'full_coverage_fragment_candidates':[k for k,v in fragments.items() if str(v) in opaque],
        'opaque_depth_draw_candidates':sum(str(capture/d['vs_file']) in matched and str(capture/d['fs_file']) in opaque and d['depth_test'] and d['depth_write'] for d in draws if d['vs_file'] and d['fs_file']),
        'unrecognized_is_unsupported':True,'complete_scene':False,'material_shading_implemented':False,'gameplay_started':False,'stdout':p.stdout}
(capture/'shader-contract-validation.json').write_text(json.dumps(report,indent=2)+'\n');print(p.stdout.splitlines()[-1]);print(json.dumps({k:v for k,v in report.items() if k not in ('stdout','matched_programs','full_coverage_fragment_candidates')},indent=2))
