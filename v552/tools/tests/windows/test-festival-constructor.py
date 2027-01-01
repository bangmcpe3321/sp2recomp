"""Execute unchanged festival construction/cleanup with bounded resource stand-ins.

Verifies owner-relative resource slots, not allocator internals or activation.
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
    '00323CE8': '78ecb4076107c571b46f80d61a69c67f3dc90d81c555c2f263e8123a6ddad817',
    '00327D48': 'bdd07a0a1f3f44d0522358db0a7cf02acf36c5026aacf6984dc917184270ccc9',
    '003248C4': '5432b8b07fb2bb1342cf328caf2e1a09a191ae1065f01871fa80bf98e14451cc',
    '00326E60': '2b37e614f9974bc8b2f9cc85a52eeeb5d0d7f192ce53e3bd8ec0539cbd42119d',
}
FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>
static std::array<unsigned char,0x2d02000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
static uint64_t owner;
static unsigned allocations, strings, pools, news_calls, heap_calls;
static std::array<unsigned char,16> reader;
static std::array<unsigned char,0x6840> news;
static std::array<unsigned char,64> heap;
static constexpr uint64_t table=0x1000;
static std::vector<std::pair<uint64_t,uint64_t>> cleanup_events;
static std::array<uint32_t,3> resource_counts;
static std::vector<uint64_t> count_events;
void main_017533DC(nx::CPU& c) {
    unsigned group=0;
    while (group<3 && c.x[0]!=reinterpret_cast<uint64_t>(&resource_counts[group])) ++group;
    assert(group<3); count_events.push_back(c.x[0]); c.x[0]=resource_counts[group];
}
void main_017530D0(nx::CPU& c) { cleanup_events.emplace_back(1,c.x[0]); }
void main_019B4538(nx::CPU& c) { cleanup_events.emplace_back(2,c.x[0]); }
namespace nx {
void call(CPU& c, uint64_t address) { cleanup_events.emplace_back(address,c.x[0]); }
}
void main_01723AD0(nx::CPU& c) {
    // External string initializer: assert valid inline storage; leave it untouched.
    const auto buffer=nx::ld<uint64_t>(c.x[0]+8);
    assert(buffer>=owner && buffer<owner+0x2da0); ++strings;
}
void main_0173A764(nx::CPU& c) { assert(c.x[1]==0); nx::st<uint64_t>(c.x[0],0); }
void main_00327244(nx::CPU& c) { assert(c.x[0]==owner+0x260); }
void main_00333C30(nx::CPU& c) { assert(c.x[0]==owner+0x560); }
void main_00324758(nx::CPU& c) { assert(c.x[0]==owner+0x230); }
void main_01706C90(nx::CPU& c) {
    constexpr unsigned slots[]={0x5c0,0xf30,0xfa8,0x1918,0x1990,0x2300,0x2378,0x2ce8};
    assert(pools<8 && c.x[0]==owner+slots[pools]);
    assert(c.x[1]==2 && c.x[2]>=owner && c.x[2]<owner+0x2da0); ++pools;
}
void main_0173A6E4(nx::CPU& c) { assert(c.x[0]==owner+0x2d88 && c.x[1]==0); }
void main_0170626C(nx::CPU& c) {
    if (allocations==0) { assert(c.x[0]==reader.size()); c.x[0]=reinterpret_cast<uint64_t>(reader.data()); }
    else { assert(allocations==1 && c.x[0]==news.size()); c.x[0]=reinterpret_cast<uint64_t>(news.data()); }
    ++allocations;
}
void main_0016E938(nx::CPU& c) {
    assert(allocations==2 && c.x[0]==reinterpret_cast<uint64_t>(news.data()));
    assert(c.x[1]==0 && c.x[2]==0x19000); ++news_calls;
}
void main_0171AB74(nx::CPU& c) {
    assert(allocations==2 && news_calls==1 && c.x[0]==0x800000);
    assert(c.x[2]==0 && c.x[3]==8 && c.x[4]==1 && c.x[5]==0);
    assert(nx::ld<uint64_t>(c.x[1])==NXB+table+0x10);
    assert(nx::ld<uint64_t>(c.x[1]+8)==NXB+0x2423e26);
    c.x[0]=reinterpret_cast<uint64_t>(heap.data()); ++heap_calls;
}
FUNCTION_BODIES
static void validity_cases() {
    for (unsigned required:{0u,7u}) for (unsigned configuration=0;configuration<64;++configuration)
        for (unsigned initial=0;initial<2;++initial) {
            std::array<unsigned char,0x2df0+32> storage; storage.fill(0xa5);
            owner=reinterpret_cast<uint64_t>(storage.data()+16);
            nx::st<uint8_t>(owner+0x2d64,initial);
            auto value=configuration; bool valid=true, reachable=true;
            std::vector<uint64_t> events;
            for (unsigned group=0;group<3;++group) {
                // -1 skips a resource; otherwise missing/mismatched resources block validity.
                const auto state=value%4; value/=4;
                nx::st<uint32_t>(NXB+0x24be854+4*group,state==0?UINT32_MAX:required);
                const auto object=reinterpret_cast<uint64_t>(&resource_counts[group]);
                nx::st<uint64_t>(owner+0x5b8+0x9e8*group,state==1?0:object);
                resource_counts[group]=state==2?required+1:required;
                if (reachable && state>=2) events.push_back(object);
                if (state==1 || state==2) { valid=false; reachable=false; }
            }
            auto expected=storage;
            expected[16+0x2d64]=initial||valid;
            std::array<unsigned char,0x200> stack{};
            nx::CPU c{}; c.x[0]=owner;
            for (unsigned r=19;r<=30;++r) c.x[r]=r;
            c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); const auto sp=c.x[31];
            count_events.clear(); main_00326E60(c);
            assert(storage==expected && count_events==events);
            for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
            assert(c.x[31]==sp);
        }
}
static void cleanup_cases() {
    constexpr unsigned resources[]={0x5b8,0xfa0,0x1988};
    constexpr unsigned counts[]={0x5c0,0xf30,0xfa8,0x1918,0x1990,0x2300};
    constexpr unsigned entries[]={0x5c8,0xf38,0xfb0,0x1920,0x1998,0x2308};
    constexpr unsigned heads[]={0x5d0,0xf40,0xfb8,0x1928,0x19a0,0x2310};
    constexpr uint64_t destructor=0x12340, release_heap=0x12348;
    std::array<uint64_t,12> heap_table{}; heap_table[11]=release_heap;
    std::array<uint64_t,1> node_table{destructor};
    std::array<uint64_t,2> local_heap{reinterpret_cast<uint64_t>(heap_table.data()),0xa5};
    for (unsigned mask=0;mask<8;++mask) for (unsigned configuration=0;configuration<729;++configuration) {
        std::array<unsigned char,0x2df0+32> storage; storage.fill(0xa5);
        owner=reinterpret_cast<uint64_t>(storage.data()+16);
        std::array<std::array<uint64_t,2>,12> nodes, expected_nodes;
        std::array<std::array<uint64_t,2>,6> pointers{};
        std::array<unsigned,6> sizes{};
        auto value=configuration;
        for (unsigned pool=0;pool<6;++pool) {
            sizes[pool]=value%3; value/=3;
            for (unsigned index=0;index<2;++index) {
                const auto node=pool*2+index;
                nodes[node]={reinterpret_cast<uint64_t>(node_table.data()),0xa500+node};
                pointers[pool][index]=reinterpret_cast<uint64_t>(nodes[node].data());
            }
            nx::st<uint32_t>(owner+counts[pool],sizes[pool]);
            nx::st<uint64_t>(owner+entries[pool],reinterpret_cast<uint64_t>(pointers[pool].data()));
            nx::st<uint64_t>(owner+heads[pool],0xbeef0000+pool);
        }
        for (unsigned group=0;group<3;++group)
            nx::st<uint64_t>(owner+resources[group],(mask&(1u<<group))?0xcafe0000+group:0);
        nx::st<uint64_t>(owner+0x2d58,reinterpret_cast<uint64_t>(local_heap.data()));
        auto expected=storage; expected_nodes=nodes;
        const auto expected_owner=reinterpret_cast<uint64_t>(expected.data()+16);
        std::vector<std::pair<uint64_t,uint64_t>> events;
        for (unsigned group=0;group<3;++group) if (mask&(1u<<group)) {
            events.emplace_back(1,0xcafe0000+group);
            nx::st<uint64_t>(expected_owner+resources[group],0);
            for (unsigned pool=group*2;pool<group*2+2;++pool) {
                auto head=nx::ld<uint64_t>(owner+heads[pool]);
                for (unsigned index=0;index<sizes[pool];++index) {
                    const auto node=pool*2+index;
                    events.emplace_back(pool%2?2:destructor,pointers[pool][index]);
                    expected_nodes[node][0]=head; head=pointers[pool][index];
                }
                nx::st<uint64_t>(expected_owner+heads[pool],head);
                nx::st<uint32_t>(expected_owner+counts[pool],0);
            }
        }
        events.emplace_back(release_heap,reinterpret_cast<uint64_t>(local_heap.data()));
        std::array<unsigned char,0x200> stack{};
        nx::CPU c{}; c.x[0]=owner;
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); const auto sp=c.x[31];
        cleanup_events.clear(); main_003248C4(c);
        assert(cleanup_events==events && storage==expected && nodes==expected_nodes);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp && local_heap[0]==reinterpret_cast<uint64_t>(heap_table.data()) && local_heap[1]==0xa5);
        // Cleared resources cannot be destroyed twice. Absent-resource pools stay untouched.
        c.x[0]=owner; cleanup_events.clear(); main_003248C4(c);
        const std::vector<std::pair<uint64_t,uint64_t>> again{{release_heap,reinterpret_cast<uint64_t>(local_heap.data())}};
        assert(cleanup_events==again && storage==expected && nodes==expected_nodes);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp);
    }
}
int main() {
    constexpr unsigned got[]={0x2d01a80,0x2cfd300,0x2cfcf80,0x2cfd4a0,0x2cfce28,0x2d01ae8};
    for (auto slot:got) nx::st<uint64_t>(NXB+slot,NXB+table);
    for (unsigned repeat=0;repeat<2;++repeat) {
        std::array<unsigned char,0x2df0+32> storage; storage.fill(0xa5);
        owner=reinterpret_cast<uint64_t>(storage.data()+16);
        reader.fill(0xa5); news.fill(0xa5); heap.fill(0xa5);
        allocations=strings=pools=news_calls=heap_calls=0;
        std::array<unsigned char,0x200> stack{};
        nx::CPU c{}; c.x[0]=owner;
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); const auto sp=c.x[31];
        main_00323CE8(c);
        assert(allocations==2 && strings==6 && pools==8 && news_calls==1 && heap_calls==1);
        // x19 becomes owner+0xc8 in the constructor. These are the loader's slots.
        assert(nx::ld<uint64_t>(owner+0x2d98)==reinterpret_cast<uint64_t>(reader.data()));
        assert(nx::ld<uint64_t>(owner+0x2d90)==reinterpret_cast<uint64_t>(news.data()));
        assert(nx::ld<uint64_t>(owner+0x2d58)==reinterpret_cast<uint64_t>(heap.data()));
        assert(nx::ld<uint32_t>(owner+0x2d60)==UINT32_MAX && nx::ld<uint8_t>(owner+0x2d64)==0);
        for (auto slot:{0x238,0x240,0x248,0x250,0x2d68,0x2d70,0x2d78,0x2d80})
            assert(nx::ld<uint64_t>(owner+slot)==0);
        assert(nx::ld<uint64_t>(reinterpret_cast<uint64_t>(reader.data()))==NXB+table+0x10);
        assert(nx::ld<uint32_t>(reinterpret_cast<uint64_t>(reader.data())+8)==0);
        for (unsigned i=12;i<16;++i) assert(reader[i]==0xa5);
        for (auto byte:news) assert(byte==0xa5);
        for (auto byte:heap) assert(byte==0xa5);
        for (unsigned i=0;i<16;++i) assert(storage[i]==0xa5 && storage[storage.size()-1-i]==0xa5);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp);
    }
    cleanup_cases();
    validity_cases();
    std::puts("PASS unchanged festival constructor, 5832 cleanup and 256 resource-validity cases: slots, destructor order, free lists, repeated cleanup, original validity gates, owner bounds and registers");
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
    with tempfile.TemporaryDirectory(prefix='sp2-festival-constructor-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, executable = Path(temp) / 'constructor.cpp', Path(temp) / 'constructor.exe'
        cpp.write_text(FIXTURE.replace('FUNCTION_BODIES', declarations + '\n' + '\n'.join(bodies)))
        build = subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                                '-I' + wsl(ROOT / 'v552/runtime/include'), wsl(cpp), '-o', wsl(executable)], capture_output=True, text=True)
        if build.returncode:
            raise SystemExit(build.stdout + build.stderr)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(executable)], env=env, check=True)
    print(json.dumps(dict(body_sha256=FUNCTIONS, synthetic_allocations=True,
                          real_resource_lifetime_verified=False, game_started=False)))


if __name__ == '__main__':
    main()
