"""Execute original Octoling creation orchestration; actor factory remains a boundary."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
FUNCTIONS = {
    '011A679C': ('code_364.cpp', 'a299106ae33aae87a16dc225cda6a0121986098f901961dbf722dce64392d1e5'),
    '011D20F4': ('code_368.cpp', 'bfdb65c87ce0f82457d05b1771567d0767e62ac1592d06b3cdb833bde4e6464c'),
}

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/cpu.h>
#define NXB NX_BASE
void main_011A679C(nx::CPU&);
void main_011D20F4(nx::CPU&);
static std::string expected_name;
static uint64_t expected_manager, expected_context, config_ptr;
static unsigned queries, formats, ensures;
static std::array<std::array<unsigned char,0xe60>,3> actors;
static uint64_t address(auto& value) { return reinterpret_cast<uint64_t>(value.data()); }
void main_009FDF00(nx::CPU& c) {
    // Actual actor allocation, registration and construction are not executed.
    assert(c.x[0]==expected_manager && c.x[2]==expected_context);
    assert(std::string(reinterpret_cast<const char*>(nx::ld<uint64_t>(c.x[1]+8)))==expected_name);
    assert(queries<actors.size());
    c.x[0]=address(actors[queries++]);
}
void main_0002CFC0(nx::CPU& c) {
    assert(c.x[0]==config_ptr+0x88);
    assert(!std::strcmp(reinterpret_cast<const char*>(nx::ld<uint64_t>(c.x[1]+8)),"Octa"));
    c.x[0]=expected_name=="Enm_RivalShooterOcta" ? 0 : uint32_t(-1);
}
static std::array<char,64> formatted;
void main_0001780C(nx::CPU& c) {
    assert(!std::strcmp(reinterpret_cast<const char*>(c.x[1]),"%sOcta"));
    assert(!std::strcmp(reinterpret_cast<const char*>(c.x[2]),"Enm_RivalRoller"));
    std::strcpy(formatted.data(),"Enm_RivalRollerOcta");
    nx::st<uint64_t>(c.x[0]+8,address(formatted));
    ++formats;
}
namespace nx {
void call(CPU& c,uint64_t target) {
    assert(target==NXB+0x100 && c.x[0]==config_ptr+0x88);
    ++ensures; // SafeString ensure boundary only.
}
}
BODIES
int main() {
    auto* image=VirtualAlloc(reinterpret_cast<void*>(NXB),0x2d1a000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(image==reinterpret_cast<void*>(NXB));
    std::strcpy(reinterpret_cast<char*>(NXB+0x2468713),"Enm_RivalShooterOcta");
    std::strcpy(reinterpret_cast<char*>(NXB+0x246870c),"%sOcta");
    std::strcpy(reinterpret_cast<char*>(NXB+0x2419c99),"Octa");
    std::array<unsigned char,0x590> owner{};
    std::array<unsigned char,0xa0> config{};
    std::array<unsigned char,0x100> stack{};
    std::array<uint64_t,3> entries{};
    std::array<uint64_t,4> vtable{};
    const auto owner_ptr=address(owner);
    config_ptr=address(config);
    expected_manager=0x12345678;
    expected_context=0x98765432;
    uint64_t manager_slot=expected_manager;
    nx::st<uint64_t>(NXB+0x2d19870,reinterpret_cast<uint64_t>(&manager_slot));
    nx::st<uint64_t>(NXB+0x2cfce28,0x123400);
    nx::st<uint64_t>(NXB+0x2cfcf80,NXB+0x1000); // Empty-string sentinel.
    vtable[3]=NXB+0x100;
    unsigned cases=0;
    for(unsigned name=0;name<3;++name)
    for(int count=-1;count<=3;++count)
    for(unsigned initial=0;initial<=unsigned(count<0 ? 0 : count);++initial) {
        owner.fill(0xa5); config.fill(0); entries.fill(0xfeedface);
        for(auto& actor:actors) actor.fill(0x5a);
        std::array<char,32> config_name{};
        if(name==1) std::strcpy(config_name.data(),"Enm_RivalShooterOcta");
        if(name==2) std::strcpy(config_name.data(),"Enm_RivalRoller");
        expected_name=name==2 ? "Enm_RivalRollerOcta" : "Enm_RivalShooterOcta";
        nx::st<uint64_t>(config_ptr+0x88,address(vtable));
        nx::st<uint64_t>(config_ptr+0x90,address(config_name));
        nx::st<uint64_t>(owner_ptr+0x4d0,config_ptr);
        nx::st<uint64_t>(owner_ptr+0x4b0,expected_context);
        nx::st<uint32_t>(owner_ptr+0x578,initial);
        nx::st<int32_t>(owner_ptr+0x57c,count);
        // Count is also the original collection's upper bound in this body.
        nx::st<uint64_t>(owner_ptr+0x580,address(entries));
        auto expected_owner=owner;
        auto expected_entries=entries;
        auto expected_actors=actors;
        unsigned final_count=initial;
        const unsigned requested=count>0 ? unsigned(count) : 0;
        for(unsigned i=0;i<requested;++i) {
            if(final_count<unsigned(count)) expected_entries[final_count++]=address(actors[i]);
            expected_actors[i][0xe50]=1;
            expected_actors[i][0xd68]=1;
        }
        std::memcpy(expected_owner.data()+0x578,&final_count,4);
        const auto config_before=config;
        const auto name_before=config_name;
        queries=formats=ensures=0;
        nx::CPU c{};
        for(unsigned i=19;i<31;++i) c.x[i]=0xabc000+i;
        c.x[31]=address(stack)+stack.size(); c.x[0]=owner_ptr;
        const auto before=c;
        main_011A679C(c);
        assert(queries==requested);
        assert(formats==unsigned(name==2) && ensures==unsigned(name==2));
        assert(owner==expected_owner && entries==expected_entries && actors==expected_actors);
        assert(config==config_before && config_name==name_before);
        assert(manager_slot==expected_manager);
        for(unsigned i=19;i<32;++i) assert(c.x[i]==before.x[i]);
        ++cases;
    }
    assert(cases==33);
    std::printf("PASS %u original Octoling creation/retention/flag cases; actor factory stubbed, no live spawning or AI proof\n",cases);
    assert(VirtualFree(image,0,MEM_RELEASE));
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    bodies = []
    for name, (filename, digest) in FUNCTIONS.items():
        source = (args.generated_main / filename).read_text()
        body = re.search(r'^void main_' + name + r'\(.*?^}\n', source, re.M | re.S)
        if not body or hashlib.sha256(body[0].encode()).hexdigest() != digest:
            raise SystemExit('Current Octoling body changed: ' + name)
        bodies.append(body[0])
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-spawn-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, exe = Path(temp) / 'spawn.cpp', Path(temp) / 'spawn.exe'
        cpp.write_text(FIXTURE.replace('BODIES', '\n'.join(bodies)))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {k:v for k,v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)
    print(json.dumps(dict(body_sha256={name:data[1] for name,data in FUNCTIONS.items()},
        actor_factory_executed=False, bots_implemented=False, game_started=False)))


if __name__ == '__main__':
    main()
