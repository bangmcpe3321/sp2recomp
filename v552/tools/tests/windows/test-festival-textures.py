"""Check pinned festival textures with unchanged game lookup and SDK relocation."""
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
    'main': {
        'code_468.cpp': {
            '016A8F10': '4b374b7b5c333b7a3b15b98f868df33f07141cbde7b6bb8420745962b93c2fa4',
            '016A8F2C': '5ca40485b5a50f1a18e66f6977ee7286215b279066c85f2de3100554b46264e8',
        },
        'code_483.cpp': {
            '01752F98': 'd30a3a1970cfdad9d40259b679818bc6281938022f04fe07a57fa3b4f84797d7',
            '017532A4': '24747cb67263631080fc8e82477cd4758488aab4dd0c932553ebef15293325b0',
            '017533DC': '4e9ab74af78362402dc7132b385daf5c28235982fa40ee9e1a8f34a1351e095a',
            '0175354C': 'b45fb867f7622f7a412de59cdb3d77a3e4654993f7314432eb003a607710e055',
        },
        'code_550.cpp': {'01A80854': '0a112e6325d2bf051a70266be81d97e4351837927bed880a14c6753e36f73f3b'},
        'code_055.cpp': {
            '00326E60': '2b37e614f9974bc8b2f9cc85a52eeeb5d0d7f192ce53e3bd8ec0539cbd42119d',
            '003270E8': '9e5167c4c6824d329dfdcddf120d0c3900fd737f1ec921fa909df7661b56b9f4',
        },
        'code_539.cpp': {
            '019EF9B4': 'c821bdc85d1ec47d75e4a3225753ba33b65665dd18e4ec4ee4435b6ab58ff9fb',
            '019EFA38': '3d4e173c1b756eb2be1e97816ef62ff4865418cc2819af726985896a9ca9fc63',
        },
    },
    'sdk': {'code_004.cpp': {
        '0003A1F0': '93604d0b0e9d50e0db8f6eabac6ea14925e64c30a0ac13a951aab98ac3699678',
        '0003A3C8': '3ddf3eceb4b99e328714f3a32be8c2e5abe30b0b26c561604465c2cb15ef1b55',
        '0003A628': 'eb02d8a9040593904ae89b2a53bec63c8875945672e698a33297761a8d12953c',
        '0003A2D8': '1075957ea0c3cf1a3076b311c69adefe5a306c056f6690ed20158b7f3178a3bf',
        '0003A2B8': '1336024d18e23cc0083dbe83db68d82556c251352d642f265c4099ef2ed3323c',
    }},
}
FILES = {
    'HapTexture.bfres': '202eebae2448eda85cc4bb226a10877e700302568e64c76f4098922673cc13c4',
    'PanelTexture.bfres': 'c7c0d59398df625a4d2d7ee27f05d10bd8b557565e68aa1b50ccc72d2d863cd0',
    'IconTexture.bfres': '320d6d655d104a5d3497a56fee4ef8b24f899f02b9d6283b35371f17a1d393b7',
}
FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
static std::array<unsigned char,0x24c0000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
DECLARATIONS
void main_01B081A0(nx::CPU& c) { sdk_0003A1F0(c); }
void main_01B081B0(nx::CPU& c) { sdk_0003A2D8(c); }
void main_01B081C0(nx::CPU& c) { sdk_0003A3C8(c); }
void main_01B081D0(nx::CPU& c) { sdk_0003A628(c); }
void main_01B081E0(nx::CPU& c) { sdk_0003A2B8(c); }
void main_01B06E60(nx::CPU& c) {
    c.x[0]=uint32_t(std::memcmp(reinterpret_cast<void*>(c.x[0]),reinterpret_cast<void*>(c.x[1]),c.x[2]));
}
// GPU initialization and node constructors are observation-only boundaries here.
static std::vector<std::array<uint64_t,3>> events;
void main_01752D10(nx::CPU& c) { events.push_back({0,c.x[0],0}); }
void main_019EF958(nx::CPU& c) { assert(c.x[0]); events.push_back({1,c.x[0],0}); }
void main_017A4618(nx::CPU& c) { events.push_back({2,c.x[0],c.x[1]}); }
void main_019B4518(nx::CPU& c) { assert(c.x[0]); events.push_back({3,c.x[0],0}); }
void main_019B453C(nx::CPU& c) {
    assert(c.x[0] && c.x[2]==0); events.push_back({4,c.x[0],c.x[1]});
}
FUNCTION_BODIES
static uint64_t invoke(void (*fn)(nx::CPU&),uint64_t object,uint64_t argument=0) {
    std::array<unsigned char,0x400> stack{};
    nx::CPU c{}; c.x[0]=object; c.x[1]=argument;
    for (unsigned r=19;r<=30;++r) c.x[r]=r;
    c.x[31]=reinterpret_cast<uint64_t>(stack.data()+stack.size()); const auto sp=c.x[31];
    fn(c);
    for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
    assert(c.x[31]==sp); return c.x[0];
}
int main(int argc,char** argv) {
    assert(argc==4);
    std::memcpy(image.data()+0x249d2d3,"textures.bntx",14);
    constexpr unsigned required[]={2,1,2};
    std::array<std::vector<unsigned char>,3> storage, relocated;
    std::array<uint64_t,3> resources{};
    for (unsigned group=0;group<3;++group) {
        std::ifstream input(argv[group+1],std::ios::binary); assert(input);
        std::vector<unsigned char> original{std::istreambuf_iterator<char>(input),{}};
        storage[group].resize(original.size()+8192,0xa5);
        const auto raw=reinterpret_cast<uint64_t>(storage[group].data());
        const auto base=(raw+4095)&~uint64_t(4095); resources[group]=base;
        std::memcpy(reinterpret_cast<void*>(base),original.data(),original.size());
        assert(invoke(main_016A8F10,base)==1);
        assert(invoke(main_016A8F2C,base)==base);
        relocated[group]=storage[group];
        assert(invoke(main_016A8F2C,base)==base && storage[group]==relocated[group]);
        const auto count=invoke(main_017533DC,base);
        assert(count==required[group]);
        // Lookup lazily relocates the embedded BNTX too; only that subfile may change.
        const auto embedded=nx::ld<uint64_t>(base+0x98);
        assert(embedded>=base && embedded<=base+original.size()-16);
        const auto nested=nx::ld<uint64_t>(embedded), length=nx::ld<uint64_t>(embedded+8);
        assert(nested==base+0x1000 && length<=original.size()-0x1000);
        bool nested_changed=false;
        for (unsigned i=0;i<storage[group].size();++i) if (storage[group][i]!=relocated[group][i]) {
            assert(raw+i>=nested && raw+i<nested+length); nested_changed=true;
        }
        assert(nested_changed);
        relocated[group]=storage[group];
        assert(invoke(main_017533DC,base)==required[group] && storage[group]==relocated[group]);
        // Relocation may touch only the private resource; never its allocation guards.
        for (uint64_t p=raw;p<base;++p) assert(*reinterpret_cast<unsigned char*>(p)==0xa5);
        for (uint64_t p=base+original.size();p<raw+storage[group].size();++p)
            assert(*reinterpret_cast<unsigned char*>(p)==0xa5);
        std::printf("PASS %s: SDK relocation, embedded texture lookup, count=%u, idempotence and registers\n",argv[group+1],required[group]);
    }
    // Actual game validity setter now uses the real count-query path, not a stand-in.
    for (unsigned mask=0;mask<8;++mask) for (unsigned mismatch=0;mismatch<4;++mismatch)
        for (unsigned initial=0;initial<2;++initial) {
            std::array<unsigned char,0x2da0> owner; owner.fill(0xa5);
            const auto base=reinterpret_cast<uint64_t>(owner.data());
            nx::st<uint8_t>(base+0x2d64,initial);
            for (unsigned group=0;group<3;++group) {
                nx::st<uint64_t>(base+0x5b8+0x9e8*group,(mask&(1u<<group))?resources[group]:0);
                nx::st<uint32_t>(NXB+0x24be854+4*group,required[group]+(mismatch==group+1));
            }
            auto expected=owner; expected[0x2d64]=initial||(mask==7 && mismatch==0);
            invoke(main_00326E60,base); assert(owner==expected);
            for (unsigned group=0;group<3;++group) assert(storage[group]==relocated[group]);
        }
    std::puts("PASS 64 actual-resource validity cases");
    for (unsigned group=0;group<3;++group) for (unsigned initial=0;initial<2;++initial)
        for (unsigned spare=0;spare<2;++spare) {
            std::array<unsigned char,0x9b0> slot; slot.fill(0xa5);
            std::array<std::array<unsigned char,0x240>,3> nodes;
            std::array<std::array<unsigned char,0x40>,3> views;
            std::array<uint64_t,5> entries,view_entries;
            entries.fill(0x11223344); view_entries.fill(0x55667788);
            const auto base=reinterpret_cast<uint64_t>(slot.data());
            const unsigned count=required[group], capacity=initial+count+spare;
            for (unsigned i=0;i<3;++i) {
                nodes[i].fill(0xa5); views[i].fill(0xa5);
                const uint64_t next=i+1<3?reinterpret_cast<uint64_t>(nodes[i+1].data()):0;
                const uint64_t view_next=i+1<3?reinterpret_cast<uint64_t>(views[i+1].data()):0;
                nx::st<uint64_t>(reinterpret_cast<uint64_t>(nodes[i].data()),next);
                nx::st<uint64_t>(reinterpret_cast<uint64_t>(views[i].data()),view_next);
            }
            nx::st<uint32_t>(base+8,initial); nx::st<uint32_t>(base+12,capacity);
            nx::st<uint64_t>(base+16,reinterpret_cast<uint64_t>(entries.data()));
            nx::st<uint64_t>(base+24,reinterpret_cast<uint64_t>(nodes[0].data()));
            nx::st<uint32_t>(base+0x978,initial); nx::st<uint32_t>(base+0x97c,capacity);
            nx::st<uint64_t>(base+0x980,reinterpret_cast<uint64_t>(view_entries.data()));
            nx::st<uint64_t>(base+0x988,reinterpret_cast<uint64_t>(views[0].data()));
            auto expected_slot=slot; auto expected_nodes=nodes; const auto expected_views=views;
            auto expected_entries=entries,expected_view_entries=view_entries;
            const auto expected_base=reinterpret_cast<uint64_t>(expected_slot.data());
            nx::st<uint64_t>(expected_base,resources[group]);
            nx::st<uint32_t>(expected_base+8,initial+count);
            nx::st<uint32_t>(expected_base+0x978,initial+count);
            nx::st<uint64_t>(expected_base+24,reinterpret_cast<uint64_t>(nodes[count].data()));
            nx::st<uint64_t>(expected_base+0x988,reinterpret_cast<uint64_t>(views[count].data()));
            std::vector<std::array<uint64_t,3>> expected_events{{0,resources[group],0}};
            const auto textures=nx::ld<uint64_t>(resources[group]+0x1000+0x28);
            for (unsigned i=0;i<count;++i) {
                const auto node=reinterpret_cast<uint64_t>(nodes[i].data());
                const auto view=reinterpret_cast<uint64_t>(views[i].data());
                const auto texture=nx::ld<uint64_t>(textures+8*i);
                assert(texture>=resources[group] && texture<resources[group]+storage[group].size()-8192);
                expected_entries[initial+i]=node; expected_view_entries[initial+i]=view;
                expected_nodes[i][0x20]=0; expected_nodes[i][0x21]=1; expected_nodes[i][0x22]=1;
                nx::st<uint64_t>(reinterpret_cast<uint64_t>(expected_nodes[i].data())+0x28,texture);
                expected_events.push_back({1,node,0}); expected_events.push_back({2,node+0x200,texture});
                expected_events.push_back({3,view,0}); expected_events.push_back({4,view,node+0x200});
            }
            events.clear();
            assert(invoke(main_003270E8,base,resources[group])==1);
            assert(slot==expected_slot && nodes==expected_nodes && views==expected_views);
            assert(entries==expected_entries && view_entries==expected_view_entries && events==expected_events);
            assert(storage[group]==relocated[group]);
            // The real binding initializer clears its pending flag and is idempotent.
            events.clear(); invoke(main_019EFA38,reinterpret_cast<uint64_t>(nodes[0].data()));
            assert(events.empty() && nodes==expected_nodes);
        }
    std::array<unsigned char,0x100> invalid{};
    std::array<unsigned char,0x9b0> untouched; untouched.fill(0xa5); const auto original_slot=untouched;
    events.clear();
    assert(invoke(main_003270E8,reinterpret_cast<uint64_t>(untouched.data()),reinterpret_cast<uint64_t>(invalid.data()))==0);
    assert(untouched==original_slot && events.empty());
    std::puts("PASS 12 resource-load contracts, real texture lookup/binding, invalid header and idempotence; GPU/constructor boundaries remain stand-ins, no activation/session claims");
}
'''


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path, help='Generated root containing main and sdk')
    parser.add_argument('event', type=Path, help='Pinned US4058 fesdata directory')
    args = parser.parse_args()
    bodies, declarations = [], []
    for module, files in FUNCTIONS.items():
        for filename, functions in files.items():
            source = (args.generated / module / filename).read_text()
            for name, digest in functions.items():
                body = re.search(r'^void ' + module + '_' + name + r'\(.*?^}\n', source, re.M | re.S)[0]
                if hashlib.sha256(body.encode()).hexdigest() != digest:
                    raise SystemExit('Generated body changed: ' + module + '_' + name)
                bodies.append(body)
                declarations.append('void ' + module + '_' + name + '(nx::CPU&);')
    for name, digest in FILES.items():
        if hashlib.sha256((args.event / name).read_bytes()).hexdigest() != digest:
            raise SystemExit('Unexpected event texture: ' + name)
    conflict = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"
    ], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    with tempfile.TemporaryDirectory(prefix='sp2-festival-textures-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, executable = Path(temp) / 'textures.cpp', Path(temp) / 'textures.exe'
        cpp.write_text(FIXTURE.replace('DECLARATIONS', '\n'.join(declarations)).replace('FUNCTION_BODIES', '\n'.join(bodies)))
        build = subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                                '-I' + wsl(ROOT / 'v552/runtime/include'), wsl(cpp), '-o', wsl(executable)], capture_output=True, text=True)
        if build.returncode:
            raise SystemExit(build.stdout + build.stderr)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(executable), *(str((args.event / name).resolve()) for name in FILES)], env=env, check=True)
    print(json.dumps(dict(body_sha256=FUNCTIONS, texture_sha256=FILES, game_started=False)))


if __name__ == '__main__':
    main()
