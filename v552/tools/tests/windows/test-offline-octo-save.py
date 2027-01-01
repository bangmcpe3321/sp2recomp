"""Check verified save-commit observation with the actual patched tryCommit body."""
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
#include <thread>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/offline_octo_rounds.h>
#include <nx/offline_octo_round_ui.h>
#define NXB NX_BASE
static uint32_t commit_result = 0;
static unsigned commit_calls = 0, logs = 0;
namespace nx {
bool local_festival_enabled() { return false; }
void log(const char*, ...) { ++logs; }
void call(CPU& c, uint64_t target) { assert(target == 0x5555); (void)c; }
}
void main_01B08880(nx::CPU& c) { ++commit_calls; c.x[0] = commit_result; }
COMMIT_BODY
int main() {
    std::array<uint8_t, 0x200> stack{};
    std::array<uint8_t, 0x100> device{};
    std::array<uint64_t, 8> vtable{};
    vtable[3] = 0x5555;
    const char* mount = "saveMount:";
    auto ptr = [](auto& obj) { return reinterpret_cast<uint64_t>(obj.data()); };
    nx::st<uint64_t>(ptr(device) + 0x80, ptr(vtable));
    nx::st<uint64_t>(ptr(device) + 0x88, reinterpret_cast<uint64_t>(mount));
    _putenv_s("RECOMPLAUNCHER_DATA", "fixture-isolated");
    _putenv_s("NX_OFFLINE_OCTO", "1");
    using E = nx::OfflineOctoRoundEvent;
    using P = nx::OfflineOctoRoundPhase;
    using S = nx::OfflineOctoSaveState;
    auto reset = [&] {
        auto& svc = nx::offline_octo_round_service();
        svc.rounds = {};
        svc.emitted = 0;
        logs = commit_calls = 0;
    };
    auto call_commit = [&](uint32_t res) {
        commit_result = res;
        nx::CPU c{};
        for (unsigned i = 0; i < 32; ++i) c.x[i] = 0xabcd0000 + i;
        c.x[0] = ptr(device);
        c.x[31] = ptr(stack) + stack.size();
        const auto saved = c;
        main_0170D0D4(c);
        assert(uint32_t(c.x[0]) == uint32_t(res == 0));
        assert(nx::ld<uint32_t>(ptr(device) + 0x7c) == res);
        for (unsigned i = 19; i <= 28; ++i) assert(c.x[i] == saved.x[i]);
        assert(c.x[31] == saved.x[31]);
    };
    // 1. Parity across flag off/on and result codes.
    for (const char* flag : {"0", "1"}) {
        _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", flag);
        for (uint32_t res : {0u, 0x202u, 0xffffffffu}) {
            reset();
            call_commit(res);
            assert(nx::offline_octo_round_snapshot().save_state == S::Unverified);
        }
    }
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");
    const uint64_t owner = 0x4242;
    wchar_t text[512];
    // 2. Commit during Playing (before Goal).
    reset();
    nx::offline_octo_round_record(owner, E::Constructed);
    nx::offline_octo_round_record(owner, E::Progress);
    nx::offline_octo_save_requested(owner, true);
    assert(nx::offline_octo_round_snapshot().save_state == S::Requested);
    call_commit(0);
    assert(nx::offline_octo_round_snapshot().save_state == S::Committed);
    nx::offline_octo_round_record(owner, E::ResultWritten, 1);
    nx::offline_octo_round_record(owner, E::Goal);
    auto snap = nx::offline_octo_round_snapshot();
    assert(snap.phase == P::ResultReady && snap.save_state == S::Committed);
    assert(nx::format_offline_octo_round(text, 512, snap));
    assert(std::wcsstr(text, L"Clear result observed; save committed"));
    // 3. Commit during ResultReady (after Goal).
    reset();
    nx::offline_octo_round_record(owner, E::Constructed);
    nx::offline_octo_round_record(owner, E::Progress);
    nx::offline_octo_save_requested(owner, true);
    nx::offline_octo_round_record(owner, E::ResultWritten, 2);
    nx::offline_octo_round_record(owner, E::Goal);
    snap = nx::offline_octo_round_snapshot();
    assert(snap.save_state == S::Requested);
    assert(nx::format_offline_octo_round(text, 512, snap));
    assert(std::wcsstr(text, L"Goal result observed; save unverified"));
    call_commit(0);
    snap = nx::offline_octo_round_snapshot();
    assert(snap.save_state == S::Committed);
    assert(nx::format_offline_octo_round(text, 512, snap));
    assert(std::wcsstr(text, L"Goal result observed; save committed"));
    // 4. Commit failure.
    reset();
    nx::offline_octo_round_record(owner, E::Constructed);
    nx::offline_octo_round_record(owner, E::Progress);
    nx::offline_octo_save_requested(owner, true);
    nx::offline_octo_round_record(owner, E::ResultWritten, 1);
    nx::offline_octo_round_record(owner, E::Goal);
    call_commit(0x202);
    snap = nx::offline_octo_round_snapshot();
    assert(snap.save_state == S::Failed);
    assert(nx::format_offline_octo_round(text, 512, snap));
    assert(std::wcsstr(text, L"save failed"));
    // 5. Request rejected (SaveMgr busy): later commit must not mark Committed.
    reset();
    nx::offline_octo_round_record(owner, E::Constructed);
    nx::offline_octo_round_record(owner, E::Progress);
    nx::offline_octo_save_requested(owner, false);
    assert(nx::offline_octo_round_snapshot().save_state == S::Failed);
    call_commit(0);
    assert(nx::offline_octo_round_snapshot().save_state == S::Failed);
    // 6. Unrelated commit ignored.
    reset();
    nx::offline_octo_round_record(owner, E::Constructed);
    nx::offline_octo_round_record(owner, E::Progress);
    call_commit(0);
    assert(nx::offline_octo_round_snapshot().save_state == S::Unverified);
    // 7. History & next attempt reset.
    nx::offline_octo_save_requested(owner, true);
    call_commit(0);
    nx::offline_octo_round_record(owner, E::ResultWritten, 1);
    nx::offline_octo_round_record(owner, E::Goal);
    nx::offline_octo_round_record(owner, E::Progress);
    assert(nx::offline_octo_round_snapshot().save_state == S::Unverified);
    {
        auto& rounds = nx::offline_octo_round_service().rounds;
        assert(rounds.history_size() == 1);
        assert(rounds.history(0)->save_state == S::Committed);
    }
    // 8. Concurrency between ResultWritten/Goal and commit worker.
    for (unsigned i = 0; i < 100; ++i) {
        reset();
        nx::offline_octo_round_record(owner, E::Constructed);
        nx::offline_octo_round_record(owner, E::Progress);
        nx::offline_octo_save_requested(owner, true);
        std::thread worker([&] { call_commit(0); });
        nx::offline_octo_round_record(owner, E::ResultWritten, 1);
        nx::offline_octo_round_record(owner, E::Goal);
        worker.join();
        snap = nx::offline_octo_round_snapshot();
        assert(snap.phase == P::ResultReady && snap.save_state == S::Committed);
    }
    std::puts("PASS save-commit parity, Playing/ResultReady commits, failure/reject/unrelated, history reset and 100 concurrent races");
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    save_patch = load('save_patch', ROOT / 'v552/patch_offline_octo_save.py')
    rounds_patch = load('rounds_patch', ROOT / 'v552/patch_offline_octo_rounds.py')
    replay_patch = load('replay_patch', ROOT / 'v552/patch_offline_octo_replay.py')

    def check_diff(before_text, after_text, allowed_fn):
        def bodies(text):
            return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
        before, after = bodies(before_text), bodies(after_text)
        assert before.keys() == after.keys()
        assert {name[5:] for name in before if before[name] != after[name]} == {allowed_fn}

    # Test code_312.cpp against both pristine and rounds+replay-patched inputs.
    src312 = (args.generated / 'code_312.cpp').read_text()
    for base in (src312, replay_patch.patch_text(rounds_patch.patch_text(src312, 'code_312.cpp'))):
        patched312 = save_patch.patch_text(base, 'code_312.cpp')
        assert save_patch.patch_text(patched312, 'code_312.cpp') == patched312
        check_diff(base, patched312, save_patch.REQUEST_FN)
        for bad in (patched312.replace(save_patch.REQUEST_ENTRY, '', 1),
                    patched312.replace(save_patch.REQUEST_NOTICE, '', 1),
                    patched312.replace(save_patch.REQUEST_NOTICE, save_patch.REQUEST_NOTICE * 2, 1)):
            try:
                save_patch.patch_text(bad, 'code_312.cpp')
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted modified/partial code_312 save patch')

    # Test code_477.cpp.
    src477 = (args.generated / 'code_477.cpp').read_text()
    patched477 = save_patch.patch_text(src477, 'code_477.cpp')
    assert save_patch.patch_text(patched477, 'code_477.cpp') == patched477
    check_diff(src477, patched477, save_patch.COMMIT_FN)
    for bad in (patched477.replace(save_patch.COMMIT_NOTICE, '', 1),
                patched477.replace(save_patch.COMMIT_NOTICE, save_patch.COMMIT_NOTICE * 2, 1),
                patched477.replace(save_patch.INCLUDE, '', 1)):
        try:
            save_patch.patch_text(bad, 'code_477.cpp')
        except ValueError:
            pass
        else:
            raise AssertionError('Accepted modified/partial code_477 save patch')

    commit_body = re.search(r'^void main_' + save_patch.COMMIT_FN + r'\(.*?^}\n', patched477, re.M | re.S)[0]
    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    with tempfile.TemporaryDirectory(prefix='sp2-octo-save-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, exe = Path(temp) / 'save.cpp', Path(temp) / 'save.exe'
        cpp.write_text(FIXTURE.replace('COMMIT_BODY', commit_body))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)


if __name__ == '__main__':
    main()
