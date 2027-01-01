"""Check Octoling splat/kill observation patch and runtime tracking."""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
static uint64_t g_slot_val = 0;
#define NX_BASE (reinterpret_cast<uint64_t>(&g_slot_val) - 0x2cfcf88ull)
#include <nx/offline_octo_rounds.h>
#include <nx/offline_octo_round_ui.h>
static unsigned logs = 0;
namespace nx { bool local_festival_enabled() { return false; } void log(const char*, ...) { ++logs; } }
static uint32_t g_mode = 15;
void main_000E24D0(nx::CPU& c) { c.x[0] = g_mode; }
int main() {
    using E = nx::OfflineOctoRoundEvent;
    using P = nx::OfflineOctoRoundPhase;
    auto reset = [&] {
        auto& svc = nx::offline_octo_round_service();
        svc.rounds = {};
        svc.emitted = 0;
        logs = 0;
    };
    const uint64_t owner = 0x1234;
    // 1. Phase gating: ignored outside Playing.
    reset();
    auto& rounds = nx::offline_octo_round_service().rounds;
    assert(!rounds.observe_kill()); // Unbound
    assert(rounds.current().octo_kills == 0 && rounds.score().kills == 0);
    assert(rounds.observe(owner, E::Constructed));
    assert(rounds.current().phase == P::Waiting);
    assert(!rounds.observe_kill()); // Waiting
    assert(rounds.current().octo_kills == 0 && rounds.score().kills == 0);
    assert(rounds.observe(owner, E::Progress));
    assert(rounds.current().phase == P::Playing);
    assert(rounds.observe_kill());
    assert(rounds.observe_kill());
    assert(rounds.current().octo_kills == 2 && rounds.score().kills == 2);
    assert(rounds.observe(owner, E::ResultWritten, 0));
    assert(rounds.observe(owner, E::ContinueMenu));
    assert(rounds.current().phase == P::ResultReady);
    assert(!rounds.observe_kill()); // ResultReady
    assert(rounds.observe(owner, E::RetryRequested));
    assert(rounds.current().phase == P::RetryPending);
    assert(!rounds.observe_kill()); // RetryPending
    assert(rounds.current().octo_kills == 2 && rounds.score().kills == 2);

    // 2. Next attempt resets round octo_kills while preserving history and cumulative score.
    assert(rounds.observe(owner, E::Progress));
    assert(rounds.current().octo_kills == 0 && rounds.score().kills == 2);
    assert(rounds.history_size() == 1 && rounds.history(0)->octo_kills == 2);
    assert(rounds.observe_kill());
    assert(rounds.current().octo_kills == 1 && rounds.score().kills == 3);

    // 3. UI formatting including max uint64_t / uint32_t capacity checks.
    wchar_t large[384];
    nx::OfflineOctoRoundSnapshot state{};
    state.owner = 1;
    state.attempt = std::numeric_limits<uint64_t>::max();
    state.phase = P::Playing;
    state.death_callbacks = state.respawn_callbacks = state.octo_kills = std::numeric_limits<uint32_t>::max();
    nx::OfflineOctoRoundScore totals{
        std::numeric_limits<uint64_t>::max(),
        std::numeric_limits<uint64_t>::max(),
        std::numeric_limits<uint64_t>::max(),
    };
    assert(nx::format_offline_octo_round(large, 384, state, nullptr, &totals));
    assert(std::wcsstr(large, L"Session: 18446744073709551615 clear / 18446744073709551615 fail | 18446744073709551615 splat"));
    assert(std::wcsstr(large, L"Callbacks: 4294967295 death/fall / 4294967295 respawn | 4294967295 splat"));

    // 4. Adapter selection preserves nx::CPU and honors NX_OFFLINE_OCTO_LIFECYCLE=0.
    std::array<uint8_t, 0x80> status{};
    const char* map = "Fld_OctForestBattle_OctMsn";
    std::memcpy(status.data() + 0x50, &map, sizeof(map));
    uint64_t status_ptr = reinterpret_cast<uint64_t>(status.data());
    g_slot_val = reinterpret_cast<uint64_t>(&status_ptr);

    _putenv_s("RECOMPLAUNCHER_DATA", "fixture-isolated");
    _putenv_s("NX_OFFLINE_OCTO", "1");
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "0");
    reset();
    nx::offline_octo_round_record(owner, E::Constructed);
    nx::offline_octo_round_record(owner, E::Progress);
    nx::CPU c{};
    for (unsigned i = 0; i < 32; ++i) c.x[i] = 0xfeed0000ull + i;
    const nx::CPU saved = c;
    if (nx::offline_octo_lifecycle_selected(c, main_000E24D0))
        nx::offline_octo_kill_record(c.x[0], uint32_t(c.x[1]), uint32_t(c.x[2]));
    assert(std::memcmp(&c, &saved, sizeof(c)) == 0);
    assert(nx::offline_octo_round_scorecard().current.octo_kills == 0);
    assert(nx::offline_octo_round_scorecard().score.kills == 0);

    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");
    g_mode = 15;
    if (nx::offline_octo_lifecycle_selected(c, main_000E24D0))
        nx::offline_octo_kill_record(c.x[0], uint32_t(c.x[1]), uint32_t(c.x[2]));
    assert(std::memcmp(&c, &saved, sizeof(c)) == 0);
    assert(nx::offline_octo_round_scorecard().current.octo_kills == 1);
    assert(nx::offline_octo_round_scorecard().score.kills == 1);
    assert(logs == 3); // Constructed, Progress, Kill
    std::puts("PASS octo kills patch, phase gating, history/score accumulation, UI formatting, and CPU preservation");
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    kills_patch = load('kills_patch', ROOT / 'v552/patch_offline_octo_kills.py')
    octo_patch = load('octo_patch', ROOT / 'v552/patch_offline_octo.py')

    def check_diff(before_text, after_text, allowed_fn):
        def bodies(text):
            return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
        before, after = bodies(before_text), bodies(after_text)
        assert before.keys() == after.keys()
        assert {name[5:] for name in before if before[name] != after[name]} == {allowed_fn}

    src368 = (args.generated / 'code_368.cpp').read_text()
    for base in (src368, octo_patch.patch_text(src368)):
        patched = kills_patch.patch_text(base)
        assert kills_patch.patch_text(patched) == patched
        check_diff(base, patched, '011D4BEC')
        for bad in (
            patched.replace(kills_patch.ADAPTER, '', 1),
            patched.replace(kills_patch.ADAPTER, kills_patch.ADAPTER * 2, 1),
            patched.replace(kills_patch.ADAPTER, kills_patch.ADAPTER.replace('c.x[2]', 'c.x[3]'), 1),
            patched.replace(kills_patch.INCLUDE, '', 1),
        ):
            try:
                kills_patch.patch_text(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted modified/partial code_368 kill patch')

    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    with tempfile.TemporaryDirectory(prefix='sp2-octo-kills-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, exe = Path(temp) / 'kills.cpp', Path(temp) / 'kills.exe'
        cpp.write_text(FIXTURE, encoding='utf-8')
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)


if __name__ == '__main__':
    main()
