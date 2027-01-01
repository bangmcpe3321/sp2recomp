"""Check offline Octoling turf observation patch, math, gating, and UI formatting."""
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
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <string>
#include <vector>
#include <nx/offline_octo_rounds.h>
#include <nx/offline_octo_round_ui.h>

static std::vector<std::string> g_logs;
namespace nx {
bool local_festival_enabled() { return false; }
void log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_logs.emplace_back(buf);
}
}

static void reset() {
    auto& svc = nx::offline_octo_round_service();
    svc.rounds = {};
    svc.emitted = 0;
    svc.turf_emitted = 0;
    g_logs.clear();
}

int main() {
    using E = nx::OfflineOctoRoundEvent;
    using P = nx::OfflineOctoRoundPhase;
    const uint64_t owner = 0x5678;

    // 1. Conversion math matches main_00FC716C: uint32_t(double(raw) * 0.015625 / 3.3).
    assert(nx::offline_octo_turf_points(0) == 0u);
    assert(nx::offline_octo_turf_points(211) == 0u);
    assert(nx::offline_octo_turf_points(212) == 1u);
    assert(nx::offline_octo_turf_points(21120) == 100u);
    assert(nx::offline_octo_turf_points(10560) == 50u);
    assert(nx::offline_octo_turf_points(10559) == 49u);

    // 2. Gating: idle, Waiting, ResultReady, RetryPending, delta == 0, player_idx != 0.
    reset();
    auto& rounds = nx::offline_octo_round_service().rounds;
    assert(!rounds.observe_turf(100)); // Unbound
    assert(!nx::offline_octo_observe_turf(0, 100, 100)); // Unbound
    assert(rounds.observe(owner, E::Constructed));
    assert(rounds.current().phase == P::Waiting);
    assert(!rounds.observe_turf(100)); // Waiting
    assert(!nx::offline_octo_observe_turf(0, 100, 100)); // Waiting
    assert(rounds.observe(owner, E::Progress));
    assert(rounds.current().phase == P::Playing);
    assert(!rounds.observe_turf(0)); // delta == 0
    assert(!nx::offline_octo_observe_turf(0, 0, 0)); // delta == 0
    assert(!nx::offline_octo_observe_turf(1, 500, 500)); // player_idx != 0
    assert(!nx::offline_octo_observe_turf(2, 500, 500)); // player_idx != 0
    assert(rounds.current().turf_raw == 0 && rounds.score().turf_raw == 0);
    assert(g_logs.empty());

    // 3. Lossless accumulation across small deltas that each convert to 0p individually.
    for (int i = 0; i < 212; ++i) {
        assert(nx::offline_octo_observe_turf(0, 1, uint32_t(i + 1)));
    }
    assert(rounds.current().turf_raw == 212u);
    assert(rounds.score().turf_raw == 212u);
    assert(nx::offline_octo_turf_points(rounds.current().turf_raw) == 1u);
    assert(g_logs.size() == 1); // Logged on prev_round_raw == 0 only.
    assert(g_logs[0].find("[sp2] offline octo turf: player=0 delta=1 player_raw=1 round_raw=1 round_p=0 total_p=0 gen=1 attempt=1") == 0);

    // 4. Crossing 50p buckets triggers bounded logs (max 32).
    assert(nx::offline_octo_observe_turf(0, 10560u - 212u, 10560u)); // -> 50p
    assert(g_logs.size() == 2);
    assert(g_logs[1].find("round_p=50 total_p=50") != std::string::npos);
    for (int i = 0; i < 40; ++i) {
        assert(nx::offline_octo_observe_turf(0, 10560u, 10560u * uint32_t(i + 2)));
    }
    assert(g_logs.size() == 32);

    // 5. Phase transitions stop accumulation.
    const uint32_t round_before_result = rounds.current().turf_raw;
    const uint64_t total_before_result = rounds.score().turf_raw;
    assert(rounds.observe(owner, E::ResultWritten, 1));
    assert(rounds.observe(owner, E::Goal));
    assert(rounds.current().phase == P::ResultReady);
    assert(!rounds.observe_turf(500));
    assert(!nx::offline_octo_observe_turf(0, 500, 999999));
    assert(rounds.current().turf_raw == round_before_result);
    assert(rounds.score().turf_raw == total_before_result);

    // 6. Round reset vs session total persistence + history preservation.
    assert(rounds.observe(owner, E::Progress));
    assert(rounds.current().turf_raw == 0u);
    assert(rounds.score().turf_raw == total_before_result);
    assert(rounds.history_size() == 1 && rounds.history(0)->turf_raw == round_before_result);
    assert(nx::offline_octo_observe_turf(0, 21120u, 21120u));
    assert(rounds.current().turf_raw == 21120u);
    assert(rounds.score().turf_raw == total_before_result + 21120u);

    // 7. Saturation at uint32_t max / uint64_t max.
    reset();
    auto& sat = nx::offline_octo_round_service().rounds;
    assert(sat.observe(owner, E::Constructed));
    assert(sat.observe(owner, E::Progress));
    assert(sat.observe_turf(std::numeric_limits<uint32_t>::max()));
    assert(sat.observe_turf(100));
    assert(sat.current().turf_raw == std::numeric_limits<uint32_t>::max());
    assert(sat.score().turf_raw == uint64_t(std::numeric_limits<uint32_t>::max()) + 100ull);

    // 8. UI formatting includes | Np on both Session: and Callbacks: lines.
    wchar_t out[512];
    nx::OfflineOctoRoundSnapshot snap{};
    snap.owner = 1;
    snap.attempt = 2;
    snap.phase = P::Playing;
    snap.death_callbacks = 1;
    snap.respawn_callbacks = 1;
    snap.octo_kills = 3;
    snap.turf_raw = 21120u; // 100p
    nx::OfflineOctoRoundScore score{4, 5, 6, 42240ull}; // 200p
    assert(nx::format_offline_octo_round(out, 512, snap, nullptr, &score));
    assert(std::wcsstr(out, L"Session: 4 clear / 5 fail | 6 splat | 200p") != nullptr);
    assert(std::wcsstr(out, L"Callbacks: 1 death/fall / 1 respawn | 3 splat | 100p") != nullptr);

    std::puts("PASS octo turf math, gating, lossless deltas, bounded logs, reset/persistence, saturation, and UI formatting");
    return 0;
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    turf_patch = load('turf_patch', ROOT / 'v552/patch_offline_octo_turf.py')

    def check_diff(before_text, after_text, allowed_fn):
        def bodies(text):
            return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
        before, after = bodies(before_text), bodies(after_text)
        assert before.keys() == after.keys()
        assert {name[5:] for name in before if before[name] != after[name]} == {allowed_fn}

    src329 = (args.generated / 'code_329.cpp').read_text()
    norm329 = src329.replace('\r\n', '\n')
    with tempfile.TemporaryDirectory(prefix='sp2-octo-turf-patch-') as tmp_patch:
        copy329 = Path(tmp_patch) / 'code_329.cpp'
        copy329.write_text(norm329, newline='\n')
        patched = turf_patch.patch_text(copy329.read_text())
        assert turf_patch.INCLUDE in patched
        assert turf_patch.ADAPTER in patched
        assert turf_patch.patch_text(patched) == patched, 'patcher not idempotent'
        check_diff(norm329, patched, '01002410')
        for bad in (
            patched.replace(turf_patch.ADAPTER, '', 1),
            patched.replace(turf_patch.ADAPTER, turf_patch.ADAPTER * 2, 1),
            patched.replace(turf_patch.ADAPTER, turf_patch.ADAPTER.replace('0x480ull', '0x484ull'), 1),
            patched.replace(turf_patch.INCLUDE, '', 1),
            norm329.replace('str w8, [x19, #0x119c]', 'str w8, [x19, #0x11a0]', 1),
        ):
            try:
                turf_patch.patch_text(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted drifted/modified/partial code_329 turf patch')

    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    with tempfile.TemporaryDirectory(prefix='sp2-octo-turf-') as temp:
        cpp, exe = Path(temp) / 'turf.cpp', Path(temp) / 'turf.exe'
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
