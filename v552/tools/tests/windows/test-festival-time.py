"""Check guest time IPC and the exact current festival phase body without booting.

Generated input is the user's USA v5.5.2 main directory. Callees use synthetic
clock availability/time, so phase tests do not prove live activation or matches.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
COMPILER = '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++'


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    source = (args.generated / 'code_055.cpp').read_text()
    body = re.search(r'^void main_00324388\(.*?^}\n', source, re.M | re.S)[0]
    # Pin the unmodified generated body, not an inferred replacement algorithm.
    digest = hashlib.sha256(body.encode()).hexdigest()
    assert digest == 'd29604b2c703aae2c36d630d76659ce2f909f39b2ff2ac283872209ed4235f20', digest
    update = re.search(r'^void main_0032704C\(.*?^}\n', source, re.M | re.S)[0]
    update_digest = hashlib.sha256(update.encode()).hexdigest()
    assert update_digest == '972363825f8c7922a845fcda68ccadd10fd48b398950f2ecebc0f7636e1ac8af', update_digest
    spec = importlib.util.spec_from_file_location('patch_festival_clock', ROOT / 'v552/patch_festival_clock.py')
    patch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patch)
    patched = patch.patch_text(source)
    assert patch.patch_text(patched) == patched
    assert patched.replace(patch.INCLUDE, '').replace(patch.ADAPTER, '') == source
    assert set(patch.FUNCTIONS) == {'main_00324388', 'main_0032704C'}
    original_bodies = dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', source, re.M | re.S))
    result_bodies = dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', patched, re.M | re.S))
    assert {name for name in original_bodies if original_bodies[name] != result_bodies[name]} == set(patch.FUNCTIONS)
    for damaged in (source.replace('void main_00324388(', 'void main_00324389(', 1),
                    source.replace(body, body.replace('// ret', '// altered ret', 1)),
                    patched.replace(patch.ADAPTER, '', 1),
                    patched.replace(patch.ADAPTER, patch.ADAPTER + patch.ADAPTER, 1)):
        try:
            patch.patch_text(damaged)
        except ValueError:
            pass
        else:
            raise AssertionError('Accepted modified or partial adapter')
    patched_bodies = '\n'.join(re.search(r'^void ' + name + r'\(.*?^}\n', patched, re.M | re.S)[0]
                               for name in ('main_00324388', 'main_0032704C', 'main_0032A500', 'main_0032A5B8'))
    conflict = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"
    ], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
    parent = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
    with tempfile.TemporaryDirectory(prefix='sp2-festival-time-', dir=parent) as temporary:
        out = Path(temporary)
        def compile(source, executable):
            subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                            '-I' + wsl(ROOT / 'v552/runtime/include'),
                            '-I' + wsl(ROOT / 'v552/runtime/src'),
                            wsl(source), '-o', wsl(executable)], check=True)
        executable = out / 'time.exe'
        compile(Path(__file__).with_name('time-test.cpp'), executable)
        subprocess.run([str(executable), 'normal'], env=env, check=True)
        isolated = dict(env, NX_BCAT_ROOT=str(out / 'delivery'), RECOMPLAUNCHER_DATA=str(out / 'data'))
        subprocess.run([str(executable), 'valid'], env=dict(isolated, NX_GUEST_UNIX_TIME='1563451200'), check=True)
        for value in ('-1', '+1', ' 1', '1 ', '1x', '4102444801', '999999999999999999999999'):
            subprocess.run([str(executable), 'invalid'], env=dict(isolated, NX_GUEST_UNIX_TIME=value), check=True)
        for missing in ('NX_BCAT_ROOT', 'RECOMPLAUNCHER_DATA'):
            invalid = dict(isolated, NX_GUEST_UNIX_TIME='1563451200'); invalid.pop(missing)
            subprocess.run([str(executable), 'invalid'], env=invalid, check=True)
        subprocess.run([str(executable), 'invalid'], env=dict(isolated, NX_GUEST_UNIX_TIME='1563451200',
                                                            NX_LAN_PEER='127.0.0.1'), check=True)
        phase = out / 'phase.cpp'
        phase_source = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdint>
static std::array<unsigned char, 0x2cfe000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
static bool available = true;
static uint64_t now = 0;
static bool local_clock = false;
static unsigned readiness_calls = 0;
namespace nx { bool guest_festival_clock_enabled() { return local_clock; } }
void main_000A5F38(nx::CPU& c) { ++readiness_calls; c.x[0] = available; }
void main_000A5F48(nx::CPU& c) { c.x[0] = now; }
// Session-dependent callees must remain unreachable while offline, even when
// explicit local time is enabled. The broad adapter previously entered here.
void main_019F33C8(nx::CPU&) { assert(false && "session gate bypassed"); }
void main_0032C4D0(nx::CPU&) { assert(false); }
void main_00323830(nx::CPU&) { assert(false); }
void main_0032420C(nx::CPU&) { assert(false); }
void main_000E23A0(nx::CPU&) { assert(false); }
''' + 'FUNCTION_BODIES' + r'''
int main() {
  for (bool enabled : {false, true}) {
   local_clock=enabled;
   available=!enabled;
   readiness_calls=0;
    std::array<unsigned char, 0x2d88> owner{};
    std::array<unsigned char, 0x100> stack{};
    const uint64_t address = reinterpret_cast<uint64_t>(owner.data());
    nx::st<uint64_t>(NXB + 0x2cfd5f8, address);
    // Synthetic ordered timestamps with the original field offsets.
    for (unsigned i=0; i<4; ++i) nx::st<uint64_t>(address+0x2d68+8*i, 100+100*i);
    const auto before = owner;
    for (auto [time, expected] : std::array<std::array<uint64_t,2>, 11>{{
            {0,0},{99,0},{100,1},{199,1},{200,2},{299,2},
            {300,3},{399,3},{400,0},{401,0},{UINT64_MAX,0}}}) {
        now=time;
        nx::CPU c{}; c.x[0]=address; c.x[19]=19; c.x[20]=20; c.x[29]=29;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); auto sp=c.x[31];
        main_00324388(c);
        assert(c.x[0]==expected && c.x[19]==19 && c.x[20]==20 && c.x[29]==29 && c.x[31]==sp);
        assert(owner==before);
        // The original updater requires validated festival data as well as time.
        for (bool valid : {false, true}) {
            auto expected_owner = before;
            owner = before; owner[0x2d64] = valid;
            expected_owner[0x2d64] = valid;
            nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected_owner.data()) + 0x2d60,
                             valid ? uint32_t(expected) : UINT32_MAX);
            c = {}; c.x[0]=address; c.x[19]=19; c.x[20]=20; c.x[29]=29; c.x[31]=sp;
            main_0032704C(c);
            assert(owner == expected_owner && c.x[19]==19 && c.x[20]==20 && c.x[29]==29 && c.x[31]==sp);
        }
        owner = before;
    }
    available=false;
    nx::CPU c{}; c.x[0]=address; c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
    main_00324388(c); assert(uint32_t(c.x[0])==UINT32_MAX);
    owner[0x2d64]=1;
    c = {}; c.x[0]=address; c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
    main_0032704C(c); assert(nx::ld<uint32_t>(address+0x2d60)==UINT32_MAX);
     assert(readiness_calls > 0);
     local_clock=enabled;
     for (auto [gate, expected] : std::array<std::pair<void (*)(nx::CPU&), uint64_t>, 2>{{
             {main_0032A500, 0}, {main_0032A5B8, 1}}}) {
         c = {}; c.x[19]=19; c.x[20]=20; c.x[29]=29;
         c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); auto sp=c.x[31];
         gate(c);
         assert(c.x[0]==expected && c.x[19]==19 && c.x[20]==20 && c.x[29]==29 && c.x[31]==sp);
     }
   }
    puts("PASS exact festival phase/readiness bodies, all boundaries, invalid data rejection and offline session-gate regression; no live activation proof");
}
'''
        # Disabled adapter has original behavior. Enabled adapter admits only the
        # festival readiness call; invalid data still yields an invalid phase.
        phase_source = phase_source.replace('available=false;\n', 'available=false; local_clock=false;\n')
        phase.write_text(phase_source.replace('FUNCTION_BODIES', patched_bodies))
        executable = out / 'phase.exe'
        compile(phase, executable)
        subprocess.run([str(executable)], env=env, check=True)
    print(json.dumps(dict(function='main_00324388', body_sha256=digest,
                          update_function='main_0032704C', update_body_sha256=update_digest,
                          synthetic_inputs=True, game_started=False, live_activation_verified=False)))


if __name__ == '__main__':
    main()
