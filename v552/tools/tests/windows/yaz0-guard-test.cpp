// Offline regression tests for Yaz0 pre-write validation, bounded capture, patched wrapper, and hle_fs correlation.
#include <nx/cpu.h>
#include <nx/runtime.h>
#include <nx/yaz0_guard.h>
#include "platform.h"

#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

// Mock guest module image for exercising the actual patched main_01AA7FA0 wrapper.
static std::vector<uint8_t> g_mock_nxb;
static uint64_t mock_nxb_base() { return reinterpret_cast<uint64_t>(g_mock_nxb.data()); }
#define NXB mock_nxb_base()
static constexpr uint64_t kBswapThunk = 0x6F00000100ull;

namespace nx {

bool g_trace = false;
std::atomic<uint64_t> g_frame{0}; // bounded load-timing diagnostics read the current frame only
static std::string g_last_log;
static std::string g_last_fatal;

struct FatalAbort : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void log(const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_last_log = buf;
}

[[noreturn]] void fatal(const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    g_last_fatal = buf;
    throw FatalAbort(buf);
}

void call(CPU& c, uint64_t target) {
    assert(target == kBswapThunk && "unexpected indirect call");
    c.x[0] = nx::bswap(uint32_t(c.x[0]));
}

HleRegistrar::HleRegistrar(const char* name, HleFn fn) {
    extern void register_test_hle(const char*, HleFn);
    register_test_hle(name, fn);
}

}  // namespace nx

static std::map<std::string, nx::HleFn>& test_hles() {
    static std::map<std::string, nx::HleFn> m;
    return m;
}
namespace nx {
void register_test_hle(const char* name, HleFn fn) { test_hles()[name] = fn; }
}  // namespace nx

static fs::path g_data_root;

