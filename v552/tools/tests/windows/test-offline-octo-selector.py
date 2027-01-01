"""Check explicit highlight requests through the original map event and availability code."""
import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
PINS = {
    '000ACDF0': ('013', '8caa9f70a9c61797dbe1777f4a4f609ed290868c881b691f19ec372e4fad32b3'),
    '012CE248': ('389', 'd809fae908a9b92637874180a95055a46aa54e927c7eb6f36edc698aed0a12c5'),
    '012D1120': ('389', '22b4129d655a7147ec9dc0d0c8a0782b754b56c790a0ccefc64bd9f95fcea005'),
}
FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/cpu.h>
#include <nx/offline_octo_selector.h>
#define NXB NX_BASE
void main_000ACDF0(nx::CPU&);
void main_012CE248(nx::CPU&);
void main_012D1120(nx::CPU&);
static bool unlocked[7];
static uint32_t currency=1;
static unsigned refreshes=0, edges=0;
static int old_index, new_index;
namespace nx {
void log(const char*,...) {}
void call(CPU& c,uint64_t target) { assert(target==NXB+0x100); c.x[0]=0xdead; }
}
void main_012C5138(nx::CPU& c) { assert(c.x[1]<7); c.x[0]=unlocked[c.x[1]]; }
void main_0030D4C0(nx::CPU& c) { c.x[0]=reinterpret_cast<uint64_t>(&currency); }
void main_012D13F8(nx::CPU& c) { ++edges; old_index=int(c.x[1]); new_index=int(c.x[2]); }
void main_012CE990(nx::CPU&) { ++refreshes; }
void main_012CB5B0(nx::CPU&) { assert(false); }
void main_012CB5BC(nx::CPU&) { assert(false); }
void main_00F20268(nx::CPU&) { assert(false); }
void main_0043DEF4(nx::CPU&) { assert(false); }
void main_0043E0AC(nx::CPU&) { assert(false); }
void main_00441E80(nx::CPU&) { assert(false); }
void main_019CDB14(nx::CPU&) { assert(false); }
void main_01997E40(nx::CPU&) { assert(false); }
void main_012C5674(nx::CPU&) { assert(false); }
struct OriginalUpdateReached {};
void main_0030DD44(nx::CPU&) { assert(false); }
void main_00F055D4(nx::CPU&) { throw OriginalUpdateReached{}; }
void main_0043DDA4(nx::CPU&) { assert(false); }
void main_0043DE30(nx::CPU&) { assert(false); }
void main_00441ED0(nx::CPU&) { assert(false); }
void main_00441F34(nx::CPU&) { assert(false); }
void main_012C55FC(nx::CPU&) { assert(false); }
void main_012D0B34(nx::CPU&) { assert(false); }
void main_019BA488(nx::CPU&) { assert(false); }
void main_019BA520(nx::CPU&) { assert(false); }
void main_019BA5DC(nx::CPU&) { assert(false); }
void main_019C7658(nx::CPU&) { assert(false); }
BODIES
HOOK_BODY
int main() {
    assert(VirtualAlloc(reinterpret_cast<void*>(NXB),0x2d00000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE)==reinterpret_cast<void*>(NXB));
    nx::st<uint64_t>(NXB+0x2cfcf80,NXB+0x200);
    nx::st<uint64_t>(NXB+0x318,NXB+0x100); // SafeString virtual ensure, explicit boundary.
    nx::st<uint64_t>(NXB+0x2cfce28,NXB+0x2f0);
    nx::st<int32_t>(NXB+0x24c784c,int32_t(0x12d122c-0x24c784c)); // Original select event 0.
    std::array<uint8_t,0x640> owner{};
    std::array<uint8_t,0x500> parent{};
    std::array<uint8_t,0x130> manager{};
    std::array<uint8_t,0x60> catalog{}, hash{}, bucket{};
    std::array<uint8_t,7*0x2f0> records{};
    std::array<int16_t,7> indices{0,1,2,3,4,5,6};
    std::array<uint64_t,7> entries{0x1234,0x5678,0x9abc,0xdef0,0x2345,0x6789,0xabcd};
    std::array<uint8_t,0x200> stack{};
    auto ptr=[](auto& value) {return reinterpret_cast<uint64_t>(value.data());};
    uint64_t manager_slot=ptr(manager);
    nx::st<uint64_t>(NXB+0x2cfd4c0,reinterpret_cast<uint64_t>(&manager_slot));
    nx::st<uint64_t>(ptr(manager)+0x118,ptr(catalog));
    nx::st<uint64_t>(ptr(catalog)+8,ptr(records));
    nx::st<uint32_t>(ptr(catalog)+0x10,7);
    nx::st<uint32_t>(ptr(catalog)+0x18,7);
    nx::st<uint64_t>(ptr(catalog)+0x38,ptr(hash));
    nx::st<uint32_t>(ptr(hash)+4,7);
    nx::st<uint32_t>(ptr(hash)+0x38,1);
    nx::st<uint64_t>(ptr(hash)+0x40,ptr(bucket));
    nx::st<uint32_t>(ptr(bucket),7);
    nx::st<uint64_t>(ptr(bucket)+8,ptr(indices));
    for(unsigned i=0;i<7;++i) {
        const auto record=ptr(records)+i*0x2f0;
        nx::st<uint32_t>(record,i);
        nx::st<uint64_t>(record+8,NXB+0x300);
        nx::st<uint64_t>(record+0x10,reinterpret_cast<uint64_t>(nx::kOfflineOctoArenas[i]));
    }
    nx::st<uint64_t>(ptr(owner)+8,ptr(parent));
    nx::st<uint32_t>(ptr(owner)+0x50,7);
    nx::st<uint64_t>(ptr(owner)+0x58,ptr(entries));
    nx::st<uint64_t>(ptr(owner)+0x40,0x8765); // Explicit original availability boundary.
    _putenv_s("NX_OFFLINE_OCTO","1");
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE","1");
    _putenv_s("RECOMPLAUNCHER_DATA","isolated-fixture");
    unsigned cases=0;
    auto& service=nx::offline_octo_selector_service();
    const auto update=[&](nx::CPU& c) {
        nx::offline_octo_selector_update(c,ptr(owner),main_000ACDF0,main_012CE248,main_012D1120);
    };
    for(unsigned state : {0u,2u,3u,4u,5u})
    for(unsigned visibility : {0u,1u})
    for(unsigned current : {0u,1u,0xffffffffu})
    for(unsigned mask=0;mask<4;++mask) {
        service.owner=0; service.pending=false;
        nx::st<uint32_t>(ptr(parent)+0x478,state);
        nx::st<uint32_t>(ptr(owner)+0x540,visibility);
        nx::st<uint32_t>(ptr(owner)+0x528,current);
        unlocked[0]=mask&1; unlocked[1]=mask&2;
        for(unsigned i=2;i<7;++i) unlocked[i]=false;
        nx::CPU c{};
        for(unsigned i=0;i<32;++i)c.x[i]=0xabcdef00+i;
        c.x[31]=ptr(stack)+stack.size();
        const auto cpu_before=c;
        auto expected=owner;
        const auto parent_before=parent;
        const auto records_before=records;
        const auto catalog_before=catalog;
        refreshes=edges=0;
        update(c); assert(!std::memcmp(&c,&cpu_before,sizeof c));
        const bool ready=(state>=2&&state<=4)&&!visibility;
        assert(nx::offline_octo_selector_request()==ready);
        assert(!nx::offline_octo_selector_request());
        int target=-1;
        if(ready)for(unsigned i=0;i<2;++i)if(unlocked[i]&&i!=current) {target=int(i);break;}
        update(c);
        if(target>=0)nx::st<uint32_t>(ptr(expected)+0x528,uint32_t(target));
        assert(owner==expected && parent==parent_before && records==records_before && catalog==catalog_before);
        assert(!std::memcmp(&c,&cpu_before,sizeof c));
        assert(refreshes==unsigned(target>=0) && edges==refreshes);
        if(target>=0)assert(old_index==int(current)&&new_index==target);
        update(c); assert(refreshes==unsigned(target>=0)); // Request consumed exactly once.
        ++cases;
    }
    // Multi-arena cycling checks across all 7 catalog entries.
    nx::st<uint32_t>(ptr(parent)+0x478,2);
    nx::st<uint32_t>(ptr(owner)+0x540,0);
    {
        nx::CPU cycle_cpu{};
        for(unsigned i=0;i<32;++i) cycle_cpu.x[i]=0x12340000+i;
        cycle_cpu.x[31]=ptr(stack)+stack.size();
        const auto cpu_before=cycle_cpu;
        // 1. All 7 unlocked: 0,1,2,3,4,5,6,0
        for(unsigned i=0;i<7;++i) unlocked[i]=true;
        service.owner=0; service.pending=false;
        nx::st<uint32_t>(ptr(owner)+0x528,0xffffffffu);
        update(cycle_cpu);
        const unsigned full_seq[]{0,1,2,3,4,5,6,0};
        unsigned prev_idx=0xffffffffu;
        for(unsigned expected_idx : full_seq) {
            refreshes=edges=0;
            assert(nx::offline_octo_selector_request());
            update(cycle_cpu);
            assert(refreshes==1 && edges==1);
            assert(old_index==int(prev_idx) && new_index==int(expected_idx));
            assert(nx::ld<uint32_t>(ptr(owner)+0x528)==expected_idx);
            assert(!std::memcmp(&cycle_cpu,&cpu_before,sizeof cycle_cpu));
            prev_idx=expected_idx;
        }
        // 2. Partial unlock subset {1,3,6}: 1,3,6,1
        for(unsigned i=0;i<7;++i) unlocked[i]=(i==1||i==3||i==6);
        nx::st<uint32_t>(ptr(owner)+0x528,0xffffffffu);
        const unsigned sub_seq[]{1,3,6,1};
        prev_idx=0xffffffffu;
        for(unsigned expected_idx : sub_seq) {
            refreshes=edges=0;
            assert(nx::offline_octo_selector_request());
            update(cycle_cpu);
            assert(refreshes==1 && edges==1);
            assert(old_index==int(prev_idx) && new_index==int(expected_idx));
            assert(nx::ld<uint32_t>(ptr(owner)+0x528)==expected_idx);
            prev_idx=expected_idx;
        }
        // 3. Single unlocked non-zero arena {3}: first selects 3, second is no-op.
        for(unsigned i=0;i<7;++i) unlocked[i]=(i==3);
        nx::st<uint32_t>(ptr(owner)+0x528,0xffffffffu);
        refreshes=edges=0;
        assert(nx::offline_octo_selector_request());
        update(cycle_cpu);
        assert(refreshes==1 && edges==1 && new_index==3 && nx::ld<uint32_t>(ptr(owner)+0x528)==3);
        refreshes=edges=0;
        assert(nx::offline_octo_selector_request());
        update(cycle_cpu);
        assert(refreshes==0 && edges==0 && nx::ld<uint32_t>(ptr(owner)+0x528)==3);
        // Restore 2-arena unlock state for existing tests below.
        unlocked[0]=true; unlocked[1]=true;
        for(unsigned i=2;i<7;++i) unlocked[i]=false;
    }
    nx::st<uint32_t>(ptr(parent)+0x478,4);
    nx::st<uint32_t>(ptr(owner)+0x540,0);
    nx::CPU c{}; c.x[31]=ptr(stack)+stack.size();
    update(c);
    service.updated-=std::chrono::seconds(1);
    assert(!nx::offline_octo_selector_request());
    // An unrelated hidden map must not erase the active owner's heartbeat/request.
    std::array<uint8_t,0x640> other{};
    update(c);
    assert(nx::offline_octo_selector_request());
    nx::offline_octo_selector_update(c,ptr(other),main_000ACDF0,main_012CE248,main_012D1120);
    assert(service.owner==ptr(owner) && service.pending);
    update(c);
    assert(!service.pending);
    // A stale posted request cannot execute when the map resumes updating.
    assert(nx::offline_octo_selector_request());
    service.updated-=std::chrono::seconds(1);
    const auto stale_owner=owner;
    update(c);
    assert(owner==stale_owner && !service.pending);
    // Exercise the actual patched input-update body, stopping at its first
    // original external call. This proves hook placement, not UI effects.
    std::array<uint8_t,0x70> player_manager{};
    std::array<uint8_t,0x18> holder{};
    std::array<uint8_t,0x1440> player{};
    uint64_t player_slot=ptr(player_manager);
    nx::st<uint64_t>(NXB+0x2cfd488,reinterpret_cast<uint64_t>(&player_slot));
    nx::st<uint64_t>(ptr(player_manager)+0x58,ptr(holder));
    nx::st<uint64_t>(ptr(holder)+0x10,ptr(player));
    for(unsigned frame=0;frame<4;++frame) {
        service.updated-=std::chrono::seconds(1);
        c={}; c.x[0]=ptr(owner); c.x[31]=ptr(stack)+stack.size();
        try { main_012D0BE8(c); assert(false); }
        catch(const OriginalUpdateReached&) {}
        assert(nx::offline_octo_selector_request());
        // Test no action through an unrelated ready instance either.
        nx::st<uint64_t>(ptr(other)+8,ptr(parent));
        nx::st<uint32_t>(ptr(other)+0x50,2);
        nx::st<uint64_t>(ptr(other)+0x58,ptr(entries));
        nx::offline_octo_selector_update(c,ptr(other),main_000ACDF0,main_012CE248,main_012D1120);
        assert(service.owner==ptr(owner) && service.pending);
        c={}; c.x[31]=ptr(stack)+stack.size(); update(c);
        assert(!service.pending);
    }
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE","0");
    const auto before=c; const auto owner_before=owner;
    assert(!nx::offline_octo_selector_request()); update(c);
    assert(owner==owner_before&&!std::memcmp(&c,&before,sizeof c));
    assert(cases==120);
    std::printf("PASS %u original lookup/availability/select-event cases, patched input-update heartbeat, competing owners and stale requests; no scene launch\n",cases);
    assert(VirtualFree(reinterpret_cast<void*>(NXB),0,MEM_RELEASE));
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    source = (args.generated_main / 'code_389.cpp').read_text()
    spec = importlib.util.spec_from_file_location('selector_patch', ROOT / 'v552/patch_offline_octo_selector.py')
    patch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patch)
    patched = patch.patch_text(source)
    assert patch.FUNCTION == '012D0BE8'
    original_bodies={name:body for body,name in re.findall(r'^(void main_([0-9A-F]{8})\(.*?^}\n)',source,re.M|re.S)}
    patched_bodies={name:body for body,name in re.findall(r'^(void main_([0-9A-F]{8})\(.*?^}\n)',patched,re.M|re.S)}
    assert {name for name in original_bodies if original_bodies[name]!=patched_bodies[name]}=={'012D0BE8'}
    assert original_bodies['012D0F38']==patched_bodies['012D0F38']
    assert patch.patch_text(patched) == patched
    assert patched.replace(patch.INCLUDE, '').replace(patch.ADAPTER, '') == source
    for invalid in [patched.replace(patch.ADAPTER, ''), patched.replace(patch.ADAPTER, patch.ADAPTER*2),
                    patched.replace('offline-octo-selector', 'modified-selector')]:
        try:
            patch.patch_text(invalid)
        except ValueError:
            pass
        else:
            raise AssertionError('Modified selector patch accepted')
    bodies = []
    for name, (number, digest) in PINS.items():
        text = (args.generated_main / f'code_{number}.cpp').read_text()
        body = re.search(r'^void main_' + name + r'\(.*?^}\n', text, re.M | re.S)
        assert body and hashlib.sha256(body[0].encode()).hexdigest() == digest, name
        bodies.append(body[0])
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-selector-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, exe = Path(temp) / 'selector.cpp', Path(temp) / 'selector.exe'
        cpp.write_text(FIXTURE.replace('BODIES', '\n'.join(bodies)).replace('HOOK_BODY',patched_bodies[patch.FUNCTION]))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I'+wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {k:v for k,v in os.environ.items() if not k.startswith('NX_') and k!='RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)


if __name__ == '__main__':
    main()
