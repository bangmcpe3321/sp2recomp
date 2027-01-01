"""Check offline Octoling Splatfest night-mode toggle, map filter, log cap, UI label, and code_208 patcher."""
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
#include <string>
#include <vector>
#include <nx/offline_octo_splatfest.h>
#include <nx/offline_octo_round_ui.h>

static bool g_local_festival = false;
static std::vector<std::string> g_logs;

namespace nx {
bool local_festival_enabled() { return g_local_festival; }
void log(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_logs.emplace_back(buf);
}
}

static void reset(bool local_fest) {
    g_local_festival = local_fest;
    auto& svc = nx::offline_octo_splatfest_service();
    svc.override_state.store(-1, std::memory_order_release);
    std::lock_guard lock(svc.mutex);
    svc.octo_night_applied = 0;
    svc.plaza_night_applied = 0;
    svc.last_phase = 0;
    svc.toggle_logs = 0;
    svc.sky_logs = 0;
    g_logs.clear();
}

int main() {
    // 1. Default follows local_festival_enabled() == false.
    reset(false);
    assert(!nx::offline_octo_splatfest_match_enabled());
    assert(!nx::offline_octo_splatfest_should_apply_map(nullptr));
    assert(nx::offline_octo_splatfest_should_apply_map("Fld_Plaza00_Plz"));
    assert(!nx::offline_octo_splatfest_should_apply_map("Fld_SomeOther_Map"));
    for (const char* arena : nx::kOfflineOctoArenas) {
        assert(nx::offline_octo_splatfest_is_octo_arena(arena));
        assert(!nx::offline_octo_splatfest_should_apply_map(arena));
    }
    assert(!nx::offline_octo_splatfest_is_octo_arena("Fld_Plaza00_Plz"));
    assert(!nx::offline_octo_splatfest_is_octo_arena(nullptr));

    wchar_t ui[512]{};
    nx::OfflineOctoRoundSnapshot round{};
    round.owner = 1;
    round.attempt = 1;
    round.phase = nx::OfflineOctoRoundPhase::Playing;
    assert(nx::format_offline_octo_round(ui, 512, round));
    assert(std::wcsstr(ui, L"F1:Day") != nullptr);

    // 2. Toggle ON forces fest even when local_festival_enabled() == false.
    assert(nx::offline_octo_splatfest_toggle() == true);
    assert(nx::offline_octo_splatfest_match_enabled());
    assert(nx::offline_octo_splatfest_should_apply_map("Fld_Plaza00_Plz"));
    assert(!nx::offline_octo_splatfest_should_apply_map("Fld_SomeOther_Map"));
    for (const char* arena : nx::kOfflineOctoArenas) {
        assert(nx::offline_octo_splatfest_should_apply_map(arena));
    }
    assert(nx::format_offline_octo_round(ui, 512, round));
    assert(std::wcsstr(ui, L"F1:Fest") != nullptr);

    // 3. Toggle OFF forces day even when local_festival_enabled() == true.
    reset(true);
    assert(nx::offline_octo_splatfest_match_enabled());
    for (const char* arena : nx::kOfflineOctoArenas) {
        assert(nx::offline_octo_splatfest_should_apply_map(arena));
    }
    assert(nx::offline_octo_splatfest_toggle() == false);
    assert(!nx::offline_octo_splatfest_match_enabled());
    assert(nx::offline_octo_splatfest_should_apply_map("Fld_Plaza00_Plz"));
    for (const char* arena : nx::kOfflineOctoArenas) {
        assert(!nx::offline_octo_splatfest_should_apply_map(arena));
    }
    assert(nx::format_offline_octo_round(ui, 512, round));
    assert(std::wcsstr(ui, L"F1:Day") != nullptr);

    // 4. record_sky counts + 32-line log cap.
    reset(true);
    nx::offline_octo_splatfest_record_sky("Fld_Plaza00_Plz", 2u, true);
    nx::offline_octo_splatfest_record_sky("Fld_OctAmida01Hoko_OctMsn", 2u, true);
    nx::offline_octo_splatfest_record_sky("Fld_OctAmida01Hoko_OctMsn", 1u, false);
    nx::offline_octo_splatfest_record_sky("Fld_Other_Map", 2u, true);
    auto snap = nx::offline_octo_splatfest_snapshot();
    assert(snap.match_enabled);
    assert(snap.plaza_night_applied == 1u);
    assert(snap.octo_night_applied == 1u);
    assert(snap.last_phase == 2u);
    assert(g_logs.size() == 4u);
    assert(g_logs[1].find("octo_nights=1") != std::string::npos);

    for (int i = 0; i < 50; ++i) {
        nx::offline_octo_splatfest_record_sky("Fld_OctAmida01Hoko_OctMsn", 2u, true);
    }
    snap = nx::offline_octo_splatfest_snapshot();
    assert(snap.octo_night_applied == 51u);
    assert(g_logs.size() == 32u);

    // 5. Toggle log cap (max 64).
    reset(false);
    for (int i = 0; i < 80; ++i) {
        nx::offline_octo_splatfest_toggle();
    }
    assert(g_logs.size() == 64u);

    std::puts("PASS octo splatfest toggle, map filter, sky counts/log cap, UI label");
    return 0;
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    patcher = load('splatfest_patch', ROOT / 'v552/patch_offline_octo_splatfest.py')
    source = (ROOT / 'v552/build/mods/local-delivery-20261221/candidate-local-festival-day/code_208.cpp').read_text().replace('\r\n', '\n')

    def check_diff(before_text, after_text, allowed_fn):
        def bodies(text):
            return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
        before, after = bodies(before_text), bodies(after_text)
        assert before.keys() == after.keys()
        assert {name[5:] for name in before if before[name] != after[name]} == {allowed_fn}

    patched = patcher.patch_text(source)
    assert patcher.INCLUDE in patched
    assert patcher.BLOCK_ADAPTER in patched
    assert patcher.MAP_REPLACEMENT in patched
    assert patcher.SKY_REPLACEMENT in patched
    assert patcher.patch_text(patched) == patched, 'patch_offline_octo_splatfest.py not idempotent'
    check_diff(source, patched, '00A40AA4')

    for bad in (
        patched.replace(patcher.INCLUDE, '', 1),
        patched.replace(patcher.BLOCK_ADAPTER, '', 1),
        patched.replace(patcher.MAP_REPLACEMENT, patcher.MAP_TARGET, 1),
        patched.replace(patcher.SKY_REPLACEMENT, patcher.SKY_TARGET, 1),
        patched.replace(patcher.BLOCK_ADAPTER, patcher.BLOCK_ADAPTER * 2, 1),
        source.replace('c.x[30] = NXB + 0xa40b0cull; main_0032B238(c);', 'c.x[30] = NXB + 0xa40b0cull; main_0032B239(c);', 1),
    ):
        try:
            patcher.patch_text(bad)
        except ValueError:
            pass
        else:
            raise AssertionError('Accepted drifted/modified/partial code_208 splatfest patch')

    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    with tempfile.TemporaryDirectory(prefix='sp2-octo-splatfest-') as temp:
        cpp, exe = Path(temp) / 'splatfest.cpp', Path(temp) / 'splatfest.exe'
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
