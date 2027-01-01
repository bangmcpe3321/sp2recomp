"""Execute original retry orchestration; monetary/stat/scheduler callees remain boundaries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
DIGEST = '6ca0a178e9c6877161ad0bfbb2bc2ac293abc20e31d858b3e7ce68d3c93e3e08'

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
static uint64_t owner_ptr, manager_ptr, money_ptr, statistics_ptr;
static std::vector<unsigned> calls;
static uint32_t charged_balance;
void main_00202B20(nx::CPU& cpu) {
    assert(cpu.x[0] == owner_ptr);
    calls.push_back(1);
    cpu.x[0] = manager_ptr;
}
void main_00F0600C(nx::CPU& cpu) {
    calls.push_back(2);
    charged_balance = uint32_t(cpu.x[0]);
    nx::st<uint32_t>(money_ptr + 0x1418, charged_balance);
}
void main_0197D2F4(nx::CPU& cpu) {
    calls.push_back(3);
    assert(cpu.x[0] == statistics_ptr && cpu.x[1] == 2);
    assert(nx::ld<uint64_t>(cpu.x[2]) == NXB + 0x1010);
    assert(nx::ld<uint64_t>(cpu.x[2] + 8) == NXB + 0x1200);
}
void main_00A1C84C(nx::CPU& cpu) {
    calls.push_back(4);
    assert(cpu.x[0] == owner_ptr && cpu.x[1] == 14);
}
BODY
int main() {
    auto* image = VirtualAlloc(reinterpret_cast<void*>(NXB), 0x2d00000,
                              MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(image == reinterpret_cast<void*>(NXB));
    auto address = [](const auto& object) { return reinterpret_cast<uint64_t>(object.data()); };
    std::array<unsigned char, 0xc00> owner{};
    std::array<unsigned char, 0x60> manager{};
    std::array<unsigned char, 0x20> profile{};
    std::array<unsigned char, 0x1430> money{};
    std::array<unsigned char, 0x350> statistics{};
    std::array<unsigned char, 0x68> stage{};
    std::array<unsigned char, 0x100> stack{};
    owner_ptr = address(owner);
    manager_ptr = address(manager);
    money_ptr = address(money);
    statistics_ptr = address(statistics);
    nx::st<uint64_t>(manager_ptr + 0x58, address(profile));
    nx::st<uint64_t>(address(profile) + 0x10, money_ptr);
    uint64_t statistics_slot = statistics_ptr, key_slot = NXB + 0x1200;
    nx::st<uint64_t>(NXB + 0x2cfea98, reinterpret_cast<uint64_t>(&statistics_slot));
    nx::st<uint64_t>(NXB + 0x2cfeaa0, reinterpret_cast<uint64_t>(&key_slot));
    nx::st<uint64_t>(NXB + 0x2cfce28, NXB + 0x1000);
    unsigned cases = 0;
    for (unsigned present = 0; present < 2; ++present)
    for (int32_t stage_id : {-1, 0, 44, 94})
    for (uint32_t challenge : {0u, 2u, 3u, 4u, 5u})
    for (unsigned stats_disabled = 0; stats_disabled < 2; ++stats_disabled)
    for (int32_t balance : {0, 10, 1000})
    for (uint32_t cost : {0u, 50u})
    for (uint32_t lives : {1u, 3u}) {
        owner.fill(0xa5); stage.fill(0); money.fill(0xa5);
        nx::st<uint64_t>(owner_ptr + 0x538, present ? address(stage) : 0);
        nx::st<uint32_t>(owner_ptr + 0x570, challenge);
        nx::st<uint32_t>(owner_ptr + 0x5c8, lives);
        nx::st<int32_t>(address(stage), stage_id);
        nx::st<uint32_t>(address(stage) + 0x64, cost);
        nx::st<int32_t>(money_ptr + 0x1418, balance);
        nx::st<uint8_t>(statistics_ptr + 0x34c, stats_disabled);
        auto expected_owner = owner;
        nx::st<uint32_t>(address(expected_owner) + 0x5c4, lives);
        nx::st<uint8_t>(address(expected_owner) + 0x550, 1);
        const auto before_stage = stage;
        const auto before_statistics = statistics;
        const auto before_manager = manager;
        const auto before_profile = profile;
        auto expected_money = money;
        const bool special_free = present && stage_id == 44 && challenge != 3 && challenge != 4;
        const auto expected_cost = present && !special_free ? cost : 0;
        const auto expected_balance = balance < int32_t(expected_cost) ? 0 : balance - expected_cost;
        nx::st<uint32_t>(address(expected_money) + 0x1418, expected_balance);
        calls.clear(); charged_balance = 0xffffffff;
        nx::CPU cpu{};
        std::memset(&cpu, 0x69, sizeof cpu);
        cpu.x[0] = owner_ptr;
        cpu.x[31] = address(stack) + stack.size();
        const auto before_cpu = cpu;
        main_00F134BC(cpu);
        assert(owner == expected_owner && money == expected_money && stage == before_stage);
        assert(statistics == before_statistics && manager == before_manager && profile == before_profile);
        assert(charged_balance == expected_balance);
        const bool record_stats = !special_free && !stats_disabled;
        assert(calls == (record_stats ? std::vector<unsigned>{1, 2, 3, 4} : std::vector<unsigned>{1, 2, 4}));
        assert(cpu.x[31] == before_cpu.x[31]);
        for (unsigned index = 19; index <= 30; ++index) assert(cpu.x[index] == before_cpu.x[index]);
        ++cases;
    }
    assert(VirtualFree(image, 0, MEM_RELEASE));
    std::printf("PASS %u original retry cost/lives/state-request cases; external scheduler not executed, no live replay proof\n", cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    source = (args.generated_main / 'code_312.cpp').read_text()
    body = re.search(r'^void main_00F134BC\(.*?^}\n', source, re.M | re.S)
    if not body or hashlib.sha256(body[0].encode()).hexdigest() != DIGEST:
        raise SystemExit('Original retry coordinator changed')
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-retry-') as temp:
        cpp, exe = Path(temp) / 'retry.cpp', Path(temp) / 'retry.exe'
        cpp.write_text(FIXTURE.replace('BODY', body[0]))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {key: value for key, value in os.environ.items() if not key.startswith('NX_')}
        subprocess.run([str(exe)], env=env, check=True)
    print(json.dumps(dict(body_sha256=DIGEST, original_function_executed=True,
        game_started=False, scheduler_executed=False, replay_verified=False)))


if __name__ == '__main__':
    main()
