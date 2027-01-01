"""Execute original ContinueMenu update with explicit UI/context/scheduler boundaries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
DIGEST = 'ad28e78df3dac19e17e3644bcad09c11d1679a6c2a3b902eec54869b94095f9a'
FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/cpu.h>
#define NXB NX_BASE
static uint64_t owner_ptr, context_ptr, expected_context;
static bool compatible, accepted, has_context;
static unsigned context_calls, type_calls;
static std::vector<unsigned> actions;
void main_00A0DC98(nx::CPU& cpu) {
    assert(cpu.x[0] == 0x123400);
    ++context_calls;
    cpu.x[0] = has_context ? context_ptr : 0;
}
namespace nx {
void call(CPU& cpu, uint64_t target) {
    assert(target == NXB + 0x100 && cpu.x[0] == context_ptr);
    assert(cpu.x[1] == NXB + 0x1300);
    ++type_calls;
    cpu.x[0] = compatible ? 1 : 0;
}
}
void main_00A1DB50(nx::CPU& cpu) {
    assert(cpu.x[0] == owner_ptr && cpu.x[1] == 7 && cpu.x[2] == 1);
    actions.push_back(7);
}
void main_012BFC60(nx::CPU& cpu) { assert(cpu.x[0] == expected_context); actions.push_back(10); }
void main_012C0128(nx::CPU& cpu) { assert(cpu.x[0] == expected_context); actions.push_back(11); }
void main_012BFCFC(nx::CPU& cpu) {
    assert(cpu.x[0] == expected_context); actions.push_back(20); cpu.x[0] = accepted ? 1 : 0;
}
void main_012C0190(nx::CPU& cpu) {
    assert(cpu.x[0] == expected_context); actions.push_back(21); cpu.x[0] = accepted ? 1 : 0;
}
void main_00F134BC(nx::CPU& cpu) { assert(cpu.x[0] == owner_ptr); actions.push_back(30); }
void main_01B06B60(nx::CPU&) { assert(false); }
void main_01B06B70(nx::CPU&) { assert(false); }
BODY
int main() {
    auto* image = VirtualAlloc(reinterpret_cast<void*>(NXB), 0x2d00000,
                              MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(image == reinterpret_cast<void*>(NXB));
    auto address = [](const auto& object) { return reinterpret_cast<uint64_t>(object.data()); };
    std::array<unsigned char, 0xc00> owner{};
    std::array<unsigned char, 0x100> stack{};
    std::array<uint64_t, 3> table{};
    std::array<uint64_t, 1> context{};
    uint64_t context_slot = 0x123400;
    uint8_t initialized = 1;
    owner_ptr = address(owner);
    context_ptr = address(context);
    context[0] = address(table);
    table[2] = NXB + 0x100;
    nx::st<uint64_t>(NXB + 0x2cfd910, reinterpret_cast<uint64_t>(&context_slot));
    nx::st<uint64_t>(NXB + 0x2cfea50, reinterpret_cast<uint64_t>(&initialized));
    nx::st<uint64_t>(NXB + 0x2cfea60, NXB + 0x1300);
    int32_t stage_id;
    unsigned cases = 0;
    for (uint32_t tick : {0u, 1u, 2u, 3u, 4u, 10u})
    for (int32_t stage : {-1, 0, 85, 86, 92, 93, 94})
    for (unsigned present = 0; present < 2; ++present)
    for (unsigned context_present = 0; context_present < 2; ++context_present)
    for (unsigned compatible_value = 0; compatible_value < 2; ++compatible_value)
    for (unsigned accepted_value = 0; accepted_value < 2; ++accepted_value) {
        owner.fill(0xa5);
        stage_id = stage;
        nx::st<uint32_t>(owner_ptr + 0x3dc, tick);
        nx::st<uint64_t>(owner_ptr + 0x538, present ? reinterpret_cast<uint64_t>(&stage_id) : 0);
        has_context = context_present;
        compatible = compatible_value;
        accepted = accepted_value;
        expected_context = has_context && compatible ? context_ptr : 0;
        const auto before_owner = owner;
        const auto before_context = context;
        context_calls = type_calls = 0; actions.clear();
        nx::CPU cpu{};
        std::memset(&cpu, 0x69, sizeof cpu);
        cpu.x[0] = owner_ptr;
        cpu.x[31] = address(stack) + stack.size();
        const auto before_cpu = cpu;
        main_00F0CB24(cpu);
        assert(owner == before_owner && context == before_context && stage_id == stage);
        assert(cpu.x[31] == before_cpu.x[31]);
        for (unsigned index = 19; index <= 30; ++index) assert(cpu.x[index] == before_cpu.x[index]);
        const bool special = present && stage >= 86 && stage <= 93;
        if (tick < 2) {
            assert(actions.empty() && context_calls == 0 && type_calls == 0);
        } else if (tick == 2) {
            assert(actions == std::vector<unsigned>{7} && context_calls == 0 && type_calls == 0);
        } else if (tick == 3) {
            assert(actions == std::vector<unsigned>{special ? 10u : 11u});
            assert(context_calls == 1 && type_calls == unsigned(has_context));
        } else {
            const auto query = special ? 20u : 21u;
            assert(actions == (accepted ? std::vector<unsigned>{query, 30} : std::vector<unsigned>{query}));
            assert(context_calls == 1 && type_calls == unsigned(has_context));
        }
        ++cases;
    }
    assert(VirtualFree(image, 0, MEM_RELEASE));
    std::printf("PASS %u original ContinueMenu timing/type/UI-acceptance cases; UI and scheduler are boundaries, no live replay proof\n", cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    source = (args.generated_main / 'code_311.cpp').read_text()
    body = re.search(r'^void main_00F0CB24\(.*?^}\n', source, re.M | re.S)
    if not body or hashlib.sha256(body[0].encode()).hexdigest() != DIGEST:
        raise SystemExit('Original ContinueMenu update changed')
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-menu-') as temp:
        cpp, exe = Path(temp) / 'menu.cpp', Path(temp) / 'menu.exe'
        cpp.write_text(FIXTURE.replace('BODY', body[0]))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {key: value for key, value in os.environ.items() if not key.startswith('NX_')}
        subprocess.run([str(exe)], env=env, check=True)
    print(json.dumps(dict(body_sha256=DIGEST, original_function_executed=True,
        actual_ui_executed=False, scheduler_executed=False, game_started=False)))


if __name__ == '__main__':
    main()
