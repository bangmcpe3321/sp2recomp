"""Test the local delivery boundary and exact generated patch; never boot the game."""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('generated_main', type=Path)
args = parser.parse_args()
spec = importlib.util.spec_from_file_location('patch_local', root / 'patch_local_festival.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)
source = (args.generated_main / 'code_055.cpp').read_text()
changed = patch.patch_text(source)
assert patch.patch_text(changed) == changed
assert changed.replace(patch.INCLUDE, '').replace(patch.ADAPTER, '').replace(patch.LIST_ADAPTER, '') == source
def bodies(text):
    return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
before, after = bodies(source), bodies(changed)
assert before.keys() == after.keys()
assert {name for name in before if before[name] != after[name]} == {patch.FUNCTION, patch.LIST_FUNCTION}
for malformed in [changed.replace(patch.ADAPTER, ''), changed.replace(patch.INCLUDE, ''),
                  changed.replace(patch.ADAPTER, patch.ADAPTER * 2),
                  changed.replace(patch.LIST_ADAPTER, ''),
                  source.replace('void ' + patch.FUNCTION, 'void main_00327E04', 1)]:
    try:
        patch.patch_text(malformed)
    except ValueError:
        pass
    else:
        raise AssertionError('Accepted modified/partial patch')
parent_source = (args.generated_main / 'code_418.cpp').read_text()
parent_changed = patch.patch_text(parent_source)
assert patch.patch_text(parent_changed) == parent_changed
assert parent_changed.replace(patch.INCLUDE + patch.ENTRY_INCLUDE, '').replace(patch.ENTRY_ADAPTER, '') == parent_source
assert {name for name in bodies(parent_source) if bodies(parent_source)[name] != bodies(parent_changed)[name]} == {patch.ENTRY_FUNCTION}
for malformed in [parent_changed.replace(patch.ENTRY_ADAPTER, ''),
                  parent_changed.replace(patch.INCLUDE + patch.ENTRY_INCLUDE, ''),
                  parent_changed.replace(patch.ENTRY_ADAPTER, patch.ENTRY_ADAPTER * 2)]:
    try:
        patch.patch_text(malformed)
    except ValueError:
        pass
    else:
        raise AssertionError('Accepted malformed parent patch')
entry_body = 'void ' + patch.ENTRY_FUNCTION + bodies(parent_changed)[patch.ENTRY_FUNCTION]
ENTRY_FIXTURE = r'''
#include <nx/runtime.h>
#include <nx/local_festival.h>
#include <array>
#include <cassert>
#include <stdexcept>
static std::array<uint8_t, 0x2cfe000> image{};
#define NXB reinterpret_cast<uint64_t>(image.data())
static nx::CPU saved;
static uint64_t parent, festival;
static unsigned loads, validations, phases, predicates, sleeps, online;
static bool load_ok, valid_ok, fail_load;
void main_00324ABC(nx::CPU& c) {
    assert(c.x[0] == festival); ++loads;
    c.x[0] = load_ok; c.x[19] = 42; c.v[8].u64[0] = 123;
    if (fail_load) throw std::runtime_error("synthetic loader failure");
}
void main_00326E60(nx::CPU& c) { assert(c.x[0] == festival); ++validations; }
void main_0032704C(nx::CPU& c) { assert(c.x[0] == festival); ++phases; }
void main_0032420C(nx::CPU& c) { assert(c.x[0] == festival); ++predicates; c.x[0] = valid_ok; }
void main_019F8578(nx::CPU& c) {
    auto expected = saved; expected.x[0] = parent; expected.x[1] = 0;
    assert(std::memcmp(&c, &expected, sizeof(c)) == 0); ++sleeps;
}
void main_019F33C8(nx::CPU& c) { ++online; c.x[0] = 0x1234; }
void main_01948E00(nx::CPU& c) { assert(c.x[0] == 0x1234 && c.x[1] == 0); ++online; }
void main_0194962C(nx::CPU&) { assert(false); }
void main_0195AFBC(nx::CPU&) { assert(false); }
void main_019F286C(nx::CPU&) { assert(false); }
void main_0032A0D0(nx::CPU&) { assert(false); }
BODY
void run_local_entry_checks() {
    std::array<uint8_t, 0x90> owner{};
    std::array<uint8_t, 0x2df0> resource{};
    std::array<uint64_t, 9> manager{};
    std::array<uint8_t, 0x400> stack{};
    parent = reinterpret_cast<uint64_t>(owner.data()); festival = reinterpret_cast<uint64_t>(resource.data());
    uint64_t manager_pointer = reinterpret_cast<uint64_t>(manager.data());
    nx::st<uint64_t>(NXB + 0x2cfd5e8, reinterpret_cast<uint64_t>(&manager_pointer));
    manager[7] = festival;
    nx::st<uint64_t>(parent + 0x60, 1);
    for (auto offset : {0x2d58, 0x2d90, 0x2d98}) nx::st<uint64_t>(festival + offset, 1);
    saved = {};
    for (unsigned i = 0; i < 32; ++i) saved.x[i] = 0x12340000 + i;
    saved.x[0] = parent; saved.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
    const auto owner_before = owner; const auto resource_before = resource;
    for (bool loaded : {false, true}) for (bool valid : {false, true}) {
        load_ok = loaded; valid_ok = valid;
        loads = validations = phases = predicates = sleeps = online = 0;
        auto c = saved; main_0142B3FC(c);
        assert(loads == 1 && validations == unsigned(loaded) && phases == unsigned(loaded));
        assert(predicates == unsigned(loaded) && sleeps == 1 && online == 0);
        assert(owner == owner_before && resource == resource_before);
    }
    fail_load = true;
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto c = saved; bool rejected = false;
        try { main_0142B3FC(c); } catch (const std::runtime_error&) { rejected = true; }
        assert(rejected && std::memcmp(&c, &saved, sizeof(c)) == 0);
    }
    fail_load = false;
    nx::st<uint64_t>(festival + 0x2d98, 0);
    auto c = saved; bool rejected = false;
    try { main_0142B3FC(c); } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected && std::memcmp(&c, &saved, sizeof(c)) == 0);
    nx::st<uint64_t>(festival + 0x2d98, 1);
    _putenv_s("NX_LOCAL_SPLATFEST", "0");
    online = 0; c = saved; main_0142B3FC(c); assert(online == 2);
    _putenv_s("NX_LOCAL_SPLATFEST", "1");
    std::puts("PASS local parent entry order, failure handling, CPU restoration and unchanged disabled network path");
}
'''.replace('BODY', entry_body)
processes = subprocess.check_output(['powershell', '-NoProfile', '-Command',
    "Get-Process | Where-Object { $_.ProcessName -match 'sp2-v552|pipeline-native-driver' } | Select-Object -ExpandProperty Id"], text=True)
if processes.strip():
    raise SystemExit('Close the active game normally before compiling; no process was stopped.')
def wsl(path):
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]
scratch = Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode'
with tempfile.TemporaryDirectory(prefix='sp2-local-festival-', dir=scratch) as directory:
    binary = Path(directory) / 'local-festival-test.exe'
    entry = Path(directory) / 'entry.cpp'
    entry.write_text(ENTRY_FIXTURE)
    result = subprocess.run(['wsl', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
        '-std=c++20', '-O1', '-static', '-I' + wsl(root / 'runtime/include'),
        '-I' + wsl(root / 'runtime/src'), wsl(Path(__file__).with_name('local-festival-test.cpp')), wsl(entry),
        '-lbcrypt', '-o', wsl(binary)], capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('NX_') and k.upper() != 'RECOMPLAUNCHER_DATA'}
    data = Path(directory) / 'delivery'; data.mkdir()
    env['NX_BCAT_ROOT'] = str(data)
    subprocess.run([str(binary), 'fixture'], env=env, check=True, timeout=30)
    outside = Path(directory) / 'outside'; outside.mkdir()
    (outside / 'secret').write_bytes(b'never exposed')
    link = data / 'escape'
    subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(outside)], check=True, capture_output=True)
    try:
        subprocess.run([str(binary), 'escape'], env=env, check=True, timeout=30)
    finally:
        os.rmdir(link)
print('PASS exact local-reader patch scope, idempotence and malformed-patch rejection')
