"""Check the current game's original local slot population, not actor creation or AI."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
BODY_SHA256 = 'a92714d6c640c242b5b0d7de228021d870c361f790a6e79cc62733a590561a66'

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/cpu.h>
#define NXB NX_BASE
void main_001B30FC(nx::CPU&);
static bool predicate;
static int setting;
static uint8_t config_value;
static unsigned config_queries;
static uint64_t slots_base;
static unsigned initial_flag;
static std::vector<unsigned> initialized;
void main_019F2914(nx::CPU& c) { c.x[0]=predicate; }
void main_0170C38C(nx::CPU& c) {
    assert(c.x[2]==1);
    const auto name=nx::ld<uint64_t>(c.x[1]+8);
    assert(!std::strcmp(reinterpret_cast<const char*>(name),"EnableMaxPlayerTest"));
    ++config_queries;
    c.x[0]=setting<0 ? 0 : reinterpret_cast<uint64_t>(&config_value);
}
void main_001B2764(nx::CPU& c) {
    // Explicit initializer boundary: this does not execute the real loadout code.
    const auto delta=c.x[0]-slots_base;
    assert(delta%0x200==0 && delta/0x200<10);
    const unsigned index=unsigned(delta/0x200);
    assert(c.x[1]==initial_flag && c.x[2]==1 && c.x[3]==0);
    assert(nx::ld<uint8_t>(c.x[0]+0x14)==0);
    initialized.push_back(index);
    nx::st<uint8_t>(c.x[0]+0x14,1);
    nx::st<uint32_t>(c.x[0]+0x38,0x77);
    nx::st<uint32_t>(c.x[0]+0x100,0xabc000+index);
}
void main_0008424C(nx::CPU&) { assert(false); }
void main_00085424(nx::CPU&) { assert(false); }
void main_000E256C(nx::CPU&) { assert(false); }
void main_000E25D8(nx::CPU&) { assert(false); }
void main_0016A80C(nx::CPU&) { assert(false); }
void main_0170C084(nx::CPU&) { assert(false); }
namespace nx { void call(CPU&,uint64_t) { assert(false); } }
BODY
int main() {
    auto* image=VirtualAlloc(reinterpret_cast<void*>(NXB),0x2cff000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(image==reinterpret_cast<void*>(NXB));
    // The original relative branch table, limited to the two tested modes.
    nx::st<int32_t>(NXB+0x24be54c,int32_t(0x1b32e4-0x24be54c));
    nx::st<int32_t>(NXB+0x24be550,int32_t(0x1b33ac-0x24be54c));
    std::array<unsigned char,0x800> status{};
    std::array<uint64_t,11> table{};
    std::array<std::array<unsigned char,0x200>,10> slots{};
    std::array<unsigned char,0x100> stack{};
    std::array<unsigned char,0x230> product{};
    std::array<unsigned char,0x50> manager{};
    std::array<unsigned char,0x20> child{};
    std::array<unsigned char,0x30> source{};
    const auto address=[](auto& value){ return reinterpret_cast<uint64_t>(value.data()); };
    const auto status_ptr=address(status), table_ptr=address(table);
    const auto product_ptr=address(product), manager_ptr=address(manager);
    uint64_t status_slot=status_ptr, product_slot=product_ptr, manager_slot=manager_ptr;
    nx::st<uint64_t>(NXB+0x2cfcf88,reinterpret_cast<uint64_t>(&status_slot));
    nx::st<uint64_t>(NXB+0x2cfe320,reinterpret_cast<uint64_t>(&product_slot));
    nx::st<uint64_t>(NXB+0x2cfe2c0,reinterpret_cast<uint64_t>(&product_slot));
    nx::st<uint64_t>(NXB+0x2cfd488,reinterpret_cast<uint64_t>(&manager_slot));
    nx::st<uint64_t>(status_ptr+0x38,table_ptr);
    nx::st<uint64_t>(manager_ptr+0x48,address(child));
    nx::st<uint64_t>(address(child)+0x10,address(source));
    nx::st<uint32_t>(address(source)+0x24,0x12345678);
    std::strcpy(reinterpret_cast<char*>(NXB+0x2422d2d),"EnableMaxPlayerTest");
    slots_base=address(slots[0]);
    for(unsigned i=0;i<10;++i) table[i+1]=address(slots[i]);
    unsigned cases=0;
    for(unsigned mode=0;mode<2;++mode)
    for(setting=-1;setting<=1;++setting)
    for(unsigned skip=0;skip<2;++skip)
    for(unsigned special=0;special<2;++special)
    for(unsigned pattern=0;pattern<4;++pattern)
    for(unsigned first_team=0;first_team<2;++first_team) {
        predicate=skip; config_value=setting>0; config_queries=0; initialized.clear();
        nx::st<uint32_t>(status_ptr+0x738,special ? 3 : 0);
        for(unsigned i=0;i<10;++i) {
            slots[i].fill(0xa5);
            const bool enabled=pattern==1 || (pattern==2 && i%2==0) || (pattern==3 && i==0);
            nx::st<uint8_t>(table[i+1]+0x14,enabled);
            nx::st<uint32_t>(table[i+1]+0x38,i ? 0x90+i : first_team);
        }
        auto expected=slots;
        std::vector<unsigned> expected_init;
        const bool blocked=skip || (mode==1 && special);
        initial_flag=mode==0 && slots[0][0x14] && first_team==1;
        if(!blocked) {
            const unsigned count=mode==0 ? (setting>0 ? 8 : 6) : (setting>0 ? 5 : 2);
            for(unsigned i=0;i<count;++i) {
                if(!slots[i][0x14]) {
                    expected_init.push_back(i);
                    expected[i][0x14]=1;
                    const uint32_t team=mode==0 ? 0x77 : (i+1<count ? 0 : 2);
                    std::memcpy(expected[i].data()+0x38,&team,4);
                    const uint32_t marker=0xabc000+i;
                    std::memcpy(expected[i].data()+0x100,&marker,4);
                }
                if(mode==0) {
                    const uint32_t value=0x12345678;
                    std::memcpy(expected[i].data()+0x174,&value,4);
                }
            }
        }
        const auto status_before=status;
        const auto product_before=product;
        const auto manager_before=manager;
        const auto child_before=child;
        const auto source_before=source;
        const auto table_before=table;
        nx::CPU c{};
        for(unsigned i=19;i<31;++i) c.x[i]=0x123400+i;
        c.x[31]=address(stack)+stack.size();
        c.x[0]=table_ptr; c.x[1]=mode; c.x[2]=0x55;
        const auto before=c;
        main_001B30FC(c);
        assert(slots==expected && initialized==expected_init);
        assert(config_queries==unsigned(!blocked));
        assert(status==status_before && product==product_before && table==table_before);
        assert(manager==manager_before && child==child_before && source==source_before);
        for(unsigned i=19;i<32;++i) assert(c.x[i]==before.x[i]);
        ++cases;
    }
    assert(cases==192);
    std::printf("PASS %u original local slot cases; initializer stubbed, actors/AI/match start unverified\n",cases);
    assert(VirtualFree(image,0,MEM_RELEASE));
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    source = (args.generated_main / 'code_035.cpp').read_text()
    body = re.search(r'^void main_001B30FC\(.*?^}\n', source, re.M | re.S)
    if not body or hashlib.sha256(body[0].encode()).hexdigest() != BODY_SHA256:
        raise SystemExit('Current slot population body changed')
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-offline-slots-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, exe = Path(temp) / 'slots.cpp', Path(temp) / 'slots.exe'
        cpp.write_text(FIXTURE.replace('BODY', body[0]))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I'+wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {k:v for k,v in os.environ.items() if not k.startswith('NX_') and k!='RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)
    print(json.dumps(dict(body_sha256=BODY_SHA256, game_started=False,
                          real_slot_initializer=False, actors_verified=False, bots_implemented=False)))


if __name__ == '__main__':
    main()
