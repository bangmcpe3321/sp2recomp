"""Run the exact guarded FastOcta Offense body with synthetic memory/callee stubs.

This checks branch mechanics, not live sensor meanings or game behavior.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import uuid

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'v552'))
from patch_ai_observe import CALLBACK_FUNCTIONS, patch_text


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    source = (args.generated / 'code_369.cpp').read_text()
    body = re.search(r'^void main_011DEFE4\(.*?^}\n', source, re.M | re.S)[0]
    digest = hashlib.sha256(body.encode()).hexdigest()
    assert digest == CALLBACK_FUNCTIONS['main_011DEFE4']
    out = ROOT / 'v552/build/ai-hooks' / ('offense-test-' + uuid.uuid4().hex[:8])
    out.mkdir()
    prefix = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdarg>
#include <limits>
#include <set>
static std::array<unsigned char, 0x24bc000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#include <nx/ai_observe.h>
#define NXB NX_BASE
static std::set<unsigned> logged_sites;
namespace nx {
void log(const char* format, ...) {
    va_list args; va_start(args, format);
    (void)va_arg(args, unsigned);
    auto site=va_arg(args, unsigned);
    assert(logged_sites.insert(site).second);
    va_end(args);
}
}
struct Inputs {
    bool global_stop=false, target=true, companion=false;
    unsigned mode=0, previous=0, age=100, counter=0;
    float metric=1.f, target_value=20.f, threshold=10.f, factor=.5f;
    unsigned weapon_value=0, observed_count=0, random_value=0;
};
static Inputs in;
static unsigned request=~0u, action_calls=0, mode_calls=0, fallback_calls=0;
static uint64_t requested_owner=0;
static std::array<unsigned char, 0x200> owner{}, stack_space{};
static std::array<unsigned char, 0x600> controller{};
static std::array<unsigned char, 0x100> context{}, targets{}, companion{}, candidate{}, params{}, weapon{}, player{};
static std::array<uint64_t, 40> vtable{};
static uint64_t addr(auto& value) { return reinterpret_cast<uint64_t>(value.data()); }
void main_011E8738(nx::CPU& c) { c.v[0].f32[0]=in.metric; }
void main_011E876C(nx::CPU& c) { c.x[0]=in.observed_count; }
void main_011B0340(nx::CPU& c) { c.x[0]=in.global_stop; }
void main_011D54DC(nx::CPU& c) { ++mode_calls; c.x[0]=in.mode; }
void main_011C63B4(nx::CPU& c) { c.x[0]=in.target ? addr(candidate) : 0; }
void main_011C6428(nx::CPU& c) { ++fallback_calls; c.x[0]=in.target ? addr(candidate) : 0; }
void main_011C8AE0(nx::CPU& c) { c.x[0]=addr(params); }
void main_000E51B4(nx::CPU& c) { c.x[0]=in.random_value; }
void main_019F8578(nx::CPU& c) { requested_owner=c.x[0]; request=uint32_t(c.x[1]); }
void main_011DFBF4(nx::CPU& c) { assert(c.x[0]==addr(owner)); ++action_calls; }
namespace nx { void call(CPU& c, uint64_t target) { assert(target==123); c.x[0]=addr(params)+0x80; } }
'''
    suffix = r'''
static void run(unsigned expected_request, unsigned expected_actions=0) {
    owner.fill(0); context.fill(0); controller.fill(0); companion.fill(0);
    candidate.fill(0); params.fill(0); weapon.fill(0); player.fill(0); vtable.fill(0);
    request=~0u; action_calls=mode_calls=fallback_calls=0; requested_owner=0;
    nx::st<uint64_t>(addr(owner)+0x68,addr(controller));
    nx::st<uint64_t>(addr(owner)+0x78,addr(context));
    nx::st<uint32_t>(addr(owner)+0x98,in.previous);
    nx::st<uint32_t>(addr(owner)+0x94,in.age);
    nx::st<uint32_t>(addr(owner)+0xd4,in.counter);
    nx::st<uint64_t>(addr(context)+0x20,addr(targets));
    nx::st<uint64_t>(addr(context)+0x28,addr(companion));
    nx::st<uint64_t>(addr(companion)+0x10,in.companion ? 1 : 0);
    nx::st<float>(addr(candidate)+0x5c,in.target_value);
    nx::st<float>(addr(params)+0x80,in.threshold);
    nx::st<float>(addr(params)+0x4c,in.factor);  // team=0, row=1, component=3
    nx::st<uint32_t>(addr(controller)+0x328,0);
    nx::st<uint64_t>(addr(controller)+0x4d0,addr(weapon));
    nx::st<uint32_t>(addr(weapon)+0x118,in.weapon_value);
    nx::st<uint64_t>(addr(controller)+0x588,addr(player));
    nx::st<uint64_t>(addr(player)+0x10,addr(controller));
    nx::st<uint64_t>(addr(controller)+0x480,addr(vtable));
    vtable[0xd8/8]=123;
    nx::st<float>(NXB+0x24bb918,.1f);
    nx::CPU c{};
    c.x[0]=addr(owner); c.x[19]=0x199; c.x[20]=0x200;
    c.x[31]=addr(stack_space)+stack_space.size(); auto sp=c.x[31];
    main_011DEFE4(c);
    assert(request==expected_request && action_calls==expected_actions);
    if (request!=~0u) assert(requested_owner==addr(owner)+0x80);
    assert(c.x[31]==sp && c.x[19]==0x199 && c.x[20]==0x200);
}
int main(int argc, char** argv) {
    in={}; in.global_stop=true; run(~0u); assert(mode_calls==0);
    in={}; in.previous=6; in.age=59; run(~0u); assert(mode_calls==0);
    in.age=60; in.target=false; run(5); assert(mode_calls==1);
    for (auto mode: {2u,3u}) { in={}; in.mode=mode; run(~0u); }
    in={}; in.mode=10; in.target=false; run(5);
    assert(fallback_calls==1);
    in={}; in.target=false; in.companion=true; run(2);
    in={}; in.companion=true; in.target_value=11; in.threshold=10; run(2);
    in.target_value=10; run(6);  // strict > threshold, not >=
    in={}; in.target_value=30; in.metric=.05f; in.factor=.5f; run(~0u,1);
    in.target_value=29; run(6);
    in={}; in.metric=.1f; run(6);  // exact metric threshold takes weapon path
    in={}; in.metric=.05f; in.factor=.5001f; run(6);
    in={}; in.metric=.05f; in.factor=.5f; in.observed_count=1; in.random_value=2; run(6);
    in={}; in.metric=.05f; run(6); assert(nx::ld<uint32_t>(addr(owner)+0xd4)==60);
    assert(nx::ld<uint8_t>(addr(owner)+0xd0)==0);  // sampled before counter becomes 60
    in.counter=7; run(6); assert(nx::ld<uint32_t>(addr(owner)+0xd4)==7);
    assert(nx::ld<uint8_t>(addr(owner)+0xd0)==1);
    in={}; in.metric=std::numeric_limits<float>::quiet_NaN(); run(6);
    assert(argc==2);
    if (argv[1][0]=='t') assert(logged_sites == std::set<unsigned>({
        0x11defe4,0x11df07c,0x11df178,0x11df1d0,0x11df1d8,0x11df1fc}));
    else assert(logged_sites.empty());
    puts("PASS: exact Offense body: early returns, AttackTarget/Escape/Search/action paths, strict boundaries, counter mechanics and register/stack preservation; synthetic inputs, not live sensor proof");
}
'''
    patched = patch_text(source, 'code_369.cpp')
    patched_body = re.search(r'^void main_011DEFE4\(.*?^}\n', patched, re.M | re.S)[0]
    import os
    env = os.environ.copy()
    env.pop('NX_GUEST_LOWGUARD', None)
    for name, function in [('original', body), ('observed', patched_body)]:
        path = out / (name + '.cpp')
        path.write_text(prefix + function + suffix)
        executable = path.with_suffix('.exe')
        subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                        '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
                        wsl(path), '-o', wsl(executable)], check=True)
        for flag in ('0', '1'):
            env['NX_AI_OBSERVE'] = flag
            expected = 'true' if name == 'observed' and flag == '1' else 'false'
            subprocess.run([str(executable), expected], env=env, check=True)
    (out / 'RESULT.json').write_text(json.dumps(dict(
        function='main_011DEFE4', original_body_sha256=digest, actual_cpu_helpers=True,
        synthetic_memory=True, callees_stubbed=True, original_and_patched_checked=True, game_launched=False,
        live_sensor_semantics_verified=False, behavior_changed=False), indent=2))
    print(out)


if __name__ == '__main__':
    main()
