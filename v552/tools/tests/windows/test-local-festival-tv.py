"""Execute the original TV suffix-load path and its narrowly scoped adapter."""
import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('generated_main', type=Path)
parser.add_argument('model_directory', type=Path)
args = parser.parse_args()
spec = importlib.util.spec_from_file_location('tv_patch', root / 'patch_local_festival_tv.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)
source = (args.generated_main / 'code_286.cpp').read_text()
changed = patch.patch_text(source)
assert patch.patch_text(changed) == changed
assert changed.replace(patch.INCLUDE, '').replace(patch.ADAPTER, '') == source
def bodies(text):
    return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
before, after = bodies(source), bodies(changed)
assert before.keys() == after.keys()
assert {n for n in before if before[n] != after[n]} == {patch.FUNCTION}
for text in [changed.replace(patch.INCLUDE, ''), changed.replace(patch.ADAPTER, patch.ADAPTER * 2),
             source.replace('void main_00DDE270', 'void main_00DDE274', 1)]:
    try:
        patch.patch_text(text)
    except ValueError:
        pass
    else:
        raise AssertionError('Accepted malformed TV patch')
helpers = bodies((args.generated_main / 'code_055.cpp').read_text())
real = []
for name, digest in {
    'main_0032420C': 'dcf16277924a5180a2025437e3b4e8b4e71e787d9f3884e32c08048c3a740d89',
    'main_00324204': '63b1672af97668a6875b2bb93775e43b8ec05cddbd5da2b5e6e0b6900cc7e9e0',
}.items():
    body = 'void ' + name + helpers[name]
    assert hashlib.sha256(body.encode()).hexdigest() == digest
    real.append(body)
for name in ['Obj_PlazaTVA', 'Obj_PlazaTVB', 'Obj_PlazaTVC']:
    assert (args.model_directory / (name + '.Nin_NX_NVN.szs')).is_file()
    assert (args.model_directory / (name + '_fes.Nin_NX_NVN.szs')).is_file()
assert not (args.model_directory / 'Obj_PlazaTVA_anim.Nin_NX_NVN.szs').exists()
assert not (args.model_directory / 'Obj_PlazaTVB_anim.Nin_NX_NVN.szs').exists()

fixture = r'''
#include <nx/runtime.h>
#include <nx/local_festival.h>
#include <nx/festival_delivery_trace.h>
#include <array>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <string>
static std::array<uint8_t, 0x2cfe000> image{};
#define NXB reinterpret_cast<uint64_t>(image.data())
static bool local, original_active;
static const char* model;
static unsigned query_calls, loads;
static std::string suffix;
struct Stop {};
namespace nx {
bool local_festival_enabled() { return local; }
void log(const char*, ...) {}
void call(CPU& c, uint64_t target) {
    assert(target == 123 && c.x[0]); c.x[0] = reinterpret_cast<uint64_t>(model);
}
}
void main_0135A334(nx::CPU& c) { assert(c.x[0] == 4); ++query_calls; c.x[0] = original_active; }
void main_0171FAC0(nx::CPU&) { assert(false); }
void main_01723AD0(nx::CPU& c) {
    auto data = nx::ld<uint64_t>(c.x[0] + 8); *reinterpret_cast<char*>(data) = 0;
}
void main_01723BD8(nx::CPU& c) {
    assert(c.x[2] == reinterpret_cast<uint64_t>(model));
    const auto format = reinterpret_cast<const char*>(c.x[1]);
    assert(std::strcmp(format, "%s_fes") == 0 || std::strcmp(format, "%s_anim") == 0);
    auto data = nx::ld<uint64_t>(c.x[0] + 8);
    assert(nx::ld<uint32_t>(c.x[0] + 16) == 64);
    std::snprintf(reinterpret_cast<char*>(data), 64, format, model);
}
void main_0196EA8C(nx::CPU& c) {
    const auto name = reinterpret_cast<const char*>(nx::ld<uint64_t>(c.x[1] + 8));
    if (++loads == 1) { assert(std::strcmp(name, model) == 0); return; }
    assert(loads == 2); suffix = name; throw Stop{};
}
void main_017DD4E4(nx::CPU&) { assert(false); }
void main_017E0988(nx::CPU&) { assert(false); }
void main_0010EFC8(nx::CPU&) { assert(false); }
void main_017DDEEC(nx::CPU&) { assert(false); }
BODY
int main() {
    std::array<uint8_t, 0x2df0> festival{};
    std::array<uint64_t, 9> manager{};
    std::array<uint64_t, 128> vtable{};
    std::array<uint8_t, 0x680> owner{};
    std::array<uint8_t, 0x400> stack{};
    uint64_t manager_pointer = reinterpret_cast<uint64_t>(manager.data());
    nx::st<uint64_t>(NXB + 0x2cfd5e8, reinterpret_cast<uint64_t>(&manager_pointer));
    uint64_t empty = 0; nx::st<uint64_t>(NXB + 0x2cfcf80, reinterpret_cast<uint64_t>(&empty));
    vtable[0x3e0 / 8] = 123;
    nx::st<uint64_t>(reinterpret_cast<uint64_t>(owner.data()), reinterpret_cast<uint64_t>(vtable.data()));
    std::strcpy(reinterpret_cast<char*>(image.data() + 0x24567c6), "%s_fes");
    std::strcpy(reinterpret_cast<char*>(image.data() + 0x24567cd), "%s_anim");
    unsigned cases = 0;
    for (bool enabled : {false, true}) for (bool present : {false, true})
    for (bool valid : {false, true}) for (uint32_t phase : {0u, 1u, 2u, 3u, 0xffffffffu})
    for (bool active : {false, true})
    for (const char* name : {"Obj_PlazaTVA", "Obj_PlazaTVB", "Obj_PlazaTVC", "Obj_PlazaTVAX", "Player00"}) {
        local = enabled; original_active = active; model = name;
        manager[7] = present ? reinterpret_cast<uint64_t>(festival.data()) : 0;
        nx::st<uint8_t>(reinterpret_cast<uint64_t>(festival.data()) + 0x2d64, valid);
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(festival.data()) + 0x2d60, phase);
        const auto owner_before = owner; const auto resource_before = festival;
        const auto manager_before = manager;
        nx::CPU c{}; c.x[0] = reinterpret_cast<uint64_t>(owner.data());
        c.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
        query_calls = loads = 0;
        try { main_00DDE270(c); assert(false); } catch (const Stop&) {}
        const bool tv = std::strcmp(name, "Obj_PlazaTVA") == 0 || std::strcmp(name, "Obj_PlazaTVB") == 0 || std::strcmp(name, "Obj_PlazaTVC") == 0;
        const bool use_fes = active || (local && present && valid && phase == 2 && tv);
        assert(suffix == std::string(name) + (use_fes ? "_fes" : "_anim"));
        assert(query_calls == 1 && loads == 2);
        assert(owner == owner_before && festival == resource_before && manager == manager_before);
        ++cases;
    }
    std::printf("PASS %u exact TV suffix-load paths; original predicate called once, non-TV/disabled/inactive paths unchanged; resource loading is a stand-in\n", cases);
}
'''.replace('BODY', '\n'.join(real + ['void ' + patch.FUNCTION + after[patch.FUNCTION]]))
processes = subprocess.check_output(['powershell', '-NoProfile', '-Command',
    "Get-Process | Where-Object { $_.ProcessName -match 'sp2-v552|pipeline-native-driver' } | Select-Object -ExpandProperty Id"], text=True)
if processes.strip():
    raise SystemExit('Close the game normally before compiling; no process was stopped.')
def wsl(path):
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]
with tempfile.TemporaryDirectory(prefix='sp2-festival-tv-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as directory:
    cpp = Path(directory) / 'test.cpp'; cpp.write_text(fixture)
    binary = Path(directory) / 'test.exe'
    result = subprocess.run(['wsl', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
        '-std=c++20', '-O1', '-static', '-I' + wsl(root / 'runtime/include'), wsl(cpp), '-o', wsl(binary)], capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('NX_') and k.upper() != 'RECOMPLAUNCHER_DATA'}
    for flag in ['0', '1']:
        subprocess.run([str(binary)], env={**env, 'NX_FESTIVAL_DELIVERY_TRACE': flag}, check=True, timeout=30)
print('PASS private one-body scope, strict SHA/idempotence guards and actual base/festival model inventory; no game launched')
