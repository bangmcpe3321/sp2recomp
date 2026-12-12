// Main build 592c7051a4e620563d0296096d8f0ac5 only; see patch_tutorial_skip.py.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

#include <nx/runtime.h>
#include <nx/tutorial_skip.h>

namespace nx {
namespace {

struct Progress {
    TutorialPhase phase = TutorialPhase::Aim;
    uint64_t owner = 0;
    uint64_t actor = 0;
    unsigned ticks = 0;
    bool finished = false;
};

std::mutex progress_lock;
Progress progress;
bool prepared = false;
std::atomic<bool> disabled_for_launch{false};
constexpr unsigned kDelay = 180;

namespace fs = std::filesystem;

void plain_path(const fs::path& path) {
    // Check ancestors too: a regular file beneath a junction is still linked
    // outside the intended save tree. Reject all Windows reparse-point kinds.
    for (auto part = path; !part.empty(); part = part.parent_path()) {
        if (fs::is_symlink(fs::symlink_status(part)))
            throw std::runtime_error("linked save/backup path");
#ifdef _WIN32
        const DWORD attrs = GetFileAttributesW(part.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("inaccessible or linked save/backup path");
#endif
        if (part == part.parent_path()) break;
    }
}

std::vector<fs::path> save_entries(const fs::path& user) {
    plain_path(user);
    if (!fs::is_directory(user)) throw std::runtime_error("save root is not a directory");
    std::vector<fs::path> entries;
    for (const auto& entry : fs::recursive_directory_iterator(user)) {
        plain_path(entry.path());
        if (!entry.is_directory() && !entry.is_regular_file())
            throw std::runtime_error("unsupported save entry");
        entries.push_back(entry.path().lexically_relative(user));
    }
    std::sort(entries.begin(), entries.end());
    return entries;
}

bool same_file(const fs::path& a, const fs::path& b) {
    if (fs::file_size(a) != fs::file_size(b)) return false;
    std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
    if (!left || !right) return false;
    std::array<char, 64 * 1024> x, y;
    do {
        left.read(x.data(), x.size());
        right.read(y.data(), y.size());
        if (left.bad() || right.bad() || left.gcount() != right.gcount() ||
            std::memcmp(x.data(), y.data(), size_t(left.gcount())) != 0) return false;
    } while (!left.eof());
    return right.eof();
}

}  // namespace

bool tutorial_skip_enabled() {
    const char* option = std::getenv("NX_SKIP_TUTORIAL");
    return option && std::strcmp(option, "1") == 0 && !disabled_for_launch.load(std::memory_order_acquire);
}

void tutorial_skip_prepare(const std::string& data_root) {
    if (!tutorial_skip_enabled()) {
        log("tutorial skip: disabled (NX_SKIP_TUTORIAL)");
        return;
    }
    std::lock_guard lock(progress_lock);
    if (prepared || disabled_for_launch.load(std::memory_order_relaxed)) return;
    try {
        const char* portable = std::getenv("RECOMPLAUNCHER_DATA");
        const bool is_portable = portable && *portable;
        const fs::path input = fs::u8path(is_portable ? std::string(portable) : data_root);
        for (const auto& part : input) {
            // Absolute-path normalization must not hide a junction followed by
            // '..' before plain_path gets to inspect the original ancestors.
            if (part == "..") throw std::runtime_error("parent traversal in data-root path");
        }
        const fs::path root = fs::absolute(input);
        plain_path(root);
        if (!fs::is_directory(root)) throw std::runtime_error("data root is not a directory");
        // Match hle_fs/plat::save_root: portable saves are outside the extracted
        // content generation. Development runs retain the whole user backup.
        const fs::path user = root / (is_portable ? "saves" : "user");
        const bool has_user = fs::exists(fs::symlink_status(user));
        const auto entries = has_user ? save_entries(user) : std::vector<fs::path>{};
        const fs::path parent = root / "tutorial-skip-backups";
        fs::create_directory(parent);
        plain_path(parent);
        const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        fs::path backup;
        for (unsigned n = 0; n < 100; ++n) {
            const auto candidate = parent / (std::to_string(stamp) + "-" + std::to_string(n));
            if (fs::create_directory(candidate)) { backup = candidate; break; }
        }
        if (backup.empty()) throw std::runtime_error("cannot create a unique save backup");
        if (has_user) {
            const fs::path destination = backup / (is_portable ? "saves-before" : "user-before");
            fs::create_directory(destination);
            for (const auto& relative : entries) {
                const fs::path source = user / relative, target = destination / relative;
                plain_path(source);
                if (fs::is_directory(source)) fs::create_directories(target);
                else {
                    fs::create_directories(target.parent_path());
                    if (!fs::copy_file(source, target) || !same_file(source, target))
                        throw std::runtime_error("save backup byte verification failed");
                }
            }
            if (save_entries(user) != entries) throw std::runtime_error("save tree changed during backup");
            for (const auto& relative : entries) {
                const auto source = user / relative;
                plain_path(source);
                if (fs::is_regular_file(source) && !same_file(source, destination / relative))
                    throw std::runtime_error("save changed during backup verification");
            }
        } else if (fs::exists(fs::symlink_status(user))) {
            throw std::runtime_error("save tree appeared during backup");
        }
        std::ofstream marker(backup / "backup-complete.txt");
        marker << (has_user ? "Verified tutorial-skip save backup.\n" : "No existing save directory was present.\n");
        marker.close();
        if (!marker) throw std::runtime_error("cannot record save backup completion");
        const auto encoded = backup.u8string();
        log("tutorial skip: enabled in v5.5.2 EXE; verified save backup: %s",
            std::string(encoded.begin(), encoded.end()).c_str());
        prepared = true;
    } catch (const std::exception& error) {
        disabled_for_launch.store(true, std::memory_order_release);
        progress = {};
        log("tutorial skip: WARNING: save backup unavailable (%s); skipping disabled for this launch; attempting normal startup without tutorial-skip changes", error.what());
    }
}

void tutorial_skip_tick(TutorialPhase phase, uint64_t owner, uint64_t actor) {
    if (!tutorial_skip_enabled()) return;

    std::lock_guard lock(progress_lock);
    if (disabled_for_launch.load(std::memory_order_relaxed)) return;
    if (!prepared) {
        disabled_for_launch.store(true, std::memory_order_release);
        log("tutorial skip: WARNING: no verified save backup; skipping disabled for this launch");
        return;
    }
    uint64_t offset;
    const char* name;
    switch (phase) {
        case TutorialPhase::Aim: offset = 0x6e9; name = "aim"; break;
        case TutorialPhase::Shot: offset = 0x6e9; name = "shot"; break;
        case TutorialPhase::Move: offset = 0x66c; name = "move"; break;
        default: fatal("tutorial skip: invalid phase");
    }
    if (!owner || !actor) {
        progress = {};
        return;
    }
    if (actor > std::numeric_limits<uint64_t>::max() - offset)
        fatal("tutorial skip: actor address overflow");
    const uint64_t goal = actor + offset;
    const VmInfo memory = vm_query(goal);
    if ((memory.perm & 3) != 3 || goal < memory.addr || goal - memory.addr >= memory.size)
        fatal("tutorial skip: goal byte is not readable/writable guest memory");

    if (progress.phase != phase || progress.owner != owner || progress.actor != actor)
        progress = {phase, owner, actor};
    if (ld<uint8_t>(goal)) {
        // Already completed normally: preserve its value and restart the delay
        // if the game later reuses this actor with a cleared goal.
        progress.ticks = 0;
        progress.finished = true;
        return;
    }
    if (progress.finished) progress = {phase, owner, actor};
    if (++progress.ticks < kDelay) return;

    st<uint8_t>(goal, 1);
    progress.finished = true;
    log("tutorial skip: v5.5.2 %s goal marked after %u updates; using normal game transition", name, kDelay);
}

}  // namespace nx
