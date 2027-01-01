"""Verify standalone Octoling match entry patcher and native runtime fixture."""
import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
PINS = {
    '000ACDF0': ('013', '8caa9f70a9c61797dbe1777f4a4f609ed290868c881b691f19ec372e4fad32b3'),
    '01980078': ('529', 'f2080c9d188eb5924256adb754b88b072f69ccb38060c245801b16ba8d0f9003'),
    '0197FE88': ('529', '4c971b268848a3ba877c5e0aff0fbbfd39e54e700a63e7292982f9c9789f2099'),
}

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#define NXB NX_BASE
#include <nx/cpu.h>
#include <nx/offline_octo_standalone.h>

static uint32_t g_mode = 3;
static uint32_t g_app_state = 0;
static unsigned g_mode_calls = 0;
static unsigned g_logs = 0;
static char g_last_log[256];

static constexpr uint64_t kCallNoop = NXB + 0x100;
static constexpr uint64_t kCallAppState = NXB + 0x110;
static constexpr uint64_t kCallRegCount = NXB + 0x120;
static constexpr uint64_t kCallRegItem = NXB + 0x130;

static const char* g_scenes[3] = {
    "Plaza",
    "BaseCampOcta",
    "MissionOcta",
};
static uint64_t g_scene_ptrs[3];
static int g_scene_count = 3;

void main_000E24D0(nx::CPU& c) { ++g_mode_calls; c.x[0] = g_mode; }
void main_000ACDF0(nx::CPU&);
void main_01980078(nx::CPU&);
void main_0197FE88(nx::CPU&);
void main_019F42F0(nx::CPU&);
void main_01B06B90(nx::CPU& c) {
    std::memcpy(reinterpret_cast<void*>(c.x[0]),
                reinterpret_cast<const void*>(c.x[1]),
                size_t(c.x[2]));
}

namespace nx {
void log(const char* fmt, ...) {
    ++g_logs;
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(g_last_log, sizeof(g_last_log), fmt, args);
    va_end(args);
}
void call(CPU& c, uint64_t target) {
    if (target == kCallNoop) { c.x[0] = 0; return; }
    if (target == kCallAppState) { c.x[0] = g_app_state; return; }
    if (target == kCallRegCount) { c.x[0] = uint32_t(g_scene_count); return; }
    if (target == kCallRegItem) {
        const uint32_t idx = uint32_t(c.x[1]);
        assert(idx < 3);
        c.x[0] = reinterpret_cast<uint64_t>(&g_scene_ptrs[idx]);
        return;
    }
    assert(false && "unexpected indirect call");
}
}

BODIES

