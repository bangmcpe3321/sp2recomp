"""Execute the unchanged USA v5.5.2 BCAT mount gate with synthetic state.

This tests branch behavior, not live account state, event parsing or activation.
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
DIGEST = '2e7e3ec1c6d2ca533ba6032555feef63d7b5060fba33dbd1381e386c0226e586'


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    source = (args.generated / 'code_000.cpp').read_text()
    body = re.search(r'^void main_00006198\(.*?^}\n', source, re.M | re.S)[0]
    assert hashlib.sha256(body.encode()).hexdigest() == DIGEST
    def load(name):
        spec = importlib.util.spec_from_file_location(name, ROOT / 'v552' / (name + '.py'))
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module
    trace = load('patch_festival_delivery_trace')
    phase = load('patch_festival_clock')
    festival = (args.generated / 'code_055.cpp').read_text()
    for original in (source, festival, phase.patch_text(festival)):
        patched = trace.patch_text(original)
        assert trace.patch_text(patched) == patched
        restored = patched.replace(trace.INCLUDE, '')
        for _, probes in trace.PROBES.values():
            for _, value, site in probes:
                restored = restored.replace(trace.statement(value, site), '')
        assert restored == original
        before = dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', original, re.M | re.S))
        after = dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', patched, re.M | re.S))
        assert {name for name in before if before[name] != after[name]} == set(before) & set(trace.PROBES)
        marker = '/* festival-delivery-trace */'
        pinned = next(name for name in trace.PROBES if name in before)
        signature = 'void ' + pinned + '(nx::CPU& NX_RESTRICT c) {'
        for damaged in (patched.replace(marker, '/* damaged */', 1),
                        patched.replace(trace.INCLUDE, ''),
                        original.replace(signature, signature + ' /* changed */', 1)):
            if damaged == original:
                continue
            try:
                trace.patch_text(damaged)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted modified or partial delivery probe')
    traced_body = re.search(r'^void main_00006198\(.*?^}\n', trace.patch_text(source), re.M | re.S)[0]
    first_check = re.search(r'^void main_00328F88\(.*?^}\n', festival, re.M | re.S)[0]
    traced_check = re.search(r'^void main_00328F88\(.*?^}\n', trace.patch_text(festival), re.M | re.S)[0]
    predecessor = re.search(r'^void main_0142B494\(.*?^}\n',
                            (args.generated / 'code_418.cpp').read_text(), re.M | re.S)[0]
    assert hashlib.sha256(predecessor.encode()).hexdigest() == '864a8aaf1c9b5106dd0ce4dedf4532659cbf2479d6e80295495c90d2cb72d789'
    scene_predecessor = re.search(r'^void main_014882E4\(.*?^}\n',
                                  (args.generated / 'code_422.cpp').read_text(), re.M | re.S)[0]
    assert hashlib.sha256(scene_predecessor.encode()).hexdigest() == '7cade41cb03848a75474348aa0a067e0ddbb420caae5ccbb7b61ca56eed0d728'
    conflict = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"
    ], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    fixture = r'''
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <map>
#include <nx/festival_delivery_trace.h>
static std::map<uint32_t,unsigned> logs;
namespace nx {
void log(const char* fmt, ...) {
    // Validate the bound independently for each diagnostic site.
    va_list args; va_start(args, fmt);
    auto site=va_arg(args,unsigned); va_end(args);
    assert(++logs[site]<=16);
}
}
static std::array<unsigned char, 0x2d04000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
static uint32_t mode, account, result;
static unsigned mounts, sleeps, busy;
void main_000E23A0(nx::CPU& c) { c.x[0]=mode; }
void main_000E235C(nx::CPU& c) { c.x[0]=account; }
void main_01B06E10(nx::CPU& c) {
    ++mounts; assert(mounts<=2);
    if (busy) { --busy; c.x[0]=0x67a; }
    else c.x[0]=result;
}
void main_01732B84(nx::CPU& c) { ++sleeps; assert(sleeps==1 && c.x[0]==50); }
static bool download_check;
static uint64_t transition_owner, transition_state;
void main_00327D60(nx::CPU& c) { c.x[0]=download_check; }
void main_019F8578(nx::CPU& c) { transition_owner=c.x[0]; transition_state=c.x[1]; }
static bool clock_start, clock_done, clock_ready, account_eligible;
static unsigned starts, polls, completions, resets;
static uint64_t clock_address, loader_address;
static unsigned festival_resets;
static uint64_t festival_address;
void main_000A60B4(nx::CPU& c) { assert(c.x[0]==clock_address); ++starts; c.x[0]=clock_start; }
void main_000A6330(nx::CPU& c) { assert(c.x[0]==clock_address); ++polls; c.x[0]=clock_done; }
void main_000A60B0(nx::CPU& c) { assert(c.x[0]==clock_address); ++completions; }
void main_000A5F38(nx::CPU& c) { assert(c.x[0]==clock_address); c.x[0]=clock_ready; }
void main_000E249C(nx::CPU& c) { c.x[0]=account_eligible; }
void main_0195AFBC(nx::CPU&) {}
void main_00396AB0(nx::CPU&) {}
void main_0032A0D0(nx::CPU& c) { assert(c.x[0]==loader_address); ++resets; }
void main_00327C3C(nx::CPU& c) { assert(c.x[0]==festival_address); ++festival_resets; }
FUNCTION_BODY
FIRST_CHECK_BODY
PREDECESSOR_BODY
SCENE_PREDECESSOR_BODY
int main(int argc, char**) {
    uint64_t ticks=100;
    nx::st<uint64_t>(NXB+0x2cfd418, reinterpret_cast<uint64_t>(&ticks));
    unsigned cases=0;
    for (auto m : {0u,1u,2u,3u,4u,5u,6u,7u,8u,9u,10u,UINT32_MAX})
    for (auto a : {UINT32_MAX,0u,1u,30u})
    for (bool cached : {false,true})
    for (auto rc : {0u,0x47au}) {
        mode=m; account=a; result=rc; busy=0; mounts=sleeps=0;
        std::array<unsigned char,0x300> owner{};
        std::array<unsigned char,0x100> stack{};
        const auto address=reinterpret_cast<uint64_t>(owner.data());
        owner[0x2e8]=cached; owner[0x2e5]=0x55; owner[0x2e7]=0x77;
        auto expected=owner;
        const bool allowed=(m<=5 || (m>=8 && m<=10)) && int32_t(a)>=1;
        bool success=allowed && (cached || !rc);
        if (allowed && !cached) {
            expected[0x2e5]=0; expected[0x2e7]=0;
            if (!rc) expected[0x2e8]=1;
            else {
                expected[0x2e5]=expected[0x2e6]=1;
                nx::st<uint32_t>(reinterpret_cast<uint64_t>(expected.data())+0x2e0,rc);
            }
        }
        nx::CPU c{}; c.x[0]=address; c.x[19]=19; c.x[20]=20; c.x[29]=29; c.x[30]=30;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); auto sp=c.x[31];
        main_00006198(c);
        assert(c.x[0]==success && owner==expected);
        assert(mounts==unsigned(allowed && !cached) && !sleeps);
        assert(c.x[19]==19 && c.x[20]==20 && c.x[29]==29 && c.x[30]==30 && c.x[31]==sp);
        ++cases;
    }
    // Busy storage is retried after the original sleep; success alone marks mounted.
    std::array<unsigned char,0x300> owner{};
    std::array<unsigned char,0x100> stack{};
    mode=0; account=1; result=0; busy=1; mounts=sleeps=0;
    nx::CPU c{}; c.x[0]=reinterpret_cast<uint64_t>(owner.data());
    c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size();
    main_00006198(c);
    assert(c.x[0]==1 && owner[0x2e8]==1 && mounts==2 && sleeps==1);
    if (argc>1) {
        assert(nx::festival_delivery_trace_enabled() ? logs.size()==3 : logs.empty());
        for (unsigned i=0;i<1000;++i) nx::festival_delivery_trace<0x12345678>(7);
        assert(nx::festival_delivery_trace_enabled() ? logs[0x12345678]==1 : logs.empty());
        for (unsigned i=0;i<1000;++i) nx::festival_delivery_trace<0x12345679>(i);
        assert(nx::festival_delivery_trace_enabled() ? logs[0x12345679]==16 : logs.empty());
    } else assert(logs.empty());
    for (bool check : {false,true}) {
        download_check=check;
        std::array<unsigned char,0x90> first{};
        first[0x80]=0x77; auto expected=first; expected[0x80]=!check;
        c={}; c.x[0]=reinterpret_cast<uint64_t>(first.data());
        c.x[19]=19; c.x[29]=29; c.x[30]=30;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); auto sp=c.x[31];
        main_00328F88(c);
        assert(first==expected && transition_owner==reinterpret_cast<uint64_t>(first.data()));
        assert(transition_state==(check ? 2u : 3u));
        assert(c.x[19]==19 && c.x[29]==29 && c.x[30]==30 && c.x[31]==sp);
    }
    unsigned predecessor_cases=0;
    for (auto phase : {0u,1u})
    for (bool start : {false,true})
    for (bool done : {false,true})
    for (auto m : {0u,6u,7u,10u})
    for (bool ready : {false,true})
    for (auto a : {0u,1u})
    for (bool eligible : {false,true})
    for (auto product : {0u,1u}) {
        std::array<unsigned char,0x90> caller{}, placement{};
        uint64_t clock=0, clock_ptr=reinterpret_cast<uint64_t>(&clock), global=0;
        clock_address=clock_ptr; loader_address=0x12340000;
        nx::st<uint64_t>(NXB+0x2cfd5f8,reinterpret_cast<uint64_t>(&clock_ptr));
        nx::st<uint64_t>(NXB+0x2cfce28,NXB+0x100);
        nx::st<uint64_t>(NXB+0x2d030f0,reinterpret_cast<uint64_t>(&global));
        auto owner=reinterpret_cast<uint64_t>(caller.data());
        nx::st<uint32_t>(owner+0x14,phase);
        nx::st<uint64_t>(owner+0x50,reinterpret_cast<uint64_t>(placement.data()));
        nx::st<uint64_t>(owner+0x60,loader_address);
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(placement.data())+0x88,product);
        const auto expected=caller;
        clock_start=start; clock_done=done; clock_ready=ready;
        account_eligible=eligible; mode=m; account=a;
        starts=polls=completions=resets=0;
        transition_owner=transition_state=UINT64_MAX;
        c={}; c.x[0]=owner; c.x[19]=19; c.x[20]=20; c.x[29]=29; c.x[30]=30;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); auto sp=c.x[31];
        main_0142B494(c);
        const bool began=phase!=0 || start;
        const bool finished=began && done;
        const bool load=finished && m!=6 && m!=7 && ready && a!=0 && (eligible || product==1);
        assert(starts==unsigned(phase==0) && polls==unsigned(began));
        assert(completions==unsigned(finished) && resets==unsigned(finished && !load));
        if (!began || finished) {
            assert(transition_owner==owner && transition_state==(load ? 5u : 0u));
        } else assert(transition_owner==UINT64_MAX && transition_state==UINT64_MAX);
        assert(caller==expected && c.x[19]==19 && c.x[20]==20);
        assert(c.x[29]==29 && c.x[30]==30 && c.x[31]==sp);
        ++predecessor_cases;
    }
    unsigned scene_cases=0;
    for (auto phase : {0u,1u})
    for (bool start : {false,true})
    for (bool done : {false,true})
    for (bool ready : {false,true}) {
        std::array<unsigned char,0x400> caller{};
        uint64_t clock=0, clock_ptr=reinterpret_cast<uint64_t>(&clock), global=0;
        clock_address=clock_ptr; loader_address=0x12340000; festival_address=0x56780000;
        nx::st<uint64_t>(NXB+0x2cfd5f8,reinterpret_cast<uint64_t>(&clock_ptr));
        nx::st<uint64_t>(NXB+0x2cfd5e8,reinterpret_cast<uint64_t>(&festival_address));
        nx::st<uint64_t>(NXB+0x2d030f0,reinterpret_cast<uint64_t>(&global));
        const auto owner=reinterpret_cast<uint64_t>(caller.data());
        nx::st<uint32_t>(owner+0x39c,phase);
        nx::st<uint64_t>(owner+0x3e8,loader_address);
        const auto expected=caller;
        clock_start=start; clock_done=done; clock_ready=ready;
        starts=polls=completions=resets=festival_resets=0;
        transition_owner=transition_state=UINT64_MAX;
        c={}; c.x[0]=owner; c.x[19]=19; c.x[20]=20; c.x[21]=21; c.x[29]=29; c.x[30]=30;
        c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); auto sp=c.x[31];
        main_014882E4(c);
        const bool began=phase!=0 || start, finished=began && done;
        assert(starts==unsigned(phase==0) && polls==unsigned(began));
        assert(completions==unsigned(finished && ready));
        assert(resets==unsigned(finished && !ready) && festival_resets==resets);
        if (!began || finished) {
            assert(transition_owner==owner+0x388 && transition_state==(finished && ready ? 4u : 5u));
        } else assert(transition_owner==UINT64_MAX && transition_state==UINT64_MAX);
        assert(caller==expected && c.x[19]==19 && c.x[20]==20 && c.x[21]==21);
        assert(c.x[29]==29 && c.x[30]==30 && c.x[31]==sp);
        ++scene_cases;
    }
    printf("PASS BCAT mount gate: %u cases and busy retry; first-check transitions 2/3; %u clock/account and %u scene-clock predecessor cases; synthetic state only\n",cases,predecessor_cases,scene_cases);
}
'''
    parent = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
    with tempfile.TemporaryDirectory(prefix='sp2-festival-delivery-', dir=parent) as temporary:
        out = Path(temporary)
        cpp = out / 'gate.cpp'
        executable = out / 'gate.exe'
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        for name, function in (('original', body), ('traced', traced_body)):
            cpp.write_text(fixture.replace('FUNCTION_BODY', function).replace(
                'FIRST_CHECK_BODY', first_check if name == 'original' else traced_check).replace(
                'SCENE_PREDECESSOR_BODY', scene_predecessor).replace('PREDECESSOR_BODY', predecessor))
            subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                            '-I' + wsl(ROOT / 'v552/runtime/include'), wsl(cpp), '-o', wsl(executable)], check=True)
            for value in ('0', '1', '10'):
                subprocess.run([str(executable)] + (['traced'] if name == 'traced' else []),
                               env=dict(env, NX_FESTIVAL_DELIVERY_TRACE=value), check=True)
    print(json.dumps(dict(function='main_00006198', body_sha256=DIGEST,
                          synthetic_inputs=True, game_started=False, live_activation_verified=False)))


if __name__ == '__main__':
    main()
