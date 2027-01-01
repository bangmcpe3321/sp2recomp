"""Execute the original state scheduler and callback thunks, without a game boot.

Synthetic callback storage is explicit; this does not prove a live activation route.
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
FUNCTIONS = {
    '019F852C': ('code_540.cpp', '0bf90b754276f8b196d8683408117668b58a314f73bebac998ac1a7d9ccee857'),
    '019F8578': ('code_540.cpp', '2d6077de54ffd8ea3ed954a4f1bdc668c3d055f1ce55ba31a0eac7e9a78e3024'),
    '019F86C0': ('code_540.cpp', 'a3bb8c7c9c74327bbc0313502426d34f23c073baf54e87644175a91781326307'),
    '0142B8D0': ('code_418.cpp', '024298a37efb60803acac245368e1ccdcda04896f69f966ddede6b460b25fa84'),
    '0142B8FC': ('code_418.cpp', 'c77eae6ca4d871edd68b3f7d7e6571540689735b022eac04a50f92400625fc41'),
    '0142B928': ('code_418.cpp', '7fec2792e4a351509189af77570f19cd7557f8e1d532d1d8366b882f39d49aed'),
    '00328F88': ('code_055.cpp', '597e1b48c2d818e03b450117467eaff787174734b2aaf6f6265ca53a94daf3cb'),
    '0142B760': ('code_418.cpp', '56bcd245c3eea673d15784860a6064c4b78ac02b2d82c938e126c275ae2c0fbf'),
    '0142B8BC': ('code_418.cpp', '7a5780e7148c446f1bfcffd030d8b02f8ad73bc7b859deabe2d3bc941e5e9a14'),
    '0142B8C0': ('code_418.cpp', '2e68e77ad3d0a1482ea684b433507191024d6f2cb514356455d13891dbc0b09e'),
    '0142B3FC': ('code_418.cpp', 'a0427708eb534fa75bc2b50fb72431dd0634bcf0d7d0fc589a89c2e7c40fde51'),
}

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <nx/festival_delivery_trace.h>
static unsigned trace_events;
namespace nx { void log(const char*, ...) { ++trace_events; } }
static std::array<unsigned char,0x2cfe000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
DECLARATIONS
static uint64_t owner;
static bool available, transition_on_update;
static unsigned checks;
static uint64_t player;
static unsigned mode, placement_checks, player_updates;
static bool placement;
static bool connection_pending, connection_result;
static unsigned connection_starts, pending_checks, result_checks, loader_resets, messages;
struct Event { unsigned kind, state; uint64_t argument; };
static std::vector<Event> events;
void main_00327D60(nx::CPU& c) { ++checks; c.x[0]=available; }
void main_019F33C8(nx::CPU& c) { c.x[0]=player; }
void main_000E23A0(nx::CPU& c) { c.x[0]=mode; }
void main_0142B80C(nx::CPU& c) { ++placement_checks; c.x[0]=placement; }
void main_01953A84(nx::CPU& c) {
    assert(c.x[0]==player && c.x[1]==2); ++player_updates;
}
void main_01948E00(nx::CPU& c) {
    assert(c.x[0]==player && c.x[1]==0); ++connection_starts;
}
void main_0194962C(nx::CPU& c) { ++pending_checks; c.x[0]=connection_pending; }
void main_019F286C(nx::CPU& c) { ++result_checks; c.x[0]=connection_result; }
void main_0195AFBC(nx::CPU& c) { assert(c.x[0]); ++messages; }
void main_0032A0D0(nx::CPU& c) { assert(c.x[0]==0x12345678); ++loader_resets; }
namespace nx {
void call(CPU& c, uint64_t target) {
    if (target==NXB+0x10) { main_0142B8D0(c); return; }
    if (target==NXB+0x20) { main_0142B8FC(c); return; }
    if (target==NXB+0x30) { main_0142B928(c); return; }
    assert(c.x[0]==owner);
    const unsigned state=ld<uint32_t>(owner+0x10);
    if (target==NXB+0x40) {
        events.push_back({0,state,c.x[1]});
    } else if (target==NXB+0x50) {
        events.push_back({1,state,c.x[1]});
        if (transition_on_update) {
            transition_on_update=false;
            main_00328F88(c);
        }
    } else {
        assert(target==NXB+0x60);
        events.push_back({2,state,c.x[1]});
    }
}
}
BODIES
int main() {
    // Four valid states; slot zero also represents the scheduler's fallback entry.
    std::array<unsigned char,0x90> storage{};
    std::array<std::array<unsigned char,0x40>,4> callbacks{};
    std::array<uint64_t,3> vtable{NXB+0x10,NXB+0x20,NXB+0x30};
    std::array<uint64_t,1> indirect{NXB+0x50};
    std::array<unsigned char,0x400> stack{};
    owner=reinterpret_cast<uint64_t>(storage.data());
    auto put32=[](uint64_t p,uint32_t v){ nx::st<uint32_t>(p,v); };
    auto put64=[](uint64_t p,uint64_t v){ nx::st<uint64_t>(p,v); };
    unsigned cases=0;
    for (bool permitted : {false,true})
    for (bool virtual_member : {false,true}) {
        storage.fill(0xa5);
        put32(owner+0x10,1); put32(owner+0x14,0);
        put32(owner+0x18,0); put32(owner+0x1c,0);
        put32(owner+0x20,0); put32(owner+0x24,0);
        put32(owner+0x30,4);
        put64(owner+0x38,reinterpret_cast<uint64_t>(callbacks.data()));
        storage[0x28]=1; storage[0x29]=0;
        if (virtual_member) put64(owner,reinterpret_cast<uint64_t>(indirect.data()));
        for (auto& node : callbacks) {
            node.fill(0);
            const auto n=reinterpret_cast<uint64_t>(node.data());
            put64(n,reinterpret_cast<uint64_t>(vtable.data()));
            put64(n+8,owner);
            put64(n+0x10,NXB+0x40);
            put64(n+0x20,virtual_member ? 0 : NXB+0x50);
            put64(n+0x28,virtual_member ? 1 : 0);
            put64(n+0x30,NXB+0x60);
        }
        const auto original_callbacks=callbacks;
        const auto original_storage=storage;
        events.clear(); checks=0; available=permitted; transition_on_update=true;
        nx::CPU c{};
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
        const auto sp=c.x[31];
        c.x[0]=owner; main_019F86C0(c);
        const unsigned destination=permitted ? 2 : 3;
        assert(events.size()==3 && checks==1);
        assert(events[0].kind==1 && events[0].state==1);
        assert(events[1].kind==2 && events[1].state==1 && events[1].argument==destination);
        assert(events[2].kind==0 && events[2].state==destination);
        assert(nx::ld<uint32_t>(owner+0x10)==destination);
        assert(nx::ld<uint32_t>(owner+0x14)==0 && storage[0x29]==1);
        assert(storage[0x80]==unsigned(!permitted));
        auto expected=original_storage;
        const auto e=reinterpret_cast<uint64_t>(expected.data());
        put32(e+0x10,destination); put32(e+0x18,1);
        expected[0x29]=1; expected[0x80]=!permitted;
        assert(storage==expected && callbacks==original_callbacks);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp);
        // A stable update increments the age, without re-entering or repeating the gate.
        c.x[0]=owner; main_019F86C0(c);
        assert(events.size()==4 && events[3].kind==1 && events[3].state==destination);
        assert(checks==1 && nx::ld<uint32_t>(owner+0x14)==1 && storage[0x29]==0);
        put32(e+0x14,1); expected[0x29]=0;
        assert(storage==expected && callbacks==original_callbacks);
        // Returning to sleep exits and enters once; no network/account state is changed.
        c.x[0]=owner; c.x[1]=0; main_019F8578(c);
        assert(events.size()==6 && events[4].kind==2 && events[4].state==destination);
        assert(events[4].argument==0 && events[5].kind==0 && events[5].state==0);
        put32(e+0x10,0); put32(e+0x14,0); put32(e+0x18,destination); put32(e+0x1c,1);
        expected[0x29]=1;
        assert(storage==expected && callbacks==original_callbacks);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp);
        // Initial-state selection uses the same original entry thunk, not an inline load.
        put32(owner+0x10,UINT32_MAX); put32(owner+0x14,7); put32(owner+0x20,1);
        events.clear(); c.x[0]=owner; main_019F852C(c);
        assert(events.size()==1 && events[0].kind==0 && events[0].state==1);
        assert(nx::ld<uint32_t>(owner+0x10)==1 && nx::ld<uint32_t>(owner+0x14)==0);
        assert(nx::ld<uint32_t>(owner+0x18)==UINT32_MAX && nx::ld<uint32_t>(owner+0x1c)==7);
        assert(callbacks==original_callbacks);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp); ++cases;
    }
    std::printf("PASS state lifecycle: %u direct/virtual callback cases; original first-check branches, entry/update/exit and nested transitions\n",cases);
    // The real parent start selects a state; it must not load festival data inline.
    std::array<std::array<unsigned char,0x40>,7> parent_callbacks{};
    std::array<unsigned char,0x500> player_storage{};
    std::array<unsigned char,0x140> snapshot{};
    uint64_t snapshot_pointer=reinterpret_cast<uint64_t>(snapshot.data());
    put64(NXB+0x2cfd318,reinterpret_cast<uint64_t>(&snapshot_pointer));
    player=reinterpret_cast<uint64_t>(player_storage.data());
    const std::array<uint64_t,3> values{0x123456789abcdef0,0xfedcba9876543210,0x13579bdf2468ace0};
    for (unsigned i=0;i<3;++i) put64(snapshot_pointer+0x128+i*8,values[i]);
    const auto snapshot_before=snapshot;
    unsigned starts=0;
    for (mode=0;mode<12;++mode)
    for (bool choice : {false,true})
    for (unsigned previous : {0u,4u}) {
        placement=choice; placement_checks=player_updates=0; events.clear();
        transition_on_update=false;
        storage.fill(0xa5); player_storage.fill(0x5a);
        put32(owner+0x10,previous); put32(owner+0x14,9);
        put32(owner+0x18,6); put32(owner+0x1c,8);
        put32(owner+0x30,7);
        put64(owner+0x38,reinterpret_cast<uint64_t>(parent_callbacks.data()));
        storage[0x29]=0;
        for (auto& node : parent_callbacks) {
            node.fill(0);
            const auto n=reinterpret_cast<uint64_t>(node.data());
            put64(n,reinterpret_cast<uint64_t>(vtable.data())); put64(n+8,owner);
            put64(n+0x10,NXB+0x40); put64(n+0x20,NXB+0x50); put64(n+0x30,NXB+0x60);
        }
        const auto callbacks_before=parent_callbacks;
        auto expected=storage;
        auto expected_player=player_storage;
        const bool calls_placement=mode<=5 || (mode>=8 && mode<=10);
        const unsigned destination=calls_placement ? (choice ? 1 : 2) : 3;
        const auto e=reinterpret_cast<uint64_t>(expected.data());
        put32(e+0x10,destination); put32(e+0x14,0);
        put32(e+0x18,previous); put32(e+0x1c,9);
        expected[0x29]=1; expected[0x68]=0;
        for (unsigned i=0;i<3;++i)
            put64(reinterpret_cast<uint64_t>(expected_player.data())+0x428+i*8,values[i]);
        nx::CPU c{};
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
        const auto sp=c.x[31];
        c.x[0]=owner; main_0142B760(c);
        assert(storage==expected && player_storage==expected_player);
        assert(parent_callbacks==callbacks_before && snapshot==snapshot_before);
        assert(placement_checks==unsigned(calls_placement) && player_updates==unsigned(mode==6));
        assert(events.size()==2 && events[0].kind==2 && events[0].state==previous);
        assert(events[0].argument==destination && events[1].kind==0 && events[1].state==destination);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp);
        c.x[0]=owner; main_0142B8BC(c);
        put32(e+0x14,1); expected[0x29]=0;
        assert(storage==expected && player_storage==expected_player);
        assert(events.size()==3 && events[2].kind==1 && events[2].state==destination);
        assert(parent_callbacks==callbacks_before && snapshot==snapshot_before);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp); ++starts;
    }
    std::printf("PASS parent start: %u mode/placement/previous-state cases; snapshot copy, original state selection and update wrapper\n",starts);
    // Observe the state loaded by the original predicate; never add a guest read.
    for (unsigned state=0;state<7;++state) {
        put32(owner+0x10,state);
        const auto before=storage;
        nx::CPU c{};
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
        const auto sp=c.x[31];
        c.x[0]=owner; main_0142B8C0(c);
        assert(c.x[0]==unsigned(state==0) && c.x[8]==state);
        assert(storage==before && c.x[31]==sp);
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
    }
    assert(trace_events==(TRACED && nx::festival_delivery_trace_enabled() ? 9u : 0u));
    std::puts("PASS parent state observation: original predicate, seven states, bounded diagnostics and unchanged guest state");
    unsigned connections=0;
    for (unsigned age : {0u,1u})
    for (bool pending : {false,true})
    for (bool success : {false,true}) {
        connection_pending=pending; connection_result=success;
        connection_starts=pending_checks=result_checks=loader_resets=messages=0;
        events.clear(); storage.fill(0xa5);
        put32(owner+0x10,3); put32(owner+0x14,age);
        put32(owner+0x18,2); put32(owner+0x1c,7);
        put32(owner+0x30,7); storage[0x29]=0;
        put64(owner+0x38,reinterpret_cast<uint64_t>(parent_callbacks.data()));
        put64(owner+0x60,0x12345678);
        const auto callbacks_before=parent_callbacks;
        auto expected=storage;
        const bool finished=age && !pending;
        if (finished) {
            const auto e=reinterpret_cast<uint64_t>(expected.data());
            put32(e+0x10,success ? 4 : 0); put32(e+0x14,0);
            put32(e+0x18,3); put32(e+0x1c,age); expected[0x29]=1;
        }
        nx::CPU c{};
        for (unsigned r=19;r<=30;++r) c.x[r]=r;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
        const auto sp=c.x[31];
        c.x[0]=owner; main_0142B3FC(c);
        assert(storage==expected && parent_callbacks==callbacks_before);
        assert(connection_starts==unsigned(age==0));
        assert(pending_checks==unsigned(age!=0));
        assert(result_checks==unsigned(finished) && messages==unsigned(finished));
        assert(loader_resets==unsigned(finished && !success));
        assert(events.size()==(finished ? 2u : 0u));
        if (finished) {
            assert(events[0].kind==2 && events[0].state==3);
            assert(events[0].argument==unsigned(success ? 4 : 0));
            assert(events[1].kind==0 && events[1].state==unsigned(success ? 4 : 0));
        }
        for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
        assert(c.x[31]==sp); ++connections;
    }
    std::printf("PASS state 3: %u initial/pending/result cases; original start, wait, failure reset/state 0 and success/state 4\n",connections);
}
'''


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    sources = {filename: (args.generated / filename).read_text() for filename, _ in FUNCTIONS.values()}
    spec = importlib.util.spec_from_file_location('festival_trace', ROOT / 'v552/patch_festival_delivery_trace.py')
    trace = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(trace)
    parent_source = sources['code_418.cpp']
    patched_parent = trace.patch_text(parent_source)
    assert trace.patch_text(patched_parent) == patched_parent
    clean = patched_parent.replace(trace.INCLUDE, '')
    for _, probes in trace.PROBES.values():
        for _, value, site in probes:
            clean = clean.replace(trace.statement(value, site), '')
    assert clean == parent_source
    originals = {m[1]: m[0] for m in re.finditer(r'^void (main_\w+)\(.*?^}\n', parent_source, re.M | re.S)}
    adapted = {m[1]: m[0] for m in re.finditer(r'^void (main_\w+)\(.*?^}\n', patched_parent, re.M | re.S)}
    assert {name for name in originals if originals[name] != adapted[name]} == {name for name in trace.PROBES if name.startswith('main_0142')}
    for damaged in (patched_parent.replace('/* festival-delivery-trace */', '/* changed */', 1),
                    patched_parent.replace(trace.statement('c.x[0]', '0142B760'), '', 1),
                    parent_source.replace('void main_0142B760(', 'void changed_0142B760(', 1)):
        try:
            trace.patch_text(damaged)
        except ValueError:
            pass
        else:
            raise AssertionError('Changed or partial parent trace accepted')
    bodies = []
    for name, (filename, digest) in FUNCTIONS.items():
        match = re.search(r'^void main_' + name + r'\(.*?^}\n', sources[filename], re.M | re.S)
        if not match or hashlib.sha256(match[0].encode()).hexdigest() != digest:
            raise SystemExit('Generated body changed: main_' + name)
        bodies.append(match[0])
    conflict = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"
    ], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    declarations = '\n'.join('void main_' + name + '(nx::CPU&);' for name in FUNCTIONS)
    with tempfile.TemporaryDirectory(prefix='sp2-festival-state-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, executable = Path(temp) / 'state.cpp', Path(temp) / 'state.exe'
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        for traced in (False, True):
            selected = [adapted.get(re.search(r'^void (main_\w+)', body)[1], body) if traced else body for body in bodies]
            cpp.write_text(FIXTURE.replace('DECLARATIONS', declarations).replace('BODIES', '\n'.join(selected)).replace('TRACED', str(int(traced))))
            result = subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                                     '-I' + wsl(ROOT / 'v552/runtime/include'), wsl(cpp), '-o', wsl(executable)],
                                    text=True, capture_output=True)
            if result.returncode:
                raise SystemExit(result.stdout + result.stderr)
            for setting in ('0', '1', '10'):
                subprocess.run([str(executable)], env=dict(env, NX_FESTIVAL_DELIVERY_TRACE=setting), check=True)
    print(json.dumps(dict(function_sha256={name: digest for name, (_, digest) in FUNCTIONS.items()},
                          synthetic_callbacks=True, game_started=False, live_activation_verified=False)))


if __name__ == '__main__':
    main()
