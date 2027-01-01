"""Execute the original plaza object-layer filter; no game, GPU or save access.

BYAML string access, enum lookup, player/catalog lookup and schedule queries are
explicit stand-ins. The original filter, day decoder and initializer execute unchanged.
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
FUNCTIONS = {
    '00165294': 'd2c5159e775e61d8f0487e594c19337c748c7cbcde45486506de9ef92bb4278f',
    '00166B84': '44e2612c29238c0be5fd31e2cf9630df50641bc0406c68b29010008396e02298',
    '00A40AA4': 'cfed3a8e56802978c0e7539ba137e77c7d24ecb70560579c48b02f5e06ed4f02',
    '0032420C': 'dcf16277924a5180a2025437e3b4e8b4e71e787d9f3884e32c08048c3a740d89',
    '00324204': '63b1672af97668a6875b2bb93775e43b8ec05cddbd5da2b5e6e0b6900cc7e9e0',
}
FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <nx/local_festival.h>
#include <nx/festival_delivery_trace.h>
static std::array<unsigned char,0x2cff000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
void main_00165294(nx::CPU&);
void main_00166B84(nx::CPU&);
void main_00A40AA4(nx::CPU&);
static const std::array<const char*,25> layers = {
    "Cmn","Pnt","Vgl","Var","Vlf","Vcl","Day","Night",
    "CoopGraph_0","CoopGraph_1","CoopGraph_2","CoopGraph_3","CoopGraph_4",
    "CoopWater_0","CoopWater_1","CoopWater_2","Msn_0","Msn_1","Msn_2",
    "Msn_3","Msn_4","Msn_5","Plz_DayNormal","Plz_DayBeforeFest","Tmp"};
static const std::array<const char*,4> days = {"cNone","cDay","cSunset","cNight"};
static const std::array<const char*,6> variants = {"cNone","cPnt","cVgl","cVar","cVlf","cVcl"};
static const char* input_layer;
static uint64_t player;
static bool blocked, upcoming, active;
static uint64_t stage, catalog, map_name;
static unsigned map_mode, catalog_calls, mode_calls, blocked_calls, active_calls;
static bool local_enabled;
namespace nx {
bool local_festival_enabled() { return local_enabled; }
void log(const char*, ...) {}
}
void main_0032420C(nx::CPU&);
void main_00324204(nx::CPU&);
void main_0007E418(nx::CPU& c) {
    assert(c.x[0]==catalog && c.x[1]==map_name && c.x[2]==0 && c.x[3]==0);
    ++catalog_calls; c.x[0]=stage;
}
void main_0016A80C(nx::CPU& c) {
    assert(c.x[0]==map_name); ++mode_calls; c.x[0]=uint64_t(map_mode)<<32;
}
void main_019E45AC(nx::CPU& c) {
    if (input_layer) nx::st<uint64_t>(c.x[1], reinterpret_cast<uint64_t>(input_layer));
    c.x[0] = input_layer != nullptr;
}
void main_00166DFC(nx::CPU& c) { c.x[0] = reinterpret_cast<uint64_t>(layers.at(c.x[0])); }
void main_00166FA8(nx::CPU& c) { c.x[0] = reinterpret_cast<uint64_t>(days.at(c.x[0])); }
void main_001667FC(nx::CPU& c) {
    const auto name = reinterpret_cast<const char*>(nx::ld<uint64_t>(c.x[1]+8));
    for (unsigned i=0;i<variants.size();++i) if (!std::strcmp(name,variants[i])) {
        nx::st<uint32_t>(c.x[0],i-1); c.x[0]=1; return;
    }
    c.x[0]=0;
}
void main_01723AD0(nx::CPU& c) {
    const auto buffer=nx::ld<uint64_t>(c.x[0]+8);
    const auto capacity=nx::ld<uint32_t>(c.x[0]+0x10);
    assert(buffer && capacity); nx::st<uint8_t>(buffer+capacity-1,0);
}
void main_019F4090(nx::CPU& c) { c.x[0]=player; }
void main_0032B238(nx::CPU& c) { ++blocked_calls; c.x[0]=blocked; }
void main_0032AD80(nx::CPU& c) { assert(c.x[0]==1); c.x[0]=upcoming; }
void main_0032A778(nx::CPU& c) { ++active_calls; c.x[0]=active; }
void main_01B06B90(nx::CPU& c) {
    std::memcpy(reinterpret_cast<void*>(c.x[0]),reinterpret_cast<void*>(c.x[1]),c.x[2]);
}
namespace nx {
void call(CPU&, uint64_t target) { assert(target==0xfeed); }
}
BODIES
int main() {
    std::array<uint8_t,0x1440> status{};
    std::array<uint8_t,0x300> player_storage{};
    std::array<uint8_t,0x520> day_storage{};
    std::array<uint8_t,0x400> stack{};
    std::array<uint64_t,8> vtable{}; vtable[5]=0xfeed;
    uint64_t status_pointer=reinterpret_cast<uint64_t>(status.data());
    const auto player_base=reinterpret_cast<uint64_t>(player_storage.data());
    const auto day_base=reinterpret_cast<uint64_t>(day_storage.data());
    nx::st<uint64_t>(NXB+0x2cfcf88,reinterpret_cast<uint64_t>(&status_pointer));
    nx::st<uint64_t>(NXB+0x2cfce28,reinterpret_cast<uint64_t>(vtable.data()));
    nx::st<uint64_t>(NXB+0x2cfd300,reinterpret_cast<uint64_t>(vtable.data()));
    nx::st<uint64_t>(NXB+0x2cfd3a8,reinterpret_cast<uint64_t>(vtable.data()));
    nx::st<uint64_t>(NXB+0x2cfcf80,reinterpret_cast<uint64_t>(""));
    unsigned cases=0;
    for (unsigned layer=0;layer<27;++layer) for (unsigned presence=0;presence<3;++presence)
    for (int day=-1;day<3;++day) for (unsigned variant=0;variant<6;++variant)
    for (unsigned state : {0u,9u}) for (unsigned flags=0;flags<8;++flags) {
        input_layer=layer<25?layers[layer]:layer==25?"UnknownLayer":nullptr;
        player=presence?player_base:0;
        nx::st<uint64_t>(player_base+0x2f0,presence==2?day_base:0);
        nx::st<uint32_t>(day_base+0xa8,day);
        nx::st<uint32_t>(status_pointer+0x3cc,variant);
        nx::st<uint32_t>(status_pointer+0x1428,state);
        nx::st<uint32_t>(status_pointer+0x143c,18);
        blocked=flags&1; upcoming=flags&2; active=flags&4;
        bool expected=true;
        if (layer==24) expected=false;
        else if (layer>=1 && layer<=5) expected=variant==layer-1;
        else if ((layer==6 || layer==7) && presence==2) expected=day==(layer==6?0:2);
        else if (layer>=16 && layer<=21) expected=layer==18;
        else if (layer==22) expected=state!=9 && (blocked || (!upcoming && !active));
        else if (layer==23) expected=state!=9 && !blocked && upcoming && !active;
        const auto status_before=status;
        const auto player_before=player_storage;
        const auto day_before=day_storage;
        nx::CPU c{};
        for (unsigned i=19;i<=30;++i) c.x[i]=0xabc000+i;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data()+stack.size());
        c.x[0]=0; c.x[1]=0x1234; const auto saved=c;
        main_00165294(c);
        assert(c.x[0]==expected);
        for (unsigned i=19;i<=31;++i) assert(c.x[i]==saved.x[i]);
        assert(status==status_before && player_storage==player_before && day_storage==day_before);
        ++cases;
    }
    std::printf("PASS: original layer filter/day decoder, %u cases; no activation or scene construction proof\n",cases);
    std::array<uint8_t,0x200> stage_storage{};
    std::array<uint8_t,0x30> catalog_storage{};
    std::array<uint8_t,0x230> product_storage{};
    uint64_t catalog_pointer=reinterpret_cast<uint64_t>(catalog_storage.data());
    uint64_t product_pointer=reinterpret_cast<uint64_t>(product_storage.data());
    stage=reinterpret_cast<uint64_t>(stage_storage.data());
    catalog=0xcafe; map_name=status_pointer+0x48;
    nx::st<uint64_t>(catalog_pointer+0x28,catalog);
    nx::st<uint64_t>(NXB+0x2cfd4c0,reinterpret_cast<uint64_t>(&catalog_pointer));
    nx::st<uint64_t>(NXB+0x2cfe320,reinterpret_cast<uint64_t>(&product_pointer));
    player=player_base;
    nx::st<uint64_t>(player_base+0x2f0,day_base);
    unsigned initialization_cases=0;
    for (int initial=-1;initial<3;++initial) for (map_mode=0;map_mode<3;++map_mode)
    for (unsigned flags=0;flags<64;++flags) for (int override_day=-1;override_day<3;++override_day)
    for (unsigned stage_flag=0;stage_flag<2;++stage_flag) {
        blocked=flags&1; active=flags&2; upcoming=false;
        const unsigned state=flags&4?9:0;
        const bool event=flags&8, product=flags&16, versus=flags&32;
        status.fill(0xa5); day_storage.fill(0x6b); stage_storage.fill(0x3c);
        nx::st<uint32_t>(day_base+0xa8,initial);
        nx::st<uint32_t>(status_pointer+0x1428,state);
        nx::st<uint8_t>(status_pointer+0x1400,event);
        nx::st<uint32_t>(status_pointer+0x3c8,versus?2:0);
        nx::st<uint8_t>(product_pointer+0x229,product);
        nx::st<uint32_t>(stage+0xc8,override_day);
        nx::st<uint8_t>(stage+0x1f8,stage_flag);
        int expected=map_mode==1?1:initial;
        if ((!blocked && active) || state==9 || (map_mode==0 && (event || (product && versus)))) expected=2;
        if (override_day!=-1) expected=override_day;
        auto expected_owner=day_storage;
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected_owner.data()+0xa8),expected);
        expected_owner[0x518]=stage_flag;
        const auto status_before=status;
        const auto stage_before=stage_storage;
        const auto product_before=product_storage;
        const auto player_before=player_storage;
        const auto catalog_before=catalog_storage;
        nx::CPU c{};
        for (unsigned i=19;i<=30;++i) c.x[i]=0xdef000+i;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data()+stack.size());
        c.x[0]=day_base; const auto saved=c;
        catalog_calls=mode_calls=blocked_calls=active_calls=0;
        main_00A40AA4(c);
        assert(day_storage==expected_owner && status==status_before && stage_storage==stage_before);
        assert(product_storage==product_before && player_storage==player_before && catalog_storage==catalog_before);
        assert(catalog_calls==1 && mode_calls==1 && blocked_calls==1 && active_calls==unsigned(!blocked));
        for (unsigned i=19;i<=31;++i) assert(c.x[i]==saved.x[i]);
        // The resulting day must reach the original object filter through its player child.
        for (const auto layer : {6u,7u}) {
            input_layer=layers[layer]; c.x[0]=0; c.x[1]=0x1234;
            main_00165294(c);
            assert(c.x[0]==uint64_t(expected==(layer==6?0:2)));
            assert(day_storage==expected_owner && status==status_before);
            for (unsigned i=19;i<=31;++i) assert(c.x[i]==saved.x[i]);
        }
        ++initialization_cases;
    }
    assert(initialization_cases==6144);
    std::printf("PASS: original day initializer, %u cases plus Day/Night filter checks; stage override preserved, no live initialization-order proof\n",initialization_cases);
    if (ADAPTED) {
        std::array<uint8_t,0x40> manager{};
        std::array<uint8_t,0x2d70> festival{};
        uint64_t manager_pointer=reinterpret_cast<uint64_t>(manager.data());
        const auto festival_base=reinterpret_cast<uint64_t>(festival.data());
        const char* map_names[]={nullptr,"Fld_Plaza00_Plz","Fld_Other"};
        unsigned local_cases=0;
        local_enabled=true; map_mode=0;
        status.fill(0); product_storage.fill(0);
        for (const auto name:map_names) for (unsigned presence=0;presence<3;++presence)
        for (unsigned valid=0;valid<2;++valid) for (unsigned phase:{0u,1u,2u,0xffffffffu})
        for (int override_day=-1;override_day<3;++override_day) for(unsigned flags=0;flags<4;++flags) {
            blocked=flags&1; active=flags&2;
            nx::st<uint64_t>(status_pointer+0x50,reinterpret_cast<uint64_t>(name));
            nx::st<uint64_t>(NXB+0x2cfd5e8,presence?reinterpret_cast<uint64_t>(&manager_pointer):0);
            nx::st<uint64_t>(manager_pointer+0x38,presence==2?festival_base:0);
            nx::st<uint8_t>(festival_base+0x2d64,valid);
            nx::st<uint32_t>(festival_base+0x2d60,phase);
            nx::st<uint32_t>(stage+0xc8,override_day);
            nx::st<uint8_t>(stage+0x1f8,1);
            day_storage.fill(0x6b); nx::st<uint32_t>(day_base+0xa8,0);
            auto expected_owner=day_storage;
            const bool local_active=name && !std::strcmp(name,"Fld_Plaza00_Plz") && presence==2 && valid && phase==2;
            int expected=!blocked && (active || local_active)?2:0;
            if (override_day!=-1) expected=override_day;
            nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected_owner.data()+0xa8),expected);
            expected_owner[0x518]=1;
            const auto festival_before=festival; const auto manager_before=manager;
            const auto status_before=status; const auto stage_before=stage_storage;
            nx::CPU c{}; for(unsigned i=19;i<=30;++i)c.x[i]=0x789000+i;
            c.x[31]=reinterpret_cast<uint64_t>(stack.data()+stack.size());c.x[0]=day_base;
            const auto saved=c;
            main_00A40AA4(c);
            assert(day_storage==expected_owner && festival==festival_before && manager==manager_before);
            assert(status==status_before && stage_storage==stage_before);
            for(unsigned i=19;i<=31;++i)assert(c.x[i]==saved.x[i]);
            input_layer="Night"; c.x[1]=0x1234; main_00165294(c);
            assert(c.x[0]==uint64_t(expected==2));
            ++local_cases;
        }
        assert(local_cases==1152);
        std::printf("PASS: local plaza day adapter, %u cases; original stage override and Night object filter retained\n",local_cases);
    }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    sources = {name:(args.generated_main / name).read_text() for name in ('code_029.cpp','code_208.cpp','code_055.cpp')}
    spec = importlib.util.spec_from_file_location('local_day', ROOT / 'v552/patch_local_festival_day.py')
    patch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patch)
    original = sources['code_208.cpp']
    adapted = patch.patch_text(original)
    assert patch.patch_text(adapted) == adapted
    assert adapted.replace(patch.INCLUDE, '').replace(patch.ADAPTER, '') == original
    for malformed in (adapted.replace(patch.ADAPTER, '', 1), adapted.replace(patch.ADAPTER, patch.ADAPTER*2, 1),
                      original.replace('void main_00A40AA4(', 'void changed_00A40AA4(', 1)):
        try:
            patch.patch_text(malformed)
        except ValueError:
            pass
        else:
            raise AssertionError('Modified/partial day patch accepted')
    bodies = []
    for name, digest in FUNCTIONS.items():
        source = sources['code_208.cpp' if name=='00A40AA4' else 'code_055.cpp' if name.startswith('0032') else 'code_029.cpp']
        body = re.search(r'^void main_' + name + r'\(.*?^}\n', source, re.M | re.S)
        if not body or hashlib.sha256(body[0].encode()).hexdigest() != digest:
            raise SystemExit('Generated body changed: ' + name)
        bodies.append(body[0])
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-plaza-layers-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, executable = Path(temp) / 'layers.cpp', Path(temp) / 'layers.exe'
        env = {k:v for k,v in os.environ.items() if not k.startswith('NX_') and k!='RECOMPLAUNCHER_DATA'}
        for enabled in (False, True):
            selected = [body.replace(patch.ANCHOR, patch.ANCHOR + patch.ADAPTER, 1)
                        if enabled and body.startswith('void main_00A40AA4(') else body for body in bodies]
            cpp.write_text(FIXTURE.replace('BODIES', '\n'.join(selected)).replace('ADAPTED', 'true' if enabled else 'false'))
            result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', '-I'+wsl(ROOT / 'v552/runtime/include'),
                wsl(cpp), '-o', wsl(executable)], text=True, capture_output=True)
            if result.returncode:
                raise SystemExit(result.stdout + result.stderr)
            subprocess.run([str(executable)], env=env, check=True)
    print(json.dumps(dict(function_sha256=FUNCTIONS, synthetic_boundaries=True,
                         game_started=False, scene_construction_verified=False)))


if __name__ == '__main__':
    main()
