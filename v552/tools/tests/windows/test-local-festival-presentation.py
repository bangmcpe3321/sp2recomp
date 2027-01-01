"""Execute private presentation selectors, without game boot or GPU access."""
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
args = parser.parse_args()
spec = importlib.util.spec_from_file_location('presentation_patch', root / 'patch_local_festival_presentation.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)
source = (args.generated_main / 'code_401.cpp').read_text()
caller = re.search(r'^void main_01206070\(.*?^}\n',
                   (args.generated_main / 'code_372.cpp').read_text(), re.M | re.S)[0]
assert hashlib.sha256(caller.encode()).hexdigest() == '107f5dfd92e188db4d98ce9b7ba8c95032ea11b511d2fb5849fa9768993efb8c'
assert caller.count('c.x[30] = NXB + 0x120618cull; main_0135A334(c);') == 1
changed = patch.patch_text(source)
assert patch.patch_text(changed) == changed
clean = changed.replace(patch.INCLUDE, '')
for name in patch.FUNCTIONS:
    clean = clean.replace(patch.adapter(name), '')
assert clean == source
def bodies(text):
    return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M | re.S))
before, after = bodies(source), bodies(changed)
assert before.keys() == after.keys()
assert {n for n in before if before[n] != after[n]} == set(patch.FUNCTIONS)
assert set(patch.FUNCTIONS) == {'main_0135A398', 'main_0135A404'}
assert before['main_0135A334'] == after['main_0135A334']
assert hashlib.sha256(('void main_0135A334' + before['main_0135A334']).encode()).hexdigest() == '4d3e4adae2629dcbe14733d033129ae52c69a59f5febff811a5f2f2944a3d675'
for malformed in [changed.replace(patch.INCLUDE, ''),
                  changed.replace(patch.adapter('main_0135A398'), ''),
                  changed.replace(patch.adapter('main_0135A404'), patch.adapter('main_0135A404') * 2),
                  source.replace('void main_0135A398', 'void main_0135A39C', 1)]:
    try:
        patch.patch_text(malformed)
    except ValueError:
        pass
    else:
        raise AssertionError('Accepted partial/modified presentation patch')
real = []
helpers = bodies((args.generated_main / 'code_055.cpp').read_text())
for name, digest in {
    'main_0032420C': 'dcf16277924a5180a2025437e3b4e8b4e71e787d9f3884e32c08048c3a740d89',
    'main_00324204': '63b1672af97668a6875b2bb93775e43b8ec05cddbd5da2b5e6e0b6900cc7e9e0',
    'main_00324438': 'ac0c1ae5b2b9d57963e41718f5c0e8770159f974d9191d84d652162d2081f632',
}.items():
    body = 'void ' + name + helpers[name]
    assert hashlib.sha256(body.encode()).hexdigest() == digest
    real.append(body)