namespace nx::plat {
std::string data_root() { return g_data_root.string(); }
FILE* fopen_utf8(const std::string& path, const char* mode) {
#ifdef _WIN32
    std::wstring wp = fs::u8path(path).wstring();
    std::wstring wm(mode, mode + std::strlen(mode));
    return _wfopen(wp.c_str(), wm.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}
int64_t ftell64(FILE* f) {
#ifdef _WIN32
    return _ftelli64(f);
#else
    return ftello(f);
#endif
}
int fseek64(FILE* f, int64_t off, int origin) {
#ifdef _WIN32
    return _fseeki64(f, off, origin);
#else
    return fseeko(f, off, origin);
#endif
}
uint64_t read_at(FILE* f, int64_t off, void* buf, uint64_t size) {
    if (!f || off < 0 || (!buf && size)) return 0;
#ifdef _WIN32
    _lock_file(f);
    if (_fseeki64_nolock(f, off, SEEK_SET) != 0) {
        _unlock_file(f);
        return 0;
    }
    uint64_t n = _fread_nolock(buf, 1, size, f);
    _unlock_file(f);
    return n;
#else
    flockfile(f);
    if (fseeko(f, off, SEEK_SET) != 0) {
        funlockfile(f);
        return 0;
    }
    uint64_t n = std::fread(buf, 1, size, f);
    funlockfile(f);
    return n;
#endif
}
uint64_t monotonic_ns() { return 0; }
}  // namespace nx::plat

// Exact generated main_01AA9E5C body from v5.5.2 (code_553.cpp).
static void main_01AA9E5C(nx::CPU& NX_RESTRICT c) {
    { uint64_t a = c.x[1] + 0x4ull; c.x[5] = uint32_t(nx::ld<uint32_t>(a)); }
    c.x[4] = uint32_t(nx::bswap(uint32_t(uint32_t(c.x[5]))));
    c.x[2] = uint32_t(uint32_t(c.x[4]));
    c.x[1] = uint64_t(uint64_t(c.x[1]) + uint64_t(0x10ull));
    c.x[5] = uint32_t(0x0ull);
    c.x[14] = uint32_t(0x1000ull);
    c.x[14] = uint32_t(uint32_t(uint32_t(c.x[14])) - uint32_t(0x1ull));
L_1AA9E78:;
    c.x[5] = uint32_t(uint32_t(uint32_t(c.x[5])) >> 1);
    if (uint32_t(c.x[5]) != 0) goto L_1AA9E88;
    { uint64_t a = c.x[1]; c.x[1] += 0x1ull; c.x[6] = uint32_t(nx::ld<uint8_t>(a)); }
    c.x[5] = uint32_t(0x80ull);
L_1AA9E88:;
    nx::logic32(c, uint32_t(uint32_t(c.x[6]) & uint32_t(uint32_t(c.x[5]))));
    if (!c.zf) goto L_1AA9ED8;
    { uint64_t a = c.x[1]; c.x[1] += 0x1ull; c.x[3] = uint32_t(nx::ld<uint8_t>(a)); }
    { uint64_t a = c.x[1]; c.x[1] += 0x1ull; c.x[7] = uint32_t(nx::ld<uint8_t>(a)); }
    c.x[3] = uint32_t(uint32_t(uint32_t(c.x[7])) + uint32_t(uint32_t(uint32_t(c.x[3])) << 8));
    c.x[9] = uint32_t(uint32_t(uint32_t(c.x[3])) >> 12);
    c.x[3] = uint32_t(uint32_t(uint32_t(c.x[3]) & uint32_t(uint32_t(c.x[14]))));
    c.x[3] = uint32_t(uint32_t(uint32_t(c.x[3])) + uint32_t(0x1ull));
    c.x[7] = uint32_t(uint32_t(uint32_t(c.x[9])) + uint32_t(0x2ull));
    if (uint32_t(c.x[9]) != 0) goto L_1AA9EB8;
    { uint64_t a = c.x[1]; c.x[1] += 0x1ull; c.x[7] = uint32_t(nx::ld<uint8_t>(a)); }
    c.x[7] = uint32_t(uint32_t(uint32_t(c.x[7])) + uint32_t(0x12ull));
L_1AA9EB8:;
    c.x[4] = uint32_t(uint32_t(uint32_t(c.x[4])) - uint32_t(uint32_t(c.x[7])));
    c.x[10] = uint32_t(uint32_t(0) - uint32_t(uint32_t(c.x[3])));
L_1AA9EC0:;
    { uint64_t a = c.x[0] + uint64_t(uint64_t(int64_t(int32_t(uint32_t(c.x[10]))))); c.x[12] = uint32_t(nx::ld<uint8_t>(a)); }
    c.x[7] = uint32_t(nx::subs32(c, uint32_t(c.x[7]), uint32_t(0x1ull)));
    { uint64_t a = c.x[0]; nx::st<uint8_t>(a, uint8_t(uint32_t(c.x[12]))); c.x[0] += 0x1ull; }
    if (!c.zf) goto L_1AA9EC0;
    if (uint32_t(c.x[4]) != 0) goto L_1AA9E78;
    goto L_1AA9EE8;
L_1AA9ED8:;
    { uint64_t a = c.x[1]; c.x[1] += 0x1ull; c.x[12] = uint32_t(nx::ld<uint8_t>(a)); }
    c.x[4] = uint32_t(nx::subs32(c, uint32_t(c.x[4]), uint32_t(0x1ull)));
    { uint64_t a = c.x[0]; nx::st<uint8_t>(a, uint8_t(uint32_t(c.x[12]))); c.x[0] += 0x1ull; }
    if (!c.zf) goto L_1AA9E78;
L_1AA9EE8:;
    c.x[0] = uint32_t(uint32_t(c.x[2]));
    return;
}

static bool g_decoder_called = false;
static void track_decode(nx::CPU& c) {
    g_decoder_called = true;
    main_01AA9E5C(c);
}
#define main_01AA9E5C track_decode

// Exact patched main_01AA7FA0 body produced by patch_yaz0_guard.py.
static void main_01AA7FA0(nx::CPU& NX_RESTRICT c) {
    nx::Yaz0CallContext yaz0_ctx_ = nx::yaz0_enter(c); // PATCH-YAZ0-GUARD: main+1aa7fa0
    { uint64_t a = c.x[31] + 0xffffffffffffffd0ull; nx::st<uint64_t>(a, uint64_t(c.x[22])); nx::st<uint64_t>(a + 8, uint64_t(c.x[21])); c.x[31] = a; } // stp x22, x21, [sp, #-0x30]!
    { uint64_t a = c.x[31] + 0x10ull; nx::st<uint64_t>(a, uint64_t(c.x[20])); nx::st<uint64_t>(a + 8, uint64_t(c.x[19])); } // stp x20, x19, [sp, #0x10]
    { uint64_t a = c.x[31] + 0x20ull; nx::st<uint64_t>(a, uint64_t(c.x[29])); nx::st<uint64_t>(a + 8, uint64_t(c.x[30])); } // stp x29, x30, [sp, #0x20]
    c.x[29] = uint64_t(uint64_t(c.x[31]) + uint64_t(0x20ull)); // add x29, sp, #0x20
    c.x[19] = uint64_t(c.x[2]); // mov x19, x2
    c.x[8] = uint64_t(NXB + 0x2d07000ull); // adrp x8, #0x2d07000
    c.x[20] = uint64_t(c.x[0]); // mov x20, x0
    { uint64_t a = c.x[19]; c.x[0] = uint32_t(nx::ld<uint32_t>(a)); } // ldr w0, [x19]
    { uint64_t a = c.x[8] + 0xf18ull; c.x[8] = uint64_t(nx::ld<uint64_t>(a)); } // ldr x8, [x8, #0xf18]
    c.x[9] = uint64_t(NXB + 0x2d07000ull); // adrp x9, #0x2d07000
    c.x[21] = uint32_t(uint32_t(c.x[1])); // mov w21, w1
    { uint64_t a = c.x[8]; c.x[8] = uint64_t(uint64_t(int64_t(nx::ld<int32_t>(a)))); } // ldrsw x8, [x8]
    { uint64_t a = c.x[9] + 0xf20ull; c.x[9] = uint64_t(nx::ld<uint64_t>(a)); } // ldr x9, [x9, #0xf20]
    c.x[22] = uint64_t(uint64_t(c.x[9]) + uint64_t(uint64_t(c.x[8]) << 3)); // add x22, x9, x8, lsl #3
    { uint64_t a = c.x[22] + 0x20ull; c.x[22] = a; c.x[8] = uint64_t(nx::ld<uint64_t>(a)); } // ldr x8, [x22, #0x20]!
    { uint64_t t = c.x[8]; c.x[30] = NXB + 0x1aa7fe0ull; nx::call(c, t); } // blr x8
    c.x[8] = uint32_t(0x59610000ull); // mov w8, #0x59610000
    c.x[8] = uint32_t((uint32_t(c.x[8]) & 0xffff0000ull) | 0x7a30ull); // movk w8, #0x7a30
    nx::subs32(c, uint32_t(c.x[0]), uint32_t(uint32_t(c.x[8]))); // cmp w0, w8
    if (!c.zf) goto L_1AA8010; // b.ne #0x1aa8010
    { uint64_t a = c.x[19] + 0x4ull; c.x[0] = uint32_t(nx::ld<uint32_t>(a)); } // ldr w0, [x19, #4]
    { uint64_t a = c.x[22]; c.x[8] = uint64_t(nx::ld<uint64_t>(a)); } // ldr x8, [x22]
    { uint64_t t = c.x[8]; c.x[30] = NXB + 0x1aa7ffcull; nx::call(c, t); } // blr x8
    c.x[22] = uint32_t(uint32_t(c.x[0])); // mov w22, w0
    nx::subs32(c, uint32_t(c.x[22]), uint32_t(uint32_t(c.x[21]))); // cmp w22, w21
    if ((!c.cf || c.zf)) goto L_1AA8018; // b.ls #0x1aa8018
    nx::yaz0_report_header_error(yaz0_ctx_, -2); // PATCH-YAZ0-GUARD: main+1aa8008
    c.x[22] = uint32_t(0xfffffffeull); // mov w22, #-2
    goto L_1AA8024; // b #0x1aa8024
L_1AA8010:;
    nx::yaz0_report_header_error(yaz0_ctx_, -1); // PATCH-YAZ0-GUARD: main+1aa8010
    c.x[22] = uint32_t(0xffffffffull); // mov w22, #-1
    goto L_1AA8024; // b #0x1aa8024
L_1AA8018:;
    c.x[0] = uint64_t(c.x[20]); // mov x0, x20
    c.x[1] = uint64_t(c.x[19]); // mov x1, x19
    c.x[30] = NXB + 0x1aa8024ull; nx::yaz0_guarded_decode(c, yaz0_ctx_, main_01AA9E5C); // PATCH-YAZ0-GUARD: main+1aa8020
L_1AA8024:;
    { uint64_t a = c.x[31] + 0x20ull; auto v0 = nx::ld<uint64_t>(a + 0); auto v1 = nx::ld<uint64_t>(a + 8); c.x[29] = uint64_t(v0); c.x[30] = uint64_t(v1); } // ldp x29, x30, [sp, #0x20]
    c.x[0] = uint32_t(uint32_t(c.x[22])); // mov w0, w22
    { uint64_t a = c.x[31] + 0x10ull; auto v0 = nx::ld<uint64_t>(a + 0); auto v1 = nx::ld<uint64_t>(a + 8); c.x[20] = uint64_t(v0); c.x[19] = uint64_t(v1); } // ldp x20, x19, [sp, #0x10]
    { uint64_t a = c.x[31]; auto v0 = nx::ld<uint64_t>(a + 0); auto v1 = nx::ld<uint64_t>(a + 8); c.x[31] += 0x30ull; c.x[22] = uint64_t(v0); c.x[21] = uint64_t(v1); } // ldp x22, x21, [sp], #0x30
    return; // ret
}
#undef main_01AA9E5C

static void init_mock_nxb() {
    g_mock_nxb.assign(0x2d08000, 0);
    static uint32_t endian_idx = 0;
    static uint64_t vtable[8] = {0, 0, 0, 0, kBswapThunk, 0, 0, 0};
    uint64_t p_idx = reinterpret_cast<uint64_t>(&endian_idx);
    uint64_t p_tbl = reinterpret_cast<uint64_t>(vtable);
    std::memcpy(g_mock_nxb.data() + 0x2d07f18, &p_idx, sizeof p_idx);
    std::memcpy(g_mock_nxb.data() + 0x2d07f20, &p_tbl, sizeof p_tbl);
}

static void set_env_var(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value && *value) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

static std::vector<uint8_t> make_yaz0_header(uint32_t out_size, uint32_t align = 0) {
    std::vector<uint8_t> v(16, 0);
    v[0] = 'Y'; v[1] = 'a'; v[2] = 'z'; v[3] = '0';
    v[4] = uint8_t(out_size >> 24);
    v[5] = uint8_t(out_size >> 16);
    v[6] = uint8_t(out_size >> 8);
    v[7] = uint8_t(out_size);
    v[8] = uint8_t(align >> 24);
    v[9] = uint8_t(align >> 16);
    v[10] = uint8_t(align >> 8);
    v[11] = uint8_t(align);
    return v;
}

static void check_canaries(const std::vector<uint8_t>& buf, size_t pad, size_t payload_size) {
    for (size_t i = 0; i < pad; ++i) assert(buf[i] == 0xA5);
    for (size_t i = pad + payload_size; i < buf.size(); ++i) assert(buf[i] == 0xA5);
}

static void run_wrapper_expect_abort(uint64_t src_addr, uint32_t src_size, uint32_t dst_cap,
                                     nx::Yaz0Status expected_status, const char* asset_name = nullptr) {
    constexpr size_t kPad = 64;
    std::vector<uint8_t> dst(kPad + dst_cap + kPad, 0xA5);
    std::vector<uint8_t> guest_stack(4096, 0);
    if (asset_name) {
        uint64_t safe_str[2] = {0, reinterpret_cast<uint64_t>(asset_name)};
        nx::yaz0_note_asset(reinterpret_cast<uint64_t>(safe_str), src_addr, src_size);
    }
    nx::CPU c{};
    c.x[0] = reinterpret_cast<uint64_t>(dst.data() + kPad);
    c.x[1] = dst_cap;
    c.x[2] = src_addr;
    c.x[3] = src_size;
    c.x[31] = reinterpret_cast<uint64_t>(guest_stack.data() + guest_stack.size() - 64);
    g_decoder_called = false;
    bool aborted = false;
    try {
        main_01AA7FA0(c);
    } catch (const nx::FatalAbort&) {
        aborted = true;
    }
    assert(aborted);
    assert(!g_decoder_called);
    assert(nx::g_last_fatal.find(nx::yaz0_status_name(expected_status)) != std::string::npos);
    check_canaries(dst, kPad, 0);
}

int main() {
    init_mock_nxb();
    const fs::path root = fs::temp_directory_path() / "sp2-yaz0-guard-test";
    fs::remove_all(root);
    const fs::path dev_root = root / "dev";
    const fs::path portable_root = root / "portable";
    fs::create_directories(dev_root / "private/extract/romfs/Map");
    fs::create_directories(dev_root / "logs");
    fs::create_directories(portable_root / "game/content-0123");
    g_data_root = dev_root / "private";
    set_env_var("RECOMPLAUNCHER_DATA", nullptr);

    std::vector<uint8_t> guest_stack(4096, 0);
    auto init_cpu = [&](nx::CPU& c, uint64_t dst, uint32_t dst_cap, uint64_t src, uint32_t src_size) {
        c = nx::CPU{};
        c.x[0] = dst;
        c.x[1] = dst_cap;
        c.x[2] = src;
        c.x[3] = src_size;
        c.x[31] = reinterpret_cast<uint64_t>(guest_stack.data() + guest_stack.size() - 64);
    };

    // 1. Valid stream through actual patched main_01AA7FA0 wrapper + main_01AA9E5C decoder.
    {
        std::vector<uint8_t> src = make_yaz0_header(28, 0x20);
        src.insert(src.end(), {0xF0, 'A', 'B', 'C', 'D', 0x20, 0x03, 0x00, 0x03, 0x02});
        assert(nx::validate_yaz0_stream(src.data(), uint32_t(src.size()), 32).status == nx::Yaz0Status::Ok);

        constexpr size_t kPad = 64;
        std::vector<uint8_t> dst(kPad + 32 + kPad, 0xA5);
        nx::CPU c{};
        init_cpu(c, reinterpret_cast<uint64_t>(dst.data() + kPad), 32,
                 reinterpret_cast<uint64_t>(src.data()), uint32_t(src.size()));
        g_decoder_called = false;
        main_01AA7FA0(c);
        assert(g_decoder_called);
        assert(uint32_t(c.x[0]) == 28);
        std::string got(reinterpret_cast<char*>(dst.data() + kPad), 28);
        assert(got == "ABCDABCDABCDABCDABCDABCDABCD");
        check_canaries(dst, kPad, 28);
    }

    // 2. Valid 0-byte Yaz0 stream through actual patched main_01AA7FA0 must not call main_01AA9E5C.
    {
        std::vector<uint8_t> src = make_yaz0_header(0);
        std::vector<uint8_t> dst(64, 0xA5);
        nx::CPU c{};
        init_cpu(c, reinterpret_cast<uint64_t>(dst.data() + 16), 0,
                 reinterpret_cast<uint64_t>(src.data()), uint32_t(src.size()));
        g_decoder_called = false;
        main_01AA7FA0(c);
        assert(!g_decoder_called);
        assert(c.x[0] == 0);
        check_canaries(dst, 16, 0);
    }

#ifdef _WIN32
    // 3. P1 regression: actual patched main_01AA7FA0 with inaccessible / freed / partially unreadable source pages.
    {
        // Capture #1 (dev layout): inaccessible PAGE_NOACCESS page.
        void* noaccess = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
        assert(noaccess != nullptr);
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(noaccess), 64, 128,
                                 nx::Yaz0Status::UnreadableSource, "rom:/Map/noaccess.szs");
        VirtualFree(noaccess, 0, MEM_RELEASE);
        // Verify capture landed in dev_root/logs.
        size_t dev_caps = 0;
        for (auto& e : fs::directory_iterator(dev_root / "logs")) {
            if (e.is_directory() && e.path().filename().string().rfind("yaz0-failure-", 0) == 0) {
                ++dev_caps;
                assert(fs::exists(e.path() / "meta.json"));
            }
        }
        assert(dev_caps == 1);

        // Capture #2 (portable layout): freed page must abort cleanly AND capture into RECOMPLAUNCHER_DATA/logs.
        g_data_root = portable_root / "game/content-0123";
        set_env_var("RECOMPLAUNCHER_DATA", portable_root.string().c_str());
        void* freed = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        assert(freed != nullptr);
        std::memcpy(freed, make_yaz0_header(32).data(), 16);
        VirtualFree(freed, 0, MEM_RELEASE);
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(freed), 64, 128,
                                 nx::Yaz0Status::UnreadableSource, "rom:/Map/freed.szs");
        assert(!fs::exists(portable_root / "game/logs"));
        size_t portable_caps = 0;
        for (auto& e : fs::directory_iterator(portable_root / "logs")) {
            if (e.is_directory() && e.path().filename().string().rfind("yaz0-failure-", 0) == 0) {
                ++portable_caps;
                assert(fs::exists(e.path() / "meta.json"));
            }
        }
        assert(portable_caps == 1);

