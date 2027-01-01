// Production HLE and overlay; isolated host files only, never guest execution.
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <nx/runtime.h>
#undef NX_HLE
#define NX_HLE(symbol, function)
#include "hle_fs.cpp"

namespace nx {
bool g_trace = false;
std::atomic<uint64_t> g_frame{0};
void log(const char*, ...) {}
namespace plat {
std::string data_root() { return std::getenv("NX_TEST_DATA"); }
uint64_t monotonic_ns() { return std::chrono::steady_clock::now().time_since_epoch().count(); }
FILE* fopen_utf8(const std::string& path, const char* mode) {
    const auto p = std::filesystem::u8path(path);
    const std::wstring m(mode, mode + std::strlen(mode));
    return _wfopen(p.c_str(), m.c_str());
}
int64_t ftell64(FILE* f) { return _ftelli64(f); }
int fseek64(FILE* f, int64_t offset, int origin) { return _fseeki64(f, offset, origin); }
uint64_t read_at(FILE* f, int64_t offset, void* buffer, uint64_t size) {
    if (fseek64(f, offset, SEEK_SET)) return 0;
    return std::fread(buffer, 1, size_t(size), f);
}
}
}
static void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary); out << text; out.close(); assert(out);
}
static uint64_t ptr(const void* p) { return reinterpret_cast<uint64_t>(p); }
int main(int argc, char** argv) {
    try {
    using namespace nx;
    const auto root = fs::u8path(plat::data_root());
    if (argc == 2 && std::string(argv[1]) == "inventory") {
        RomfsMods mods; mods.load(plat::mods_root());
        for (const auto& path : mods.roots()) std::cout << path.string() << '\n';
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "escape-check") {
        RomfsMods mods; mods.load(root / "mods");
        MountedContentPath bound; assert(bound.bind(root / "extract/romfs"));
        assert(mods.resolve(bound, "escape/secret").empty());
        std::vector<fs::directory_entry> entries;
        assert(!mods.list(bound, "", entries));
        bool rejected = false;
        try { (void)romfs_mods_identity(); } catch (const std::exception&) { rejected = true; }
        assert(rejected);
        std::cout << "PASS junction escape and cache-fingerprint rejection\n";
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "identity") {
        std::cout << romfs_mods_identity() << '\n'; return 0;
    }
    assert(!fs::exists(root));
    const auto base = root / "extract/romfs";
    const auto low = root / "mods/10-low/romfs";
    const auto high = root / "mods/90-high/atmosphere/contents/01003BC0000A0000/romfs";
    write(base / "Map/shared.bin", "base"); write(base / "Map/base.bin", "original");
    write(base / "blocked/child.bin", "base child");
    write(low / "Map/shared.bin", "low"); write(high / "Map/shared.bin", "high");
    write(high / "Map/new.bin", "added"); write(high / "blocked", "file wins");
    write(root / "mods/.disabled/romfs/Map/shared.bin", "disabled");
    write(root / "mods/EUR/atmosphere/contents/0100F8F0000A2000/exefs/subsdk7", "not loaded");
    RomfsMods mods; mods.load(root / "mods"); assert(mods.roots().size() == 2);
    MountedContentPath bound; assert(bound.bind(base));
    assert(mods.resolve(bound, "Map/shared.bin") == fs::canonical(high / "Map/shared.bin"));
    assert(mods.resolve(bound, "Map\\base.bin") == fs::canonical(base / "Map/base.bin"));
    for (const auto& invalid : {"../outside", "C:/outside", "Map/file:stream", "Map/../base.bin", "Map/file. ", "/Map"})
        assert(mods.resolve(bound, invalid).empty());
    std::vector<fs::directory_entry> entries;
    assert(mods.list(bound, "Map", entries) && entries.size() == 3);
    assert(entries[0].path().filename() == "base.bin" && entries[1].path().filename() == "new.bin");
    assert(!mods.list(bound, "blocked", entries));
    CPU c{}; c.x[0] = ptr("content"); MountRom(c); assert(c.x[0] == kOk);
    const auto identity = romfs_mods_identity(); assert(identity.size() == 40);
    assert(plat::graphics_cache_root() != plat::cache_root());
    assert(fs::is_directory(fs::u8path(plat::graphics_cache_root())));
    uint64_t handle = 0; c.x[0] = ptr(&handle); c.x[1] = ptr("content:/Map/shared.bin"); c.x[2] = 1;
    OpenFile(c); assert(c.x[0] == kOk && handle);
    char text[4]{}; c.x[0] = handle; c.x[1] = 0; c.x[2] = ptr(text); c.x[3] = 4;
    ReadFile(c); assert(c.x[0] == kOk && std::string(text, 4) == "high");
    c.x[0] = handle; SetFileSize(c); assert(c.x[0] == kReadOnly);
    c.x[0] = handle; CloseFile(c);
    c.x[0] = ptr(&handle); c.x[1] = ptr("content:/Map/shared.bin"); c.x[2] = 2;
    OpenFile(c); assert(c.x[0] != kOk);
    c.x[0] = ptr("content:/Map/shared.bin"); DeleteFile(c); assert(c.x[0] != kOk);
    c.x[0] = ptr("content:/Map/created.bin"); c.x[1] = 4; CreateFile(c); assert(c.x[0] != kOk);
    assert(read_game_file("Map/shared.bin") == "high");
    assert(read_game_file("Map/base.bin") == "original");
    assert(read_game_file("../outside").empty());
    c.x[0] = ptr(&handle); c.x[1] = ptr("content:/Map"); c.x[2] = 2;
    OpenDirectory(c); assert(c.x[0] == kOk);
    int64_t count = 0; c.x[0] = ptr(&count); c.x[1] = handle;
    GetDirectoryEntryCount(c); assert(c.x[0] == kOk && count == 3);
    unsigned char records[3 * 0x310]{};
    c.x[0] = ptr(&count); c.x[1] = ptr(records); c.x[2] = handle; c.x[3] = 3;
    ReadDirectory(c); assert(c.x[0] == kOk && count == 3);
    assert(std::string(reinterpret_cast<char*>(records)) == "base.bin");
    assert(std::string(reinterpret_cast<char*>(records + 0x310)) == "new.bin");
    assert(std::string(reinterpret_cast<char*>(records + 2 * 0x310)) == "shared.bin");
    int64_t listed_size = 0; std::memcpy(&listed_size, records + 2 * 0x310 + 0x308, sizeof listed_size);
    assert(listed_size == 4);
    c.x[0] = handle; CloseDirectory(c);
    write(root / "aoc/1/romfs/Map/shared.bin", "aoc");
    assert(mount("addon", root / "aoc/1/romfs", true));
    assert(resolve("addon:/Map/shared.bin") == fs::canonical(root / "aoc/1/romfs/Map/shared.bin"));
    assert(mount("save", root / "save"));
    assert(resolve("save:/Map/shared.bin", true) == fs::weakly_canonical(root / "save/Map/shared.bin"));
    std::error_code ec;
    write(root / "outside/secret", "secret");
    fs::create_directory_symlink(root / "outside", high / "escape", ec);
    if (!ec) {
        assert(mods.resolve(bound, "escape/secret").empty());
        assert(!mods.list(bound, "", entries));
        fs::remove(high / "escape");
    } else std::cout << "SKIP symlink fixture: " << ec.message() << '\n';
    std::cout << "PASS RomFS production HLE: priority, fallback, merged directories, validation, read-only, AOC/save isolation\n";
    return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 2; }
}
