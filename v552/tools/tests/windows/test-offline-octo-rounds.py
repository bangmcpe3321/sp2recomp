"""Check bounded attempt tracking and enabled adapters against original result/retry bodies."""
import argparse
import importlib.util
import json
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


patch = load('round_patch', ROOT / 'v552/patch_offline_octo_rounds.py')

CORE = r'''
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <nx/offline_octo_rounds.h>
using Event = nx::OfflineOctoRoundEvent;
using Phase = nx::OfflineOctoRoundPhase;
static unsigned logs;
namespace nx { void log(const char*, ...) { ++logs; } }
void other_unit_result(uint64_t owner);
int main() {
    nx::OfflineOctoRounds rounds;
    assert(!rounds.observe(1, Event::Progress));
    assert(!rounds.observe(0, Event::Constructed));
    assert(rounds.observe(1, Event::Constructed));
    assert(rounds.current().generation == 1);
    assert(!rounds.observe(1, Event::ResultWritten, 1));
    assert(rounds.observe(1, Event::Progress));
    assert(rounds.current().attempt == 1);
    assert(!rounds.observe(1, Event::Progress));
    assert(rounds.observe(1, Event::Death));
    assert(rounds.observe(1, Event::Respawn));
    assert(!rounds.observe(1, Event::Progress));
    assert(rounds.current().attempt == 1 && rounds.current().death_callbacks == 1);
    assert(rounds.current().respawn_callbacks == 1);
    assert(!rounds.observe(2, Event::Destroyed));
    assert(!rounds.observe(2, Event::ResultWritten, 1));
    assert(!rounds.observe(1, Event::ResultWritten, -1));
    assert(!rounds.observe(1, Event::ResultWritten, 3));
    assert(!rounds.observe(1, Event::Goal));
    assert(!rounds.observe(1, Event::RetryRequested));
    assert(rounds.observe(1, Event::ResultWritten, 1));
    assert(!rounds.observe(1, Event::ResultWritten, 1));
    assert(rounds.current().phase == Phase::Playing);
    assert(!rounds.observe(1, Event::ContinueMenu));
    assert(rounds.observe(1, Event::Goal));
    assert(!rounds.observe(1, Event::Goal));
    assert(!rounds.observe(1, Event::RetryRequested));
    assert(!rounds.observe(1, Event::ResultWritten, 0));
    assert(rounds.observe(1, Event::Progress));
    assert(rounds.current().attempt == 2 && rounds.history_size() == 1);
    assert(rounds.history(0)->result_kind == 1 && rounds.history(0)->phase == Phase::ResultReady);
    assert(rounds.observe(1, Event::ResultWritten, 0));
    assert(!rounds.observe(1, Event::Goal));
    assert(rounds.observe(1, Event::ContinueMenu));
    assert(rounds.observe(1, Event::RetryRequested));
    assert(!rounds.observe(1, Event::RetryRequested));
    assert(rounds.observe(1, Event::Progress));
    assert(rounds.current().attempt == 3);
    assert(rounds.observe(1, Event::Destroyed));
    assert(rounds.history_size() == 3 && rounds.history(2)->phase == Phase::Interrupted);
    assert(rounds.current().phase == Phase::Unbound);
    assert(!rounds.observe(1, Event::Destroyed));
    assert(rounds.observe(1, Event::Constructed));
    assert(rounds.current().generation == 2 && !rounds.current().attempt);
    assert(rounds.observe(1, Event::Progress));
    assert(rounds.current().attempt == 4);
    assert(rounds.observe(1, Event::ResultWritten, 0));
    assert(rounds.observe(1, Event::GameOverMenu));
    assert(rounds.observe(2, Event::Constructed));
    assert(rounds.current().owner == 2 && rounds.current().generation == 3);
    for (uint64_t index = 0; index < 1000; ++index) {
        assert(rounds.observe(2, Event::Progress));
        assert(rounds.observe(2, Event::ResultWritten, 2));
        assert(rounds.observe(2, Event::Goal));
    }
    assert(rounds.observe(2, Event::Destroyed));
    assert(rounds.history_size() == rounds.history_capacity);
    assert(!rounds.history(rounds.history_capacity));
    for (size_t index = 1; index < rounds.history_size(); ++index)
        assert(rounds.history(index)->attempt == rounds.history(index - 1)->attempt + 1);
    nx::offline_octo_round_record(0x1234, Event::Constructed);
    {
        nx::OfflineOctoRoundScope ignored(false, 0x1234, Event::Progress);
    }
    assert(nx::offline_octo_round_snapshot().phase == Phase::Waiting);
    try {
        nx::OfflineOctoRoundScope scope(true, 0x1234, Event::Progress);
        throw std::runtime_error("fixture callback failure");
    } catch (const std::runtime_error&) {}
    assert(nx::offline_octo_round_snapshot().phase == Phase::Waiting);
    {
        nx::OfflineOctoRoundScope scope(true, 0x1234, Event::Progress);
    }
    other_unit_result(0x1234);
    assert(nx::offline_octo_round_snapshot().result_kind == 2);
    assert(nx::offline_octo_round_snapshot().phase == Phase::Playing);
    {
        nx::OfflineOctoRoundScope scope(true, 0x1234, Event::Goal);
    }
    assert(nx::offline_octo_round_snapshot().phase == Phase::ResultReady);
    assert(logs == 4);
    std::printf("PASS round identity, paired results, retry/reentry, 1000 attempts, bounded history, unwind and cross-unit state; sizeof=%zu\n", sizeof(nx::OfflineOctoRounds));
}
'''