        // Two-page source: page 1 readable with valid header, page 2 PAGE_NOACCESS -> must abort as UnreadableSource.
        uint8_t* two_page = static_cast<uint8_t*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        assert(two_page != nullptr);
        std::memcpy(two_page, make_yaz0_header(32).data(), 16);
        DWORD old_prot = 0;
        assert(VirtualProtect(two_page + 4096, 4096, PAGE_NOACCESS, &old_prot));
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(two_page), 8192, 128,
                                 nx::Yaz0Status::UnreadableSource, "rom:/Map/partial_unmapped.szs");
        VirtualFree(two_page, 0, MEM_RELEASE);
        set_env_var("RECOMPLAUNCHER_DATA", nullptr);
        g_data_root = dev_root / "private";
    }
#endif

    // 4. Truncated streams, invalid distances, final-run overflow, bad magic, capacity overflow, capture cap (4 max).
    {
        std::vector<uint8_t> short_hdr = {'Y', 'a', 'z', '0', 0, 0, 0, 4};
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(short_hdr.data()), uint32_t(short_hdr.size()), 32,
                                 nx::Yaz0Status::TruncatedHeader, "rom:/Map/trunc_hdr.szs");

        auto trunc_flag = make_yaz0_header(4);
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(trunc_flag.data()), uint32_t(trunc_flag.size()), 32,
                                 nx::Yaz0Status::TruncatedInput, "rom:/Map/trunc_flag.szs");

        auto bad_magic = make_yaz0_header(4);
        bad_magic[0] = 'N';
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(bad_magic.data()), uint32_t(bad_magic.size()), 32,
                                 nx::Yaz0Status::BadMagic, "rom:/Map/bad_magic.szs");

        auto cap_over = make_yaz0_header(64);
        cap_over.push_back(0x00);
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(cap_over.data()), uint32_t(cap_over.size()), 32,
                                 nx::Yaz0Status::OutputExceedsCapacity, "rom:/Map/cap_exceeded.szs");

        auto dist_zero = make_yaz0_header(3);
        dist_zero.insert(dist_zero.end(), {0x00, 0x10, 0x00});
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(dist_zero.data()), uint32_t(dist_zero.size()), 32,
                                 nx::Yaz0Status::InvalidBackreferenceDistance, "rom:/Map/bad_dist.szs");

        auto overflow = make_yaz0_header(4);
        overflow.insert(overflow.end(), {0x80, 'A', 0x30, 0x00});
        run_wrapper_expect_abort(reinterpret_cast<uint64_t>(overflow.data()), uint32_t(overflow.size()), 32,
                                 nx::Yaz0Status::RunLengthOverflow, "rom:/Map/final_overflow.szs");

        // Total captures across dev + portable must be bounded to kMaxCaptures (4).
        size_t total_caps = 0;
        for (const auto& dir : {dev_root / "logs", portable_root / "logs"}) {
            for (auto& e : fs::directory_iterator(dir)) {
                if (e.is_directory() && e.path().filename().string().rfind("yaz0-failure-", 0) == 0) ++total_caps;
            }
        }
        assert(total_caps == 4);
    }

    // 5. Additional pure stream validator edge cases.
    {
        auto trunc_lit = make_yaz0_header(2);
        trunc_lit.insert(trunc_lit.end(), {0x80});
        assert(nx::validate_yaz0_stream(trunc_lit.data(), uint32_t(trunc_lit.size()), 32).status ==
               nx::Yaz0Status::TruncatedInput);

        auto trunc_pair = make_yaz0_header(4);
        trunc_pair.insert(trunc_pair.end(), {0x80, 'A', 0x10});
        assert(nx::validate_yaz0_stream(trunc_pair.data(), uint32_t(trunc_pair.size()), 32).status ==
               nx::Yaz0Status::TruncatedInput);

        auto trunc_ext = make_yaz0_header(20);
        trunc_ext.insert(trunc_ext.end(), {0x80, 'A', 0x00, 0x00});
        assert(nx::validate_yaz0_stream(trunc_ext.data(), uint32_t(trunc_ext.size()), 32).status ==
               nx::Yaz0Status::TruncatedInput);
    }

    // 6. Concurrent source mutation detection.
    {
        static std::vector<uint8_t>* g_mut_src = nullptr;
        std::vector<uint8_t> src = make_yaz0_header(4);
        src.insert(src.end(), {0xF0, 'A', 'B', 'C', 'D'});
        g_mut_src = &src;
        std::vector<uint8_t> dst(64, 0xA5);
        nx::CPU c{};
        init_cpu(c, reinterpret_cast<uint64_t>(dst.data() + 16), 32,
                 reinterpret_cast<uint64_t>(src.data()), uint32_t(src.size()));
        nx::Yaz0CallContext ctx = nx::yaz0_enter(c);
        bool aborted = false;
        try {
            nx::yaz0_guarded_decode(c, ctx, [](nx::CPU& cpu) {
                main_01AA9E5C(cpu);
                (*g_mut_src)[g_mut_src->size() - 1] ^= 0xFFu;
            });
        } catch (const nx::FatalAbort&) {
            aborted = true;
        }
        assert(aborted);
        assert(nx::g_last_fatal.find("concurrent_mutation") != std::string::npos);
    }

    // 7. Real hle_fs.cpp MountRom + GetFileSize + ReadFileOut + ReadFile + read correlation + concurrent GetFileSize/ReadFileOut.
    {
        std::vector<uint8_t> file_bytes = make_yaz0_header(8);
        file_bytes.insert(file_bytes.end(), {0xF0, 'S', 'P', 'L', 'A', 0x20, 0x03});  // "SPLASPLA"
        const fs::path szs_path = dev_root / "private/extract/romfs/Map/TestAsset.szs";
        {
            std::ofstream out(szs_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(file_bytes.data()), file_bytes.size());
        }

        auto call_hle = [](const char* sym, nx::CPU& c) {
            auto it = test_hles().find(sym);
            assert(it != test_hles().end());
            it->second(c);
        };

        nx::CPU c{};
        const char* mount_name = "rom";
        c.x[0] = reinterpret_cast<uint64_t>(mount_name);
        call_hle("_ZN2nn2fs8MountRomEPKc", c);
        assert(c.x[0] == 0);

        uint64_t fh = 0;
        const char* guest_path = "rom:/Map/TestAsset.szs";
        c.x[0] = reinterpret_cast<uint64_t>(&fh);
        c.x[1] = reinterpret_cast<uint64_t>(guest_path);
        c.x[2] = 1;
        call_hle("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", c);
        assert(c.x[0] == 0 && fh != 0);

        int64_t fsize = -1;
        c.x[0] = reinterpret_cast<uint64_t>(&fsize);
        c.x[1] = fh;
        call_hle("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", c);
        assert(c.x[0] == 0 && fsize == int64_t(file_bytes.size()));

        uint64_t bytes_read = 999;
        std::vector<uint8_t> rbuf(64, 0xCC);
        c.x[0] = reinterpret_cast<uint64_t>(&bytes_read);
        c.x[1] = fh;
        c.x[2] = uint64_t(int64_t(-5));
        c.x[3] = reinterpret_cast<uint64_t>(rbuf.data());
        c.x[4] = 32;
        call_hle("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm", c);
        assert(c.x[0] != 0 && bytes_read == 0);

        c.x[0] = reinterpret_cast<uint64_t>(&bytes_read);
        c.x[1] = fh;
        c.x[2] = 0;
        c.x[3] = reinterpret_cast<uint64_t>(rbuf.data());
        c.x[4] = 32;
        call_hle("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm", c);
        assert(c.x[0] == 0 && bytes_read == file_bytes.size());

        c.x[0] = fh;
        c.x[1] = 0;
        c.x[2] = reinterpret_cast<uint64_t>(rbuf.data());
        c.x[3] = 32;
        call_hle("_ZN2nn2fs8ReadFileENS0_10FileHandleElPvm", c);
        assert(c.x[0] != 0);

        nx::FsReadRecord rec{};
        assert(nx::fs_lookup_read(reinterpret_cast<uint64_t>(rbuf.data()), rec));
        assert(std::string(rec.path) == "rom:/Map/TestAsset.szs");
        assert(rec.actual == file_bytes.size() && rec.file_size == int64_t(file_bytes.size()));

        std::thread t1([&] {
            for (int i = 0; i < 200; ++i) {
                int64_t s = -1;
                nx::CPU tc{};
                tc.x[0] = reinterpret_cast<uint64_t>(&s);
                tc.x[1] = fh;
                call_hle("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", tc);
                assert(tc.x[0] == 0 && s == int64_t(file_bytes.size()));
            }
        });
        std::thread t2([&] {
            std::vector<uint8_t> tmp(32);
            for (int i = 0; i < 200; ++i) {
                uint64_t n = 0;
                nx::CPU tc{};
                tc.x[0] = reinterpret_cast<uint64_t>(&n);
                tc.x[1] = fh;
                tc.x[2] = 0;
                tc.x[3] = reinterpret_cast<uint64_t>(tmp.data());
                tc.x[4] = 32;
                call_hle("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm", tc);
                assert(tc.x[0] == 0 && n == file_bytes.size());
                assert(std::memcmp(tmp.data(), file_bytes.data(), file_bytes.size()) == 0);
            }
        });
        t1.join();
        t2.join();

        std::vector<uint8_t> out(64, 0xA5);
        init_cpu(c, reinterpret_cast<uint64_t>(out.data() + 16), 32,
                 reinterpret_cast<uint64_t>(rbuf.data()), uint32_t(bytes_read));
        g_decoder_called = false;
        main_01AA7FA0(c);
        assert(g_decoder_called && uint32_t(c.x[0]) == 8);
        assert(std::string(reinterpret_cast<char*>(out.data() + 16), 8) == "SPLASPLA");
        check_canaries(out, 16, 8);

        c.x[0] = fh;
        call_hle("_ZN2nn2fs9CloseFileENS0_10FileHandleE", c);
    }

    // 8. Local game candidate assets (if available in sp2-issue-crash-20261204) also pass through patched main_01AA7FA0.
    for (const char* p : {
             "D:\\nintendo\\sp2-issue-crash-20261204\\Fld_ShakeupTutorial1_Cop.szs",
             "D:\\nintendo\\sp2-issue-crash-20261204\\Fld_ShakeupTutorial2_Cop.szs",
         }) {
        if (!fs::exists(p)) continue;
        std::ifstream f(p, std::ios::binary);
        std::vector<uint8_t> src((std::istreambuf_iterator<char>(f)), {});
        assert(src.size() > 16);
        const uint32_t expected = (uint32_t(src[4]) << 24) | (uint32_t(src[5]) << 16) |
                                  (uint32_t(src[6]) << 8) | uint32_t(src[7]);
        const uint32_t cap = (expected + 31u) & ~31u;
        constexpr size_t kPad = 64;
        std::vector<uint8_t> dst(kPad + cap + kPad, 0xA5);
        nx::CPU c{};
        init_cpu(c, reinterpret_cast<uint64_t>(dst.data() + kPad), cap,
                 reinterpret_cast<uint64_t>(src.data()), uint32_t(src.size()));
        g_decoder_called = false;
        main_01AA7FA0(c);
        assert(g_decoder_called && uint32_t(c.x[0]) == expected);
        check_canaries(dst, kPad, expected);
    }

    fs::remove_all(root);
    std::cout << "PASS: patched wrapper + inaccessible source + dev/portable capture + hle_fs + canary checks\n";
    return 0;
}
