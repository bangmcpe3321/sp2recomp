"""Compile actual recorder; round-trip complete pad/motion polls without gameplay."""
from pathlib import Path
import os
import struct
import subprocess
import uuid

ROOT = Path(__file__).resolve().parents[4]
out = ROOT / 'v552/build/ai-hooks' / ('input-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)

def wsl(p):
    s = p.resolve().as_posix()
    return '/mnt/' + s[0].lower() + s[2:]

(out / 'test.cpp').write_text(r'''
#include "platform.h"
#include <cassert>
#include <cstring>
#include <stdexcept>
#include <filesystem>
namespace nx::plat {
FILE* fopen_utf8(const std::string& p, const char* m) { return _wfopen(std::filesystem::u8path(p).c_str(), std::wstring(m,m+strlen(m)).c_str()); }
int64_t ftell64(FILE* f) { return _ftelli64(f); }
int fseek64(FILE* f,int64_t o,int a) { return _fseeki64(f,o,a); }
std::string data_root() { return "."; }
uint64_t monotonic_ns() { return 0; }
void log_line(const char*) {}
}
using namespace nx::plat;
int main(int argc,char** argv) {
    const std::string mode=argv[1];
    try {
        if (mode=="bad") { PadState p; input_tape_pad(p); return 2; }
        if (mode=="legacy") { PadState p; input_script(p); assert(p.buttons==kA && !p.rx); return 0; }
        if (mode=="off") { PadState p; p.buttons=kB; p.rx=111; input_tape_pad(p); assert(p.buttons==kB&&p.rx==111); return 0; }
        unsigned char motion[192]{}; motion[0]=5; motion[8]=7;
        float v=1.25f; memcpy(motion+0x10,&v,4); motion[96+8]=8;
        unsigned n=2;
        auto same=[](const PadState& a,const PadState& b) { return a.buttons==b.buttons&&a.lx==b.lx&&a.ly==b.ly&&a.rx==b.rx&&a.ry==b.ry; };
        PadState expected[]={{0xffffffffffffffffull,-32767,32767,123,-456},{kStickL|kStickR,1,-2,3,-4},{}};
        if (mode=="record") {
            input_tape_pad(expected[0]);
            assert(!input_tape_motion(0,16,motion,n,false));
            assert(!input_tape_motion(0,16,motion,n,true));
            input_tape_pad(expected[1]);
            n=0; input_tape_motion(1,1,motion,n,true);
            input_tape_pad(expected[2]); return 0;
        }
        if (mode=="mismatch") { input_tape_motion(0,1,motion,n,false); return 2; }
        if (mode=="replay") {
            unsigned char got[192]{};
            assert(input_tape_motion(0,16,got,n,false)&&n==2&&!memcmp(got,motion,192));
            for (const auto& want:expected) { PadState p{123,10,20,30,40}; input_tape_pad(p); assert(same(p,want)); }
            PadState p{123,1,2,3,4}; input_tape_pad(p); assert(same(p,PadState{}));
            assert(input_tape_motion(1,1,got,n,false)&&n==0);
            assert(input_tape_motion(0,16,got,n,false)&&n==0);
            return 0;
        }
        return 3;
    } catch(const std::runtime_error&) { return mode=="bad"||mode=="mismatch" ? 0 : 4; }
}
''')
subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/src'),
                wsl(out / 'test.cpp'), wsl(ROOT / 'v552/runtime/src/input_script.cpp'),
                '-o', wsl(out / 'test.exe')], check=True)
env = os.environ.copy()
for key in ('NX_INPUT_RECORD', 'NX_INPUT_REPLAY', 'NX_INPUT_SCRIPT', 'NX_INPUT', 'NX_ZLZR_HOLD', 'NX_STICK_SEEK'):
    env.pop(key, None)

def run(mode, **flags):
    subprocess.run([str(out / 'test.exe'), mode], env=env | flags, check=True)

tape = out / 'route.nxi'
run('off')
run('legacy', NX_INPUT_SCRIPT='0:A:1')
run('record', NX_INPUT_RECORD=str(tape))
raw = tape.read_bytes()
assert raw[:8] == b'NXINP002' and len(raw) == 8 + 3 * 25 + 3 + 192 + 3
run('replay', NX_INPUT_REPLAY=str(tape))
run('mismatch', NX_INPUT_REPLAY=str(tape))
run('bad', NX_INPUT_RECORD=str(tape))  # Never overwrite earlier recording.
assert tape.read_bytes() == raw
run('bad', NX_INPUT_RECORD=str(out/'unused.nxi'), NX_INPUT_REPLAY=str(tape))
run('bad', NX_INPUT_REPLAY=str(tape), NX_INPUT_SCRIPT='0:A:1')
run('bad', NX_INPUT_RECORD='')
bad = out / 'bad.nxi'
for data in (b'', b'BADINPUT', raw[:-1], raw[:9], b'NXINP002\x03',
             b'NXINP002\x01\x00\x00', b'NXINP002\x02\x01\x02',
             b'NXINP002\x00'+struct.pack('<Qiiii',0,32768,0,0,0),
             b'NXINP002\x01\x01\x01'+bytes(16)+struct.pack('<f',float('nan'))+bytes(76)):
    bad.write_bytes(data)
    run('bad', NX_INPUT_REPLAY=str(bad))
with bad.open('wb') as f:
    f.truncate(64*1024*1024+1)
run('bad', NX_INPUT_REPLAY=str(bad))
bad.unlink()
print('PASS: full analog/buttons/motion round-trip, independent poll streams, neutral EOF, capacity mismatch, legacy script, default off, no overwrite, malformed/oversized/nonfinite rejection;', out)
