"""Run unchanged v5.5.2 loader start/reset bodies against synthetic objects.

This proves snapshot/reset ordering, not real resource lifetime or event activation.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
COMPILER = '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++'
FUNCTIONS = {
    '00329FA0': '94649131091a757611d675d9b71742bb298c1d009f3aff139af07bdc20cebfcb',
    '00327C3C': '4b78499f08bb24150ff6fb41c22381bac92b25a73b9376826bc496a2d1ac805d',
    '0032420C': 'dcf16277924a5180a2025437e3b4e8b4e71e787d9f3884e32c08048c3a740d89',
    '00324240': 'ca486718b5fb5773d28bc7022d94e631a9b513e4f9b9aa857bd33c5eaa8f27a2',
    '00324204': '63b1672af97668a6875b2bb93775e43b8ec05cddbd5da2b5e6e0b6900cc7e9e0',
    '00323830': 'd9685e903a0762f815f271ebb9c3a106dda20d77d81876dc253467e499394b10',
    '00323874': 'cebae711ab0bdfd85f303b6ad97e40fdebe42d013514e3e0d5a66f2980596c56',
    '0032C4D0': '0e9b23043846301ea5f224e465166d3a843b99cabd62a6e26a53dc53355df26c',
    '0032A0C0': '71a6b7afee00e641768643660166913d3d1ed62096bf2396550158e2d5fc8aa0',
    '00329314': '45c1374a19c81f5c1821afae6e0278aa2e0f53cbaa73f7af12c7596c3fc7d14e',
}

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
static std::array<unsigned char,0x2d00000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
static uint64_t loader, manager, versus, festival, coop, special;
static unsigned resets, session_checks, special_checks, transitions;
static bool session_valid, special_valid;
static bool load_callback, load_success, invalid_version;
static unsigned phase, resource_calls, error_resets;
static uint32_t stage;
static uint64_t selected_state;
static std::array<unsigned char,0x90> expected_loader;
void main_0032A500(nx::CPU& c) {
    assert(c.x[0]==loader && !resets); ++session_checks; c.x[0]=session_valid;
}
void main_0032E62C(nx::CPU& c) {
    assert(c.x[0]==special && !resets); ++special_checks; c.x[0]=special_valid;
}
static void reset(nx::CPU& c, uint64_t object, unsigned order) {
    assert(c.x[0]==object && resets==order);
    // All snapshots must precede the first destructive reset.
    assert(std::memcmp(reinterpret_cast<void*>(loader),expected_loader.data(),expected_loader.size())==0);
    ++resets; nx::st<uint8_t>(object+0x11,0xee);
}
void main_0032C2F4(nx::CPU& c) { reset(c,versus,0); }
void main_00324618(nx::CPU& c) { reset(c,festival,1); }
void main_00323A40(nx::CPU& c) { reset(c,coop,2); }
void main_019F8578(nx::CPU& c) {
    assert(c.x[0]==loader);
    if (!load_callback) assert(c.x[1]==1 && resets==3);
    selected_state=c.x[1]; ++transitions;
}
void main_00324ABC(nx::CPU& c) { assert(c.x[0]==festival); c.x[0]=load_success; }
void main_00324378(nx::CPU& c) { assert(c.x[0]==festival); c.x[0]=stage; }
void main_00324438(nx::CPU& c) { assert(c.x[0]==festival); c.x[0]=phase; }
void main_00324230(nx::CPU& c) { assert(c.x[0]==festival); c.x[0]=invalid_version; }
void main_0032E1DC(nx::CPU& c) {
    assert(c.x[0]==versus && c.x[2]==festival+0x2d70 && c.x[3]==festival+0x240);
    const uint32_t expected_stage=stage==9999 && !nx::ld<uint8_t>(festival+0x10) ? UINT32_MAX : stage;
    assert(uint32_t(c.x[1])==expected_stage && c.x[4]==unsigned(phase==5 || phase==6));
    ++resource_calls;
}
void main_0032A0D4(nx::CPU&) { ++error_resets; }
FUNCTION_BODIES
int main() {
    std::array<unsigned char,0x90> owner{};
    std::array<unsigned char,0x48> mgr{};
    static std::array<unsigned char,0x33350> vs{};
    static std::array<unsigned char,0x2da0> fes{};
    std::array<unsigned char,0x40> co{}, spc{};
    std::array<unsigned char,0x17e8> status{};
    std::array<unsigned char,0x100> stack{};
    std::array<unsigned char,13> config{};
    for (unsigned i=0;i<config.size();++i) config[i]=i+1;
    const auto original_config=config;
    loader=reinterpret_cast<uint64_t>(owner.data());
    manager=reinterpret_cast<uint64_t>(mgr.data());
    versus=reinterpret_cast<uint64_t>(vs.data());
    festival=reinterpret_cast<uint64_t>(fes.data());
    coop=reinterpret_cast<uint64_t>(co.data());
    special=reinterpret_cast<uint64_t>(spc.data());
    uint64_t manager_pointer=manager, status_pointer=reinterpret_cast<uint64_t>(status.data());
    nx::st<uint64_t>(NXB+0x2cfd5e8,reinterpret_cast<uint64_t>(&manager_pointer));
    nx::st<uint64_t>(NXB+0x2cfcf88,reinterpret_cast<uint64_t>(&status_pointer));
    nx::st<uint64_t>(manager+0x30,versus);
    nx::st<uint64_t>(manager+0x38,festival);
    nx::st<uint64_t>(manager+0x40,coop);
    unsigned cases=0;
    // Disabled flag, invalid ID, invalid secondary field, fully valid.
    for (unsigned v=0;v<4;++v)
    for (unsigned f=0;f<4;++f)
    for (unsigned p=0;p<4;++p)
    for (bool session : {false,true})
    for (bool valid_special : {false,true}) {
        owner.fill(0xa5); vs.fill(0); fes.fill(0); co.fill(0); spc.fill(0); status.fill(0x55);
        nx::st<uint8_t>(versus+0x33349,v!=0);
        nx::st<uint32_t>(versus+0x33344,v==3 ? 0x80000000 : v==2 ? 7 : UINT32_MAX);
        nx::st<uint64_t>(versus+0x33338,special);
        nx::st<uint32_t>(special+0x10,123);
        nx::st<uint8_t>(festival+0x2d64,f!=0);
        nx::st<uint32_t>(festival+0x2d60,f>=2 ? 2 : UINT32_MAX);
        nx::st<uint32_t>(festival+0x234,4058);
        nx::st<uint8_t>(coop+0x2c,p!=0);
        nx::st<uint32_t>(coop+0x24,p>=2 ? 42 : UINT32_MAX);
        nx::st<uint32_t>(coop+0x28,p==3 ? 0 : UINT32_MAX);
        // Versus/festival each have two validity conditions, unlike coop's three.
        const bool vv=v==2, fv=f>=2, cv=p==3;
        expected_loader=owner;
        const auto e=reinterpret_cast<uint64_t>(expected_loader.data());
        std::memcpy(expected_loader.data()+0x58,config.data(),config.size());
        nx::st<uint8_t>(e+0x74,session); nx::st<uint8_t>(e+0x75,vv);
        if (cv) nx::st<uint32_t>(e+0x6c,42);
        if (vv && valid_special) nx::st<uint32_t>(e+0x70,123);
        if (fv) { nx::st<uint32_t>(e+0x78,4058); nx::st<uint32_t>(e+0x7c,2); }
        session_valid=session; special_valid=valid_special;
        resets=session_checks=special_checks=transitions=0;
        auto expected_vs=vs; auto expected_fes=fes; auto expected_co=co;
        expected_vs[0x11]=expected_fes[0x11]=expected_co[0x11]=0xee;
        auto expected_status=status;
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected_status.data())+0x17e4,0);
        nx::CPU c{}; c.x[0]=loader; c.x[1]=reinterpret_cast<uint64_t>(config.data());
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); const auto sp=c.x[31];
        main_00329FA0(c);
        nx::st<uint8_t>(e+0x81,0); nx::st<uint16_t>(e+0x82,0);
        nx::st<uint32_t>(e+0x68,0); nx::st<uint8_t>(e+0x8c,0);
        assert(owner==expected_loader && config==original_config);
        assert(vs==expected_vs && fes==expected_fes && co==expected_co && status==expected_status);
        assert(resets==3 && session_checks==1 && special_checks==unsigned(vv) && transitions==1);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp);
        ++cases;
    }
    for (auto state : {0u,1u,UINT32_MAX}) {
        nx::st<uint32_t>(loader+0x10,state);
        const auto before=owner;
        nx::CPU c{}; c.x[0]=loader; c.x[31]=1234; c.x[30]=30;
        main_0032A0C0(c);
        assert(c.x[0]==unsigned(state==0) && owner==before && c.x[31]==1234 && c.x[30]==30);
    }
    unsigned callback_cases=0;
    load_callback=true;
    for (bool success : {false,true})
    for (bool invalid : {false,true})
    for (auto special_stage : {3u,9999u})
    for (bool loaded : {false,true})
    for (auto current_phase : {4u,5u,6u,7u}) {
        owner.fill(0xa5); status.fill(0x55); fes[0x10]=loaded;
        const auto original_festival=fes; const auto original_versus=vs; const auto original_coop=co;
        auto expected=owner; auto expected_status=status;
        load_success=success; invalid_version=invalid; stage=special_stage; phase=current_phase;
        transitions=resource_calls=error_resets=0;
        if (!success && !invalid) {
            nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected.data())+0x68,2);
            nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected_status.data())+0x17e4,4);
        }
        nx::CPU c{}; c.x[0]=loader;
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); const auto sp=c.x[31];
        main_00329314(c);
        assert(owner==expected && status==expected_status);
        assert(fes==original_festival && vs==original_versus && co==original_coop);
        assert(transitions==1 && selected_state==(success ? 6u : invalid ? 11u : 0u));
        assert(resource_calls==unsigned(success) && error_resets==unsigned(!success && !invalid));
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp); ++callback_cases;
    }
    std::printf("PASS loader start: %u snapshots/reset-order cases; completion predicate; %u load-result cases\n",cases,callback_cases);
}
'''


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    source = (args.generated / 'code_055.cpp').read_text()
    bodies = []
    for name, digest in FUNCTIONS.items():
        body = re.search(r'^void main_' + name + r'\(.*?^}\n', source, re.M | re.S)[0]
        if hashlib.sha256(body.encode()).hexdigest() != digest:
            raise SystemExit('Generated body changed: main_' + name)
        bodies.append(body)
    conflict = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"
    ], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    declarations = '\n'.join('void main_' + name + '(nx::CPU&);' for name in FUNCTIONS)
    with tempfile.TemporaryDirectory(prefix='sp2-festival-loader-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, executable = Path(temp) / 'loader.cpp', Path(temp) / 'loader.exe'
        cpp.write_text(FIXTURE.replace('FUNCTION_BODIES', declarations + '\n' + '\n'.join(bodies)))
        subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                        '-I' + wsl(ROOT / 'v552/runtime/include'), wsl(cpp), '-o', wsl(executable)], check=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(executable)], env=env, check=True)
    print(json.dumps(dict(body_sha256=FUNCTIONS, synthetic_inputs=True, game_started=False,
                          real_resource_lifetime_verified=False, live_activation_verified=False)))


if __name__ == '__main__':
    main()
