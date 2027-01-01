"""Execute current-version action-gate/reset bodies with synthetic prerequisites.

This proves local control flow and writes, not live action or field semantics.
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
from patch_ai_observe import patch_text
FUNCTIONS = {
    'main_011DFBF4': ('code_369.cpp', 'c1464c48e493d57aafaa476a17220cda6dd32b7b98ef803bca5bfac91564b817'),
    'main_011D46B0': ('code_368.cpp', '95eb7bd42adc31d8c516ca3cff4ceb60802d6eb77280dca740a5c0147661d360'),
    'main_011CC7E0': ('code_367.cpp', 'ea3f49fdb546014f48a4435ab3167e248c07540996423e8c247310d8bc0dd737'),
}


def wsl(path):
    value = path.resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    bodies = {}
    for name, (filename, digest) in FUNCTIONS.items():
        body = re.search(r'^void ' + name + r'\(.*?^}\n',
                         (args.generated / filename).read_text(), re.M | re.S)[0]
        assert hashlib.sha256(body.encode()).hexdigest() == digest, name
        bodies[name] = body
    out = ROOT / 'v552/build/ai-hooks' / ('action-gate-test-' + uuid.uuid4().hex[:8])
    out.mkdir()
    prefix = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdarg>
#include <limits>
#include <set>
static std::array<unsigned char, 0x24be000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#include <nx/ai_observe.h>
#define NXB NX_BASE
static std::set<unsigned> logged_sites;
namespace nx {
void log(const char* format, ...) {
    va_list args; va_start(args,format);
    (void)va_arg(args,unsigned); auto site=va_arg(args,unsigned);
    assert(logged_sites.insert(site).second); va_end(args);
}
}
static std::array<unsigned char,0x100> owner{}, context{}, targets{}, candidate{};
static std::array<unsigned char,0x1000> controller{};
static std::array<unsigned char,0x200> linked{}, stack_space{};
static std::array<unsigned char,0x100> nested{};
static unsigned kind=1, fallback_calls=0, predicate_calls=0;
static bool permitted=true, primary=true, fallback=false;
static uint64_t addr(auto& a) { return reinterpret_cast<uint64_t>(a.data()); }
void main_011D2AD4(nx::CPU& c) { assert(c.x[0]==addr(controller)); ++predicate_calls; c.x[0]=kind; }
void main_011D5714(nx::CPU& c) { assert(c.x[0]==addr(controller)); c.x[0]=permitted; }
void main_011C63B4(nx::CPU& c) { assert(c.x[0]==addr(targets)); c.x[0]=primary?addr(candidate):0; }
void main_011C6428(nx::CPU& c) { assert(c.x[0]==addr(targets)); ++fallback_calls; c.x[0]=fallback?addr(candidate):0; }
void main_011CC7E0(nx::CPU&);
void main_011D46B0(nx::CPU&);
'''
    suffix = r'''
static void run(bool accepted, float value=45.f, unsigned skip_flag=0, bool direct=false) {
    owner.fill(0); controller.fill(0); linked.fill(0x5a); nested.fill(0x5a);
    context.fill(0); candidate.fill(0); fallback_calls=predicate_calls=0;
    nx::st<uint64_t>(addr(owner)+0x68,addr(controller));
    nx::st<uint64_t>(addr(owner)+0x78,addr(context));
    nx::st<uint64_t>(addr(context)+0x20,addr(targets));
    nx::st<uint64_t>(addr(controller)+0x910,addr(linked));
    nx::st<uint64_t>(addr(linked)+0x38,addr(nested));
    nx::st<uint32_t>(addr(controller)+0xecc,0x12345678);
    nx::st<uint8_t>(addr(controller)+0xec9,skip_flag);
    nx::st<float>(addr(candidate)+0x5c,value);
    nx::st<float>(NXB+0x24bbd80,45.f);
    auto expected_controller=controller;
    auto expected_linked=linked;
    auto expected_nested=nested;
    auto expected_owner=owner, expected_context=context, expected_candidate=candidate;
    if (accepted) {
        if (!direct || !(skip_flag&1)) expected_controller[0xeec]=1;
        expected_controller[0xec8]=1;
        for (unsigned i=0;i<4;++i) expected_controller[0xecc+i]=0;
        expected_linked[0xcc]=1;
        for (auto pair: {std::pair{0xb4,8}, {0xc0,8}, {0xc8,4}, {0x10c,4}})
            for (int i=0;i<pair.second;++i) expected_linked[pair.first+i]=0;
        expected_nested[0x2d]=0;
    }
    nx::CPU c{};
    c.x[0]=direct?addr(controller):addr(owner); c.x[1]=skip_flag;
    for (unsigned i=19;i<=30;++i) c.x[i]=0x1000+i;
    auto saved=c;
    c.x[31]=addr(stack_space)+stack_space.size(); auto sp=c.x[31];
    if (direct) main_011D46B0(c); else main_011DFBF4(c);
    if (controller!=expected_controller || linked!=expected_linked || nested!=expected_nested)
        fprintf(stderr,"mismatch: kind=%u permitted=%u primary=%u fallback=%u value=%g skip=%u direct=%u accepted=%u flags=%u/%u\n",
                kind,permitted,primary,fallback,value,skip_flag,direct,accepted,controller[0xec8],controller[0xeec]);
    assert(controller==expected_controller && linked==expected_linked && nested==expected_nested);
    assert(owner==expected_owner && context==expected_context && candidate==expected_candidate);
    assert(c.x[31]==sp);
    for (unsigned i=19;i<=29;++i) assert(c.x[i]==saved.x[i]);
}
int main(int argc, char** argv) {
    kind=0; run(false); assert(predicate_calls==1 && fallback_calls==0);
    kind=1; run(false,45,1); assert(predicate_calls==1);
    permitted=false; run(false); assert(predicate_calls==1);
    permitted=true; primary=false; run(false); assert(fallback_calls==1);
    fallback=true; run(true); assert(fallback_calls==1 && predicate_calls==2);
    primary=true; fallback=false; run(true,1000); assert(fallback_calls==0);
    kind=10; run(true,45); run(true,44.999f); run(false,45.001f);
    run(true,std::numeric_limits<float>::quiet_NaN()); // AArch64 b.le includes unordered
    run(false,std::numeric_limits<float>::infinity());
    run(true,-std::numeric_limits<float>::infinity());
    run(true,45,0,true); run(true,45,1,true);
    assert(argc==2);
    if (argv[1][0]=='t') assert(logged_sites==std::set<unsigned>({0x11dfbf4,0x11dfc74,0x11dfc84}));
    else assert(logged_sites.empty());
    puts("PASS: exact action gate/reset chain; all rejection gates, fallback, kind-10 threshold/NaN, exact writes, mode-bit semantics and register/stack preservation; synthetic prerequisites, no live action proof");
}
'''
    patched = patch_text((args.generated / 'code_369.cpp').read_text(), 'code_369.cpp')
    patched_body = re.search(r'^void main_011DFBF4\(.*?^}\n', patched, re.M | re.S)[0]
    import os
    env = os.environ.copy()
    env.pop('NX_GUEST_LOWGUARD', None)
    for name, gate in [('original', bodies['main_011DFBF4']), ('observed', patched_body)]:
        path = out / (name + '.cpp')
        path.write_text(prefix + gate + bodies['main_011D46B0'] + bodies['main_011CC7E0'] + suffix)
        exe = path.with_suffix('.exe')
        subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                        '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
                        wsl(path), '-o', wsl(exe)], check=True)
        for flag in ('0', '1'):
            env['NX_AI_OBSERVE'] = flag
            subprocess.run([str(exe), 'true' if name=='observed' and flag=='1' else 'false'], env=env, check=True)
    (out / 'RESULT.json').write_text(json.dumps(dict(
        function_sha256={name: value[1] for name, value in FUNCTIONS.items()},
        synthetic_memory=True, prerequisite_callees_stubbed=True,
        actual_gate_and_both_reset_functions=True, exact_write_checks=True,
        original_and_patched_checked=True, observation_off_and_on_checked=True,
        live_field_semantics_verified=False, action_or_movement_verified=False,
        game_launched=False, behavior_changed=False), indent=2) + '\n')
    print(out)


if __name__ == '__main__':
    main()