int main() {
    assert(VirtualAlloc(reinterpret_cast<void*>(NXB), 0x2d00000,
                        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) == reinterpret_cast<void*>(NXB));

    // Shared null terminator byte and SafeString vtable
    nx::st<uint64_t>(NXB + 0x2cfcf80, NXB + 0x200);
    nx::st<uint8_t>(NXB + 0x200, 0);
    nx::st<uint64_t>(NXB + 0x318, kCallNoop);
    nx::st<uint64_t>(NXB + 0x2cfce28, NXB + 0x2f0);

    // "MissionOcta" string at NXB + 0x2416df5
    std::strcpy(reinterpret_cast<char*>(NXB + 0x2416df5), "MissionOcta");
    for (int i = 0; i < 3; ++i) g_scene_ptrs[i] = reinterpret_cast<uint64_t>(g_scenes[i]);

    // Empty SafeString at NXB + 0x2cfe340
    std::array<uint64_t, 2> empty_ss{NXB + 0x300, NXB + 0x200};
    nx::st<uint64_t>(NXB + 0x2cfe340, reinterpret_cast<uint64_t>(empty_ss.data()));

    // App state object with vtable
    std::array<uint64_t, 4> app_state_vtbl{0, 0, kCallAppState, 0};
    uint64_t app_state_obj = reinterpret_cast<uint64_t>(app_state_vtbl.data());

    // Registry object with vtable
    std::array<uint64_t, 4> reg_vtbl{0, 0, kCallRegCount, kCallRegItem};
    uint64_t reg_obj = reinterpret_cast<uint64_t>(reg_vtbl.data());

    // Main runtime structs
    std::array<uint8_t, 0x700> app{};
    std::array<uint8_t, 0x400> save_mgr{};
    std::array<uint8_t, 0x1700> status{};
    std::array<uint8_t, 0x100> app_scene_buf{};
    std::array<uint8_t, 1024> dest_map{};
    std::array<uint8_t, 0x130> manager{};
    std::array<uint8_t, 0x60> catalog{}, hash{}, bucket{};
    std::array<uint8_t, 7 * 0x2f0> records{};
    std::array<int16_t, 7> indices{0, 1, 2, 3, 4, 5, 6};
    std::array<uint8_t, 0x400> stack{};

    auto ptr = [](auto& v) { return reinterpret_cast<uint64_t>(v.data()); };

    // Wire globals (slot -> ptr)
    uint64_t app_slot = ptr(app);
    uint64_t reg_slot = reinterpret_cast<uint64_t>(&reg_obj);
    uint64_t status_slot = ptr(status);
    uint64_t save_slot = ptr(save_mgr);
    uint64_t mgr_slot = ptr(manager);

    nx::st<uint64_t>(NXB + 0x2cfeea0, reinterpret_cast<uint64_t>(&app_slot));
    nx::st<uint64_t>(NXB + 0x2cfefc0, reinterpret_cast<uint64_t>(&reg_slot));
    nx::st<uint64_t>(NXB + 0x2cfcf88, reinterpret_cast<uint64_t>(&status_slot));
    nx::st<uint64_t>(NXB + 0x2cfea98, reinterpret_cast<uint64_t>(&save_slot));
    nx::st<uint64_t>(NXB + 0x2cfd4c0, reinterpret_cast<uint64_t>(&mgr_slot));

    // Wire app fields
    nx::st<uint64_t>(ptr(app) + 0x6e0, reinterpret_cast<uint64_t>(&app_state_obj));
    nx::st<uint64_t>(ptr(app) + 0x358, ptr(app_scene_buf));
    nx::st<uint32_t>(ptr(app) + 0x360, uint32_t(app_scene_buf.size()));

    // Wire status destination map buffer
    nx::st<uint64_t>(ptr(status) + 0x280, ptr(dest_map));
    nx::st<uint32_t>(ptr(status) + 0x288, uint32_t(dest_map.size()));

    // Wire catalog (all 7 arenas with stage_id = 100 + i)
    nx::st<uint64_t>(ptr(manager) + 0x118, ptr(catalog));
    nx::st<uint64_t>(ptr(catalog) + 8, ptr(records));
    nx::st<uint32_t>(ptr(catalog) + 0x10, 7);
    nx::st<uint32_t>(ptr(catalog) + 0x18, 7);
    nx::st<uint64_t>(ptr(catalog) + 0x38, ptr(hash));
    nx::st<uint32_t>(ptr(hash) + 4, 7);
    nx::st<uint32_t>(ptr(hash) + 0x38, 1);
    nx::st<uint64_t>(ptr(hash) + 0x40, ptr(bucket));
    nx::st<uint32_t>(ptr(bucket), 7);
    nx::st<uint64_t>(ptr(bucket) + 8, ptr(indices));
    for (unsigned i = 0; i < 7; ++i) {
        const auto rec = ptr(records) + i * 0x2f0;
        nx::st<uint32_t>(rec, 100 + i);
        nx::st<uint64_t>(rec + 8, NXB + 0x300);
        nx::st<uint64_t>(rec + 0x10, reinterpret_cast<uint64_t>(nx::kOfflineOctoArenas[i]));
    }

    auto make_cpu = [&]() {
        nx::CPU c{};
        c.x[31] = ptr(stack) + stack.size() - 0x40;
        for (unsigned i = 0; i < 29; ++i) c.x[i] = 0xabcd0000ull + i;
        return c;
    };

    auto reset_state = [&]() {
        auto& svc = nx::offline_octo_standalone_service();
        svc.pending.store(false, std::memory_order_release);
        nx::st<uint8_t>(ptr(app) + 0x34c, 0);
        nx::st<uint8_t>(ptr(save_mgr) + 0x34c, 0);
        nx::st<uint32_t>(ptr(status) + 0x1640, 0xdeadbeefu);
        std::memset(dest_map.data(), 0, dest_map.size());
        std::strcpy(reinterpret_cast<char*>(dest_map.data()), "PreviousMap_KeepMe");
        g_app_state = 0;
        g_mode = 3;
        g_mode_calls = 0;
        g_logs = 0;
        g_last_log[0] = '\0';
        g_scene_count = 3;
    };

    _putenv_s("RECOMPLAUNCHER_DATA", "fixture-isolated");
    _putenv_s("NX_OFFLINE_OCTO", "1");
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "1");

    // 1. Fast path: pending == false does 0 lookups/queues and returns original app+0x34c
    reset_state();
    nx::st<uint8_t>(ptr(app) + 0x34c, 0);
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(g_mode_calls == 0);
        assert(g_logs == 0);
    }
    nx::st<uint8_t>(ptr(app) + 0x34c, 1);
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 1);
        assert(g_mode_calls == 0);
    }

    // 2. F4 cycles through all 7 arenas in kOfflineOctoArenas
    {
        auto& svc = nx::offline_octo_standalone_service();
        svc.selected = 0;
        assert(std::strcmp(nx::offline_octo_standalone_selected(), nx::kOfflineOctoArenas[0]) == 0);
        for (size_t i = 1; i <= 7; ++i) {
            const char* arena = nx::offline_octo_standalone_select();
            assert(arena && std::strcmp(arena, nx::kOfflineOctoArenas[i % 7]) == 0);
        }
        assert(svc.selected == 0);
    }

    // 3. Launch from mode == 3 (Plaza) and mode == 16 (BaseCampOcta)
    for (uint32_t mode : {3u, 16u}) {
        reset_state();
        g_mode = mode;
        auto& svc = nx::offline_octo_standalone_service();
        svc.selected = (mode == 3) ? 0 : 1;
        const char* expected = nx::kOfflineOctoArenas[svc.selected];
        assert(nx::offline_octo_standalone_request());
        assert(!nx::offline_octo_standalone_request()); // already pending
        auto c = make_cpu();
        auto saved = c;
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 1);
        assert(nx::ld<uint8_t>(ptr(app) + 0x34c) == 1);
        assert(nx::ld<uint32_t>(ptr(app) + 0x344) == 2); // MissionOcta index
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), expected) == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 100u + unsigned(svc.selected));
        assert(!svc.pending.load(std::memory_order_acquire)); // consumed once
        // CPU preserved (main_019F42F0 clobbers x0 and x8 only)
        for (unsigned i = 1; i < 29; ++i) {
            if (i == 8) continue;
            assert(c.x[i] == saved.x[i]);
        }
        assert(std::strstr(g_last_log, "queued MissionOcta") != nullptr);
    }

    // 4. Rejected modes {0, 2, 15, 20, 21}
    for (uint32_t mode : {0u, 2u, 15u, 20u, 21u}) {
        reset_state();
        g_mode = mode;
        assert(nx::offline_octo_standalone_request());
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(nx::ld<uint8_t>(ptr(app) + 0x34c) == 0);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
        assert(std::strstr(g_last_log, "rejected from_mode=") != nullptr);
    }

    // 5. Busy app+0x34c == 1
    reset_state();
    nx::st<uint8_t>(ptr(app) + 0x34c, 1);
    assert(nx::offline_octo_standalone_request());
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 1);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
        assert(std::strstr(g_last_log, "scene transition active") != nullptr);
    }

    // 6. Busy SaveMgr+0x34c == 1
    reset_state();
    nx::st<uint8_t>(ptr(save_mgr) + 0x34c, 1);
    assert(nx::offline_octo_standalone_request());
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
        assert(std::strstr(g_last_log, "save commit in flight") != nullptr);
    }

    // 7. Missing catalog (manager+0x118 == 0)
    reset_state();
    nx::st<uint64_t>(ptr(manager) + 0x118, 0);
    assert(nx::offline_octo_standalone_request());
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
    }
    nx::st<uint64_t>(ptr(manager) + 0x118, ptr(catalog));

    // 8. Missing MissionOcta scene
    reset_state();
    g_scene_count = 2; // excludes index 2 ("MissionOcta")
    assert(nx::offline_octo_standalone_request());
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
    }

    // 9. Queue busy rejection rolls back previous_map and leaves status+0x1640 unchanged
    reset_state();
    g_app_state = 1; // != 0 && != 3 -> main_0197FE88 returns 0 when w3 == 0
    assert(nx::offline_octo_standalone_request());
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(nx::ld<uint8_t>(ptr(app) + 0x34c) == 0);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
        assert(std::strstr(g_last_log, "scene queue rejected") != nullptr);
    }

    // 10. NX_OFFLINE_OCTO_LIFECYCLE=0 is a no-op
    reset_state();
    _putenv_s("NX_OFFLINE_OCTO_LIFECYCLE", "0");
    assert(nx::offline_octo_standalone_select() == nullptr);
    assert(!nx::offline_octo_standalone_request());
    nx::offline_octo_standalone_service().pending.store(true, std::memory_order_release);
    {
        auto c = make_cpu();
        main_019F42F0(c);
        assert(uint32_t(c.x[0]) == 0);
        assert(g_mode_calls == 0);
        assert(std::strcmp(reinterpret_cast<const char*>(dest_map.data()), "PreviousMap_KeepMe") == 0);
        assert(nx::ld<uint32_t>(ptr(status) + 0x1640) == 0xdeadbeefu);
    }

    std::puts("PASS standalone Octoling entry patch, fast-path, Plaza/BaseCampOcta launch, mode/busy/catalog/rollback guards, and F4 cycling");
    return 0;
}
'''


def load_patch():
    path = ROOT / 'v552/patch_offline_octo_standalone.py'
    spec = importlib.util.spec_from_file_location('standalone_patch', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def extract(text, function):
    normalized = text.replace('\r\n', '\n')
    matches = list(re.finditer(r'^void main_' + function + r'\([^\n]*\) \{\n.*?^}\n', normalized, re.M | re.S))
    assert len(matches) == 1, function
    return matches[0][0]


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path, help='Read-only gen/main directory')
    args = parser.parse_args()

    patch = load_patch()
    code_539 = (args.generated / 'code_539.cpp').read_text()
    norm_539 = code_539.replace('\r\n', '\n')
    patched_539 = patch.patch_text(code_539)
    assert patched_539.startswith('#include "sp2_visual_mods.h"\n')
    assert patch.INCLUDE in patched_539
    assert patch.patch_text(patched_539) == patched_539, 'patcher not idempotent'

    # Only main_019F42F0 body changed
    all_before = re.findall(r'^void (main_[0-9A-F]+)\([^\n]*\) \{\n.*?^}\n', norm_539, re.M | re.S)
    all_after = re.findall(r'^void (main_[0-9A-F]+)\([^\n]*\) \{\n.*?^}\n', patched_539, re.M | re.S)
    assert all_before == all_after
    for fn in all_before:
        if fn == patch.FUNCTION:
            assert extract(patched_539, fn[5:]) != extract(norm_539, fn[5:])
        else:
            assert extract(patched_539, fn[5:]) == extract(norm_539, fn[5:]), fn

    # Tamper / partial rejected
    try:
        patch.patch_text(norm_539.replace(patch.ADAPTER, '').replace(
            'ldrb w0, [x8, #0x34c]', 'ldrb w0, [x8, #0x34d]'))
        raise AssertionError('tampered body accepted')
    except ValueError:
        pass
    try:
        patch.patch_text(patched_539.replace(patch.INCLUDE, ''))
        raise AssertionError('partial adapter accepted')
    except ValueError:
        pass

    # Extract pinned original bodies
    bodies = []
    for fn, (code_num, digest) in PINS.items():
        text = (args.generated / f'code_{code_num}.cpp').read_text()
        body = extract(text, fn)
        actual = hashlib.sha256(body.encode()).hexdigest()
        assert actual == digest, (fn, actual, digest)
        bodies.append(body)
    bodies.append(extract(patched_539, '019F42F0'))

    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / 'fixture.cpp'
        binary = Path(tmp) / 'fixture.exe'
        source.write_text(FIXTURE.replace('BODIES', '\n\n'.join(bodies)), newline='\n')
        wsl_src = wsl(source)
        wsl_bin = wsl(binary)
        wsl_inc = wsl(ROOT / 'v552/runtime/include')
        subprocess.run([
            'wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-w',
            '-I' + wsl_inc, wsl_src, '-o', wsl_bin,
        ], check=True)
        env = dict(os.environ)
        env.pop('NX_OFFLINE_OCTO', None)
        env.pop('NX_OFFLINE_OCTO_LIFECYCLE', None)
        subprocess.run([str(binary)], env=env, check=True)


if __name__ == '__main__':
    main()