fixture = r'''
#include <nx/runtime.h>
#include <nx/local_festival.h>
#include <nx/festival_delivery_trace.h>
#include <array>
#include <cassert>
#include <cstring>
#include <cstdio>
static std::array<uint8_t, 0x2cfe000> image{};
#define NXB reinterpret_cast<uint64_t>(image.data())
static bool local, blocked, active;
static uint32_t original_type;
static unsigned online_calls;
namespace nx {
bool local_festival_enabled() { return local; }
void log(const char*, ...) {}
}
void main_0032B238(nx::CPU& c) { ++online_calls; c.x[0] = blocked; }
void main_0032A778(nx::CPU& c) { ++online_calls; c.x[0] = active; }
void main_0032AFB0(nx::CPU& c) { ++online_calls; c.x[0] = original_type; }
void main_0032B02C(nx::CPU& c) { ++online_calls; c.x[0] = uint32_t(c.x[0]) == original_type; }
BODY
int main() {
    std::array<uint8_t, 0x2df0> resource{};
    std::array<uint64_t, 9> manager{};
    std::array<uint8_t, 0x1430> status{};
    std::array<uint8_t, 0x400> stack{};
    uint64_t manager_pointer = reinterpret_cast<uint64_t>(manager.data());
    uint64_t status_pointer = reinterpret_cast<uint64_t>(status.data());
    nx::st<uint64_t>(NXB + 0x2cfd5e8, reinterpret_cast<uint64_t>(&manager_pointer));
    nx::st<uint64_t>(NXB + 0x2cfcf88, reinterpret_cast<uint64_t>(&status_pointer));
    unsigned cases = 0;
    local = true;
    for (bool manager_present : {false, true}) for (bool resource_present : {false, true})
    for (bool valid : {false, true}) for (uint32_t phase : {0u, 1u, 2u, 3u, 0xffffffffu})
    for (uint32_t type : {0u, 1u, 2u, 5u, 0xffffffffu}) for (uint32_t request : {0u, 2u, 5u, 0xffffffffu}) {
        manager_pointer = manager_present ? reinterpret_cast<uint64_t>(manager.data()) : 0;
        manager[7] = resource_present ? reinterpret_cast<uint64_t>(resource.data()) : 0;
        nx::st<uint8_t>(reinterpret_cast<uint64_t>(resource.data()) + 0x2d64, valid);
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(resource.data()) + 0x2d60, phase);
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(resource.data()) + 0x2de0, type);
        const auto owner_before = resource; const auto manager_before = manager;
        const bool available = manager_present && resource_present && valid && phase == 2;
        nx::CPU saved{};
        std::memset(&saved, 0x5a, sizeof(saved));
        saved.x[0] = 4; saved.x[1] = request;
        saved.x[30] = NXB + 0x120618cull;
        saved.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
        auto c = saved; online_calls = 0;
        auto expected = saved;
        main_0135A398(c);
        expected.x[0] = available ? type : 0xffffffffu;
        assert(std::memcmp(&c, &expected, sizeof(c)) == 0 && online_calls == 0);
        c = saved; main_0135A404(c);
        expected.x[0] = available && type == request;
        assert(std::memcmp(&c, &expected, sizeof(c)) == 0 && online_calls == 0);
        assert(resource == owner_before && manager == manager_before);
        ++cases;
    }
    // All boolean calls, including every call in both crashed binding paths,
    // must retain original eligibility even when local resources are active.
    local = true;
    manager_pointer = reinterpret_cast<uint64_t>(manager.data());
    manager[7] = reinterpret_cast<uint64_t>(resource.data());
    nx::st<uint8_t>(reinterpret_cast<uint64_t>(resource.data()) + 0x2d64, 1);
    nx::st<uint32_t>(reinterpret_cast<uint64_t>(resource.data()) + 0x2d60, 2);
    for (uint64_t lr : {0x120618cull, 0xf4bb10ull, 0xf4bb74ull, 0xf4bc88ull, 0xf4be20ull, 0ull})
    for (uint32_t context : {0u, 2u, 4u, 7u})
    for (uint32_t state : {0u, 9u}) for (bool deny : {false, true}) for (bool running : {false, true}) {
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(status.data()) + 0x1428, state);
        blocked = deny; active = running;
        const bool direct = state == 9 && uint32_t(context - 2) <= 6;
        const auto resource_before = resource;
        nx::CPU c{}; c.x[0] = context; c.x[30] = NXB + lr;
        c.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
        online_calls = 0; main_0135A334(c);
        assert(c.x[0] == unsigned(direct || (!blocked && active)));
        assert((direct && online_calls == 0) || (!direct && online_calls > 0));
        assert(resource == resource_before);
        ++cases;
    }
    local = false;
    for (uint32_t state : {0u, 9u}) for (uint32_t context : {0u, 2u, 7u, 8u, 9u})
    for (bool deny : {false, true}) for (bool running : {false, true})
    for (uint32_t request : {2u, 5u}) {
        nx::st<uint32_t>(reinterpret_cast<uint64_t>(status.data()) + 0x1428, state);
        blocked = deny; active = running; original_type = 5;
        const bool direct = state == 9 && uint32_t(context - 2) <= 6;
        const bool available = direct || (!blocked && active);
        nx::CPU c{}; c.x[0] = context; c.x[1] = request;
        c.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
        online_calls = 0; main_0135A398(c);
        assert(c.x[0] == (available ? original_type : 0xffffffffu) && online_calls > 0);
        c = {}; c.x[0] = context; c.x[1] = request;
        c.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
        online_calls = 0; main_0135A404(c);
        assert(c.x[0] == unsigned(available && request == original_type) && online_calls > 0);
        c = {}; c.x[0] = context; c.x[30] = NXB + 0x120618cull;
        c.x[31] = reinterpret_cast<uint64_t>(stack.data() + stack.size());
        online_calls = 0; main_0135A334(c);
        assert(c.x[0] == unsigned(available));
        assert((direct && online_calls == 0) || (!direct && online_calls > 0));
        ++cases;
    }
    std::printf("PASS %u local/disabled selector cases, original resource validity/phase, full CPU restoration, no local online calls\n", cases);
}
'''.replace('BODY', '\n'.join(real + ['void main_0135A334' + before['main_0135A334']] + ['void ' + name + after[name] for name in patch.FUNCTIONS]))
processes = subprocess.check_output(['powershell', '-NoProfile', '-Command',
    "Get-Process | Where-Object { $_.ProcessName -match 'sp2-v552|pipeline-native-driver' } | Select-Object -ExpandProperty Id"], text=True)
if processes.strip():
    raise SystemExit('Close the game normally before compiling; no process was stopped.')
def wsl(path):
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]
with tempfile.TemporaryDirectory(prefix='sp2-festival-presentation-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as directory:
    cpp = Path(directory) / 'test.cpp'; cpp.write_text(fixture)
    binary = Path(directory) / 'test.exe'
    result = subprocess.run(['wsl', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
        '-std=c++20', '-O1', '-static', '-I' + wsl(root / 'runtime/include'), wsl(cpp), '-o', wsl(binary)],
        capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(result.stdout + result.stderr)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('NX_') and k.upper() != 'RECOMPLAUNCHER_DATA'}
    for flag in ['0', '1']:
        subprocess.run([str(binary)], env={**env, 'NX_FESTIVAL_DELIVERY_TRACE': flag}, check=True, timeout=30)
print('PASS exact two-selector patch scope, original lighting boolean at every call site, idempotence and malformed-patch rejection; no game launched')
