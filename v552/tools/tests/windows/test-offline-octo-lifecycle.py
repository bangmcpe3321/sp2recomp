"""Check bounded callback observation against original death/fall/respawn bodies."""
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
spec = importlib.util.spec_from_file_location('octo_lifecycle_patch', ROOT / 'v552/patch_offline_octo_lifecycle.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)

FIXTURE = r'''
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <thread>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/offline_octo_lifecycle.h>
#define NXB NX_BASE
static uint32_t mode;
static unsigned queries, emitted;
static bool fail_query, fail_log;
void main_000E24D0(nx::CPU& cpu) {
    ++queries;
    std::memset(&cpu, 0x5a, sizeof cpu);
    if (fail_query) throw std::runtime_error("query fixture");
    cpu.x[0] = mode;
}
namespace nx {
void log(const char* format, ...) {
    assert(std::strstr(format, "result/restart unverified"));
    ++emitted;
    if (fail_log) throw std::runtime_error("logging fixture");
}
}
BODIES
void progress_adapter(nx::CPU& c, bool fail) {
PROGRESS
    c.x[8] = 0x1234;
    if (fail) throw std::runtime_error("original callback fixture");
}
void goal_adapter(nx::CPU& c, bool fail) {
GOAL
    progress_adapter(c, fail);
}
int main() {
    using Event = nx::OfflineOctoCallback;
    nx::OfflineOctoLifecycleJournal journal;
    assert(!journal.record(0, Event::ProgressEntry));
    assert(!journal.record(1, static_cast<Event>(0)));
    for (size_t index = 0; index < journal.capacity; ++index) {
        const auto event = index % 2 ? Event::ProgressEntry : Event::RespawnEntry;
        assert(journal.record(0x100 + index % 3, event));
        assert(journal.size() == index + 1);
        assert(journal.data()[index].sequence == index + 1);
        assert(journal.data()[index].owner == 0x100 + index % 3);
        assert(journal.data()[index].callback == event);
    }
    const auto saved_journal = journal;
    for (unsigned index = 0; index < 10000; ++index)
        assert(!journal.record(1, Event::GoalEntry));
    assert(!std::memcmp(journal.data(), saved_journal.data(),
                        journal.capacity * sizeof(nx::OfflineOctoLifecycleEvent)));
    auto* image = VirtualAlloc(reinterpret_cast<void*>(NXB), 0x2cfe000,
                              MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(image == reinterpret_cast<void*>(NXB));
    std::array<unsigned char, 0x60> status{};
    std::array<unsigned char, 0xbf0> owner{}, expected_owner{};
    const auto owner_ptr = reinterpret_cast<uint64_t>(owner.data());
    const auto expected_ptr = reinterpret_cast<uint64_t>(expected_owner.data());
    uint64_t status_ptr = reinterpret_cast<uint64_t>(status.data());
    nx::st<uint64_t>(NXB + 0x2cfcf88, reinterpret_cast<uint64_t>(&status_ptr));
    nx::st<uint64_t>(status_ptr + 0x50,
        reinterpret_cast<uint64_t>("Fld_OctAmida01Hoko_OctMsn"));
    mode = 15;
    _putenv_s("RECOMPLAUNCHER_DATA", "fixture-isolated");
    _putenv_s("NX_OFFLINE_OCTO", "1");
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");
    nx::CPU cpu{};
    std::memset(&cpu, 0x69, sizeof cpu);
    cpu.x[0] = owner_ptr;
    auto before = cpu;
    queries = 0;
    fail_query = true;
    try { progress_adapter(cpu, false); assert(false); } catch (const std::runtime_error&) {}
    assert(!std::memcmp(&cpu, &before, sizeof cpu) && emitted == 0 && queries == 1);
    fail_query = false;
    try { goal_adapter(cpu, true); assert(false); } catch (const std::runtime_error&) {}
    assert(emitted == 0 && cpu.x[8] == 0x1234);
    goal_adapter(cpu, false);
    assert(emitted == 2);
    fail_log = true;
    progress_adapter(cpu, false);
    assert(emitted == 3);
    fail_log = false;
    const char* flags[] = {"", "0", "1"};
    const char* maps[] = {nullptr, "Fld_OctAmida01Hoko_OctMsn",
                         "Fld_OctForestBattle_OctMsn", "Fld_OctAmida01Hoko_OctMsnExtra"};
    using Callback = void (*)(nx::CPU&);
    const Callback original[] = {main_00F0C198, main_00F0C408, main_00F0C760};
    const Callback observed[] = {observed_00F0C198, observed_00F0C408, observed_00F0C760};
    unsigned cases = 0;
    for (const char* flag : flags)
    for (mode = 0; mode <= 22; ++mode)
    for (const char* map : maps)
    for (unsigned present = 0; present < 3; ++present)
    for (unsigned callback = 0; callback < 3; ++callback) {
        _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", flag);
        status_ptr = present == 2 ? reinterpret_cast<uint64_t>(status.data()) : 0;
        nx::st<uint64_t>(NXB + 0x2cfcf88,
            present ? reinterpret_cast<uint64_t>(&status_ptr) : 0);
        nx::st<uint64_t>(reinterpret_cast<uint64_t>(status.data()) + 0x50,
            reinterpret_cast<uint64_t>(map));
        const auto before_status = status;
        owner.fill(0xa5);
        expected_owner = owner;
        std::memset(&cpu, 0x69, sizeof cpu);
        cpu.x[0] = owner_ptr;
        auto expected_cpu = cpu;
        expected_cpu.x[0] = expected_ptr;
        original[callback](expected_cpu);
        expected_cpu.x[0] = owner_ptr;
        const auto emitted_before = emitted;
        queries = 0;
        observed[callback](cpu);
        const bool requested = !std::strcmp(flag, "1");
        const bool selected = requested && mode == 15 && present == 2 && map &&
            (!std::strcmp(map, maps[1]) || !std::strcmp(map, maps[2]));
        assert(queries == unsigned(requested));
        assert(emitted == emitted_before + unsigned(selected));
        assert(owner == expected_owner && status == before_status);
        assert(!std::memcmp(&cpu, &expected_cpu, sizeof cpu));
        ++cases;
    }
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");
    mode = 15;
    status_ptr = reinterpret_cast<uint64_t>(status.data());
    nx::st<uint64_t>(NXB + 0x2cfcf88, reinterpret_cast<uint64_t>(&status_ptr));
    for (const char* arena : nx::kOfflineOctoArenas) {
        nx::st<uint64_t>(status_ptr + 0x50, reinterpret_cast<uint64_t>(arena));
        assert(nx::offline_octo_lifecycle_selected(cpu, main_000E24D0));
    }
    for (const char* excluded : {"Fld_OctShowdown_OctMsn", "Fld_OctBomb_OctMsn",
                                 "Fld_OctInkBottle_OctMsn", "Fld_OctLastBoss06_OctMsn"}) {
        nx::st<uint64_t>(status_ptr + 0x50, reinterpret_cast<uint64_t>(excluded));
        assert(!nx::offline_octo_lifecycle_selected(cpu, main_000E24D0));
    }
    for (const char* invalid : {"yes", "-1", "10"}) {
        _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", invalid);
        try { progress_adapter(cpu, false); assert(false); } catch (const std::runtime_error&) {}
    }
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");
    _putenv_s("NX_OFFLINE_OCTO", "0");
    try { progress_adapter(cpu, false); assert(false); } catch (const std::runtime_error&) {}
    _putenv_s("NX_OFFLINE_OCTO", "1");
    for (unsigned invalid = 0; invalid < 2; ++invalid) {
        _putenv_s(invalid ? "NX_LAN_PEER" : "RECOMPLAUNCHER_DATA", invalid ? "127.0.0.1" : "");
        try { progress_adapter(cpu, false); assert(false); } catch (const std::runtime_error&) {}
        _putenv_s("RECOMPLAUNCHER_DATA", "fixture-isolated");
        _putenv_s("NX_LAN_PEER", "");
    }
    std::array<std::thread, 4> workers;
    for (auto& worker : workers) worker = std::thread([] {
        for (unsigned index = 0; index < 1000; ++index)
            nx::offline_octo_lifecycle_record(0x1234, Event::RespawnEntry);
    });
    for (auto& worker : workers) worker.join();
    assert(emitted == nx::OfflineOctoLifecycleJournal::capacity);
    assert(VirtualFree(image, 0, MEM_RELEASE));
    std::printf("PASS %u original-callback parity cases; bounded journal, nested returns, unwind, validation and concurrent cap; no live round proof\n", cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    source = (args.generated_main / 'code_311.cpp').read_text()
    patched = patch.patch_text(source)
    assert patch.patch_text(patched) == patched
    clean = patched.replace(patch.INCLUDE, '')
    for event, digest in patch.FUNCTIONS.values():
        clean = clean.replace(patch.adapter(event), '')
    assert clean == source
    def bodies(text):
        return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
    original, observed = bodies(source), bodies(patched)
    assert original.keys() == observed.keys()
    assert {name[5:] for name in original if original[name] != observed[name]} == set(patch.FUNCTIONS)
    mutations = [patched.replace(patch.INCLUDE, ''), patched.replace(patch.INCLUDE, patch.INCLUDE * 2)]
    for event, digest in patch.FUNCTIONS.values():
        mutations.extend([patched.replace(patch.adapter(event), ''),
                          patched.replace(patch.adapter(event), patch.adapter(event) * 2)])
    mutations.append(patched.replace('c.x[0],\n', 'uint64_t(0),\n', 1))
    for mutation in mutations:
        try:
            patch.patch_text(mutation)
        except ValueError:
            pass
        else:
            raise AssertionError('Accepted modified/partial observer')
    units = []
    for name in ('00F0C198', '00F0C408', '00F0C760'):
        units.append('void main_' + name + original['main_' + name])
        units.append('void observed_' + name + observed['main_' + name])
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-lifecycle-') as temp:
        cpp, exe = Path(temp) / 'lifecycle.cpp', Path(temp) / 'lifecycle.exe'
        cpp.write_text(FIXTURE.replace('BODIES', '\n'.join(units))
            .replace('PROGRESS', patch.adapter('ProgressEntry')).replace('GOAL', patch.adapter('GoalEntry')))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {key: value for key, value in os.environ.items()
               if not key.startswith('NX_') and key != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(exe)], env=env, check=True)
    print(json.dumps(dict(callback_sha256={name: data[1] for name, data in patch.FUNCTIONS.items()},
        full_progress_goal_executed=False, original_small_callbacks_executed=True,
        game_started=False, round_backend_complete=False)))


if __name__ == '__main__':
    main()
