"""Execute the original mission-result writer with explicit lookup/writer boundaries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
DIGEST = 'c8fe6b0b8d4b8b9d28d4cc738ba634e5520e2cebdebd8c49c0528c798e0297ec'
KEYS = {
    0x245ad34: 'stage_no', 0x24198f5: 'weapon_id', 0x245ad3d: 'is_clear',
    0x245ad46: 'ikura_num', 0x245ad50: 'play_time', 0x245ad85: 'weapon_clear_flag',
    0x245b6a6: 'miss_num', 0x245b6af: 'life_num', 0x24194d4: 'money',
    0x245b6b8: 'debt', 0x245b6bd: 'is_octa_clear',
    0x245b6cb: 'clear_stage_num', 0x245b6db: 'medal_flag',
}

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/cpu.h>
#define NXB NX_BASE
static uint64_t result_ptr, profile_ptr, record_ptr;
static std::map<std::string, int64_t> integers;
static std::map<std::string, double> doubles;
static std::map<std::string, bool> booleans;
static std::vector<std::string> ordered_keys;
static std::vector<uint32_t> lookups;
static unsigned finishes, clear_queries;
static std::string key(nx::CPU& cpu) {
    assert(cpu.x[0] == result_ptr);
    const auto name = std::string(reinterpret_cast<const char*>(nx::ld<uint64_t>(cpu.x[1] + 8)));
    ordered_keys.push_back(name);
    return name;
}
void main_0030D4C0(nx::CPU& cpu) {
    assert(cpu.x[0] == profile_ptr);
    lookups.push_back(uint32_t(cpu.x[1]));
    cpu.x[0] = record_ptr;
}
void main_0030DD44(nx::CPU& cpu) {
    assert(cpu.x[0] == profile_ptr);
    ++clear_queries;
    cpu.x[0] = 3;
}
void main_019F7F9C(nx::CPU& cpu) {
    assert(integers.emplace(key(cpu), int64_t(cpu.x[2])).second);
}
void main_019F8010(nx::CPU& cpu) {
    assert(doubles.emplace(key(cpu), cpu.v[0].f64[0]).second);
}
void main_019F810C(nx::CPU& cpu) {
    assert(booleans.emplace(key(cpu), (cpu.x[2] & 1) != 0).second);
}
void main_019F81F4(nx::CPU& cpu) {
    assert(cpu.x[0] == result_ptr);
    ++finishes;
}
BODY
int main() {
    auto* image = VirtualAlloc(reinterpret_cast<void*>(NXB), 0x2d00000,
                              MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    assert(image == reinterpret_cast<void*>(NXB));
    KEYS
    nx::st<double>(NXB + 0x24bda68, 60.0);
    std::array<unsigned char, 0xc00> owner{};
    std::array<unsigned char, 0x150> global_profile{}, global_catalog{};
    std::array<unsigned char, 0x60> collection{}, node{};
    std::array<unsigned char, 0x1430> money{};
    std::array<unsigned char, 0x2f0> entry{};
    std::array<unsigned char, 0x20> record{}, result{};
    std::array<unsigned char, 0x100> stack{};
    std::array<int16_t, 95> indexes{};
    std::array<uint64_t, 2> bucket{};
    auto address = [](const auto& object) { return reinterpret_cast<uint64_t>(object.data()); };
    uint64_t profile_slot = address(global_profile), catalog_slot = address(global_catalog);
    int32_t stage = 0;
    profile_ptr = address(global_profile);
    record_ptr = address(record);
    result_ptr = address(result);
    nx::st<uint64_t>(NXB + 0x2cfd488, reinterpret_cast<uint64_t>(&profile_slot));
    nx::st<uint64_t>(NXB + 0x2cfd4c0, reinterpret_cast<uint64_t>(&catalog_slot));
    nx::st<uint64_t>(NXB + 0x2cfce28, NXB + 0x1000);
    nx::st<uint64_t>(address(global_profile) + 0x58, profile_ptr);
    nx::st<uint64_t>(address(global_profile) + 0x10, address(money));
    nx::st<uint64_t>(address(global_catalog) + 0x118, address(collection));
    nx::st<uint32_t>(record_ptr + 8, 3);
    nx::st<uint32_t>(record_ptr + 12, 7);
    nx::st<int32_t>(address(money) + 0x1418, 12345);
    nx::st<int32_t>(address(money) + 0x1420, -678);
    const std::vector<std::string> expected_keys = {
        "stage_no", "weapon_id", "is_clear", "ikura_num", "play_time", "weapon_clear_flag",
        "miss_num", "life_num", "money", "debt", "is_octa_clear", "clear_stage_num", "medal_flag"};
    unsigned cases = 0;
    for (unsigned prerequisites = 0; prerequisites < 4; ++prerequisites)
    for (int32_t stage_value : {-1, 0, 94, 100})
    for (int32_t clear_value : {0, 1, 2})
    for (int32_t frames : {-60, 0, 61, 123456})
    for (unsigned medals = 0; medals < 4; ++medals) {
        stage = stage_value;
        owner.fill(0);
        nx::st<uint64_t>(address(owner) + 0x538,
            prerequisites & 1 ? reinterpret_cast<uint64_t>(&stage) : 0);
        nx::st<uint64_t>(address(owner) + 0xa98, prerequisites & 2 ? result_ptr : 0);
        nx::st<int32_t>(address(owner) + 0xb2c, -9);
        nx::st<int32_t>(address(owner) + 0xaa4, 25);
        nx::st<int32_t>(address(owner) + 0x584, frames);
        nx::st<uint8_t>(address(owner) + 0xaa0, 5);
        nx::st<int32_t>(address(owner) + 0x5c4, 2);
        nx::st<int32_t>(address(owner) + 0xa94, 99);
        collection.fill(0); node.fill(0); entry.fill(0); indexes.fill(-1);
        record[0x11] = medals == 2 ? 1 : 0;
        if (medals) {
            nx::st<uint64_t>(address(collection) + 0x38, address(node));
            nx::st<uint32_t>(address(node) + 4, 96);
            nx::st<uint32_t>(address(node) + 0x38, 1);
            nx::st<uint64_t>(address(node) + 0x40, address(bucket));
            bucket[0] = 95; bucket[1] = address(indexes);
            indexes[0] = medals == 3 ? -1 : 0;
            nx::st<uint32_t>(address(collection) + 0x18, 1);
            nx::st<uint32_t>(address(collection) + 0x10, 1);
            nx::st<uint64_t>(address(collection) + 8, address(entry));
            nx::st<uint32_t>(address(entry), 42);
            nx::st<uint8_t>(address(entry) + 0x2e8, 1);
        }
        integers.clear(); doubles.clear(); booleans.clear(); lookups.clear(); ordered_keys.clear();
        finishes = clear_queries = 0;
        nx::CPU cpu{};
        std::memset(&cpu, 0x69, sizeof cpu);
        cpu.x[0] = address(owner);
        cpu.x[1] = uint32_t(clear_value);
        cpu.x[31] = address(stack) + stack.size();
        const auto before_cpu = cpu;
        const auto before_owner = owner;
        const auto before_result = result;
        const auto before_record = record;
        const auto before_profile = global_profile;
        const auto before_catalog = global_catalog;
        const auto before_money = money;
        const auto before_collection = collection;
        const auto before_node = node;
        const auto before_entry = entry;
        main_00F11258(cpu);
        assert(owner == before_owner && result == before_result && record == before_record);
        assert(global_profile == before_profile && global_catalog == before_catalog && money == before_money);
        assert(collection == before_collection && node == before_node && entry == before_entry);
        assert(cpu.x[31] == before_cpu.x[31]);
        for (unsigned index = 19; index <= 30; ++index) assert(cpu.x[index] == before_cpu.x[index]);
        const bool valid = prerequisites == 3 && stage != -1;
        assert(finishes == unsigned(valid) && clear_queries == unsigned(valid));
        if (!valid) {
            assert(ordered_keys.empty() && lookups.empty());
        } else {
            assert(ordered_keys == expected_keys);
            assert(lookups.front() == uint32_t(stage == 100 ? 85 : stage));
            assert(lookups.size() == (medals == 1 || medals == 2 ? 2u : 1u));
            if (lookups.size() == 2) assert(lookups.back() == 42);
            assert(integers.at("stage_no") == stage);
            assert(integers.at("weapon_id") == -9);
            assert(integers.at("is_clear") == clear_value);
            assert(integers.at("ikura_num") == 25);
            assert(std::abs(doubles.at("play_time") - double(frames) / 60.0) < 1e-12);
            assert(integers.at("weapon_clear_flag") == 5);
            assert(integers.at("miss_num") == (stage == 94 ? 99 : 3));
            assert(integers.at("life_num") == 2);
            assert(integers.at("money") == 12345 && integers.at("debt") == -678);
            assert(booleans.at("is_octa_clear"));
            assert(integers.at("clear_stage_num") == 7);
            assert(integers.at("medal_flag") == (medals == 2 ? 1 : 0));
        }
        ++cases;
    }
    assert(VirtualFree(image, 0, MEM_RELEASE));
    std::printf("PASS %u original result-writer cases; original guards/fields preserved; writers/lookups are boundaries, no save-commit or replay proof\n", cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    parser.add_argument('--main-image', type=Path, required=True)
    args = parser.parse_args()
    source = (args.generated_main / 'code_312.cpp').read_text()
    match = re.search(r'^void main_00F11258\(.*?^}\n', source, re.M | re.S)
    if not match or hashlib.sha256(match[0].encode()).hexdigest() != DIGEST:
        raise SystemExit('Original mission result writer changed')
    image = args.main_image.read_bytes()
    for offset, key in KEYS.items():
        assert image[offset:offset + len(key) + 1] == key.encode() + b'\0', key
    assert struct.unpack_from('<d', image, 0x24bda68)[0] == 60.0
    conflict = subprocess.check_output(['powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-result-') as temp:
        cpp, exe = Path(temp) / 'result.cpp', Path(temp) / 'result.exe'
        keys = '\n    '.join('std::strcpy(reinterpret_cast<char*>(NXB + ' + hex(offset) + '), "' + key + '");'
                             for offset, key in KEYS.items())
        cpp.write_text(FIXTURE.replace('BODY', match[0]).replace('KEYS', keys))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
            wsl(cpp), '-o', wsl(exe)], text=True, capture_output=True)
        if result.returncode:
            raise SystemExit(result.stdout + result.stderr)
        env = {key: value for key, value in os.environ.items() if not key.startswith('NX_')}
        subprocess.run([str(exe)], env=env, check=True)
    print(json.dumps(dict(body_sha256=DIGEST, original_function_executed=True,
        game_started=False, actual_save_writer_executed=False, round_backend_complete=False)))


if __name__ == '__main__':
    main()