QUERY = r'''
#include <cstring>
#include <nx/offline_octo_rounds.h>
void main_000E24D0(nx::CPU& cpu) { std::memset(&cpu, 0x5a, sizeof cpu); cpu.x[0] = 15; }
namespace nx { void log(const char*, ...) {} }
'''
SETUP = r'''
    _putenv_s("NX_OFFLINE_OCTO", "1");
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");
    _putenv_s("RECOMPLAUNCHER_DATA", "fixture-isolated");
    nx::st<uint64_t>(NXB + 0x2cfcf88, NXB + 0x1400);
    nx::st<uint64_t>(NXB + 0x1400, NXB + 0x1500);
    nx::st<uint64_t>(NXB + 0x1550, NXB + 0x1600);
    std::strcpy(reinterpret_cast<char*>(NXB + 0x1600), "Fld_OctAmida01Hoko_OctMsn");
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    sources, patched = {}, {}
    for filename, functions in patch.FUNCTIONS.items():
        source = (args.generated_main / filename).read_text()
        result = patch.patch_text(source, filename)
        assert patch.patch_text(result, filename) == result
        clean = result.replace(patch.INCLUDE, '').replace(patch.RESULT_NOTICE, '')
        for event, digest in functions.values():
            clean = clean.replace(patch.adapter(event), '')
        assert source == clean
        def bodies(text):
            return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
        before, after = bodies(source), bodies(result)
        assert before.keys() == after.keys()
        assert {name[5:] for name in before if before[name] != after[name]} == set(functions)
        mutations = [result.replace(patch.INCLUDE, ''), result.replace(patch.INCLUDE, patch.INCLUDE * 2)]
        for event, digest in functions.values():
            mutations.extend([result.replace(patch.adapter(event), '', 1),
                              result.replace(patch.adapter(event), patch.adapter(event) * 2, 1)])
        if filename == 'code_312.cpp':
            mutations.extend([result.replace(patch.RESULT_NOTICE, ''),
                              result.replace(patch.RESULT_ANCHOR + patch.RESULT_NOTICE,
                                             patch.RESULT_NOTICE + patch.RESULT_ANCHOR)])
        for mutation in mutations:
            try:
                patch.patch_text(mutation, filename)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted modified/partial round adapter')
        sources[filename], patched[filename] = source, result
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-rounds-') as temp:
        temp = Path(temp)
        other = temp / 'other.cpp'
        other.write_text('#include <nx/offline_octo_rounds.h>\nvoid other_unit_result(uint64_t owner) { nx::offline_octo_round_record(owner, nx::OfflineOctoRoundEvent::ResultWritten, 2); }\n')
        def execute(name, text, extra=()):
            cpp, exe = temp / (name + '.cpp'), temp / (name + '.exe')
            cpp.write_text(text)
            result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
                wsl(cpp), *(wsl(path) for path in extra), '-o', wsl(exe)], text=True, capture_output=True)
            if result.returncode:
                raise SystemExit(result.stdout + result.stderr)
            env = {key: value for key, value in os.environ.items()
                   if not key.startswith('NX_') and key != 'RECOMPLAUNCHER_DATA'}
            subprocess.run([str(exe)], env=env, check=True)
        execute('rounds', CORE, [other])
        for name, function in [('result', '00F11258'), ('retry', '00F134BC')]:
            fixture = load('original_' + name, Path(__file__).with_name('test-offline-octo-' + name + '.py'))
            body = re.search(r'^void main_' + function + r'\(.*?^}\n', patched['code_312.cpp'], re.M | re.S)[0]
            text = fixture.FIXTURE.replace('BODY', body)
            if name == 'result':
                keys = '\n'.join('std::strcpy(reinterpret_cast<char*>(NXB + ' + hex(offset) + '), "' + key + '");'
                                 for offset, key in fixture.KEYS.items())
                text = text.replace('KEYS', keys)
                before = '        main_00F11258(cpu);'
                after = '''
        assert(nx::offline_octo_round_snapshot().phase == nx::OfflineOctoRoundPhase::Playing);
        assert(nx::offline_octo_round_snapshot().result_kind ==
               (prerequisites == 3 && stage != -1 ? clear_value : -1));
'''
            else:
                before = '        main_00F134BC(cpu);'
                after = '\n        assert(nx::offline_octo_round_snapshot().phase == nx::OfflineOctoRoundPhase::RetryPending);\n'
            seed = '''        nx::offline_octo_round_record(cpu.x[0], nx::OfflineOctoRoundEvent::Constructed);
        nx::offline_octo_round_record(cpu.x[0], nx::OfflineOctoRoundEvent::Progress);
'''
            if name == 'retry':
                seed += '''        nx::offline_octo_round_record(cpu.x[0], nx::OfflineOctoRoundEvent::ResultWritten, 0);
        nx::offline_octo_round_record(cpu.x[0], nx::OfflineOctoRoundEvent::ContinueMenu);
'''
            assert text.count(before) == 1
            text = text.replace(before, seed + before + after)
            text = text.replace('#define NXB NX_BASE', '#define NXB NX_BASE\n' + QUERY)
            text = text.replace('    unsigned cases = 0;', SETUP + '\n    unsigned cases = 0;')
            execute('enabled-' + name, text)
    print(json.dumps(dict(generated_functions_adapted=sum(map(len, patch.FUNCTIONS.values())),
        original_result_cases=768, original_retry_cases=960, game_started=False,
        standalone_matches_complete=False, native_round_tracking_live_verified=False)))


if __name__ == '__main__':
    main()
