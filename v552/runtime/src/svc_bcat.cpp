// Read-only, explicitly configured local BCAT delivery cache. No network or save writes.
#include "ipc.h"
#include "mounted_content_path.h"
#include "platform.h"
#include <nx/local_festival.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <mutex>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace nx {
namespace {
namespace fs = std::filesystem;
constexpr uint32_t bcat_error(uint32_t description) { return (description << 9) | 122; }
constexpr auto invalid = bcat_error(1), not_found = bcat_error(2), already_open = bcat_error(6);
constexpr auto not_open = bcat_error(7), verification_failed = bcat_error(81), unsupported = bcat_error(98);

// DirectoryName/FileName are fixed 0x20-byte, NUL-terminated ASCII fields.
bool valid_name(const std::string& name, bool file) {
    if (name.empty() || name.size() >= 32 || name.back() == '.') return false;
    for (unsigned char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == (file ? '.' : '-'))) return false;
    // Exclude Windows device aliases, even though they satisfy the BCAT character rules.
    auto stem = name.substr(0, name.find('.'));
    for (char& c : stem) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
        (stem.size() == 4 && (stem.substr(0, 3) == "COM" || stem.substr(0, 3) == "LPT") &&
         stem[3] >= '1' && stem[3] <= '9')) return false;
    return true;
}
bool argument_name(const IpcCtx& c, size_t offset, bool file, std::string& name) {
    if (!c.in || offset > c.in_size || c.in_size - offset < 32) return false;
    const auto* begin = reinterpret_cast<const char*>(c.in + offset);
    const auto* end = static_cast<const char*>(std::memchr(begin, 0, 32));
    if (!end) return false;
    name.assign(begin, end);
    return valid_name(name, file);
}
bool valid_output(Buffer b) {
    return (!b.size || b.addr) && b.size <= uint64_t(INT64_MAX) && b.addr <= UINT64_MAX - b.size;
}
Buffer delivery_output(const IpcCtx& c) {
    // Preserve malformed descriptors for validation; out_buf() hides null-address B buffers.
    return !c.b.empty() ? c.b.front() : (!c.c.empty() ? c.c.front() : Buffer{});
}

struct LocalBcat : Service {
    explicit LocalBcat(const char* name) : Service(name) {}
    uint32_t handle(IpcCtx& c) override {
        const auto it = cmds.find(c.cmd);
        if (it == cmds.end()) {
            log("bcat: unsupported %s command %u", name.c_str(), c.cmd);
            return unsupported;
        }
        return it->second(c);
    }
};

struct DeliveryRoot {
    fs::path root;
    MountedContentPath bound;
    bool configured = false;
    explicit DeliveryRoot() {
        if (const char* value = std::getenv("NX_BCAT_ROOT"); value && *value) {
            configured = true;
            root = fs::u8path(value);
            if (!bound.bind(root)) root.clear();
        }
    }
    fs::path resolve(const std::string& relative) const {
        return root.empty() ? fs::path{} : bound.resolve(relative);
    }
    uint32_t directories(std::vector<std::string>& names) const {
        names.clear();
        if (!configured) return 0; // An unconfigured delivery cache is empty, not a missing service.
        auto path = resolve("");
        if (path.empty()) return not_found;
        std::error_code ec;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = it->path().filename().string();
            if (!valid_name(name, false)) continue;
            const auto safe = resolve(name);
            if (safe.empty()) return invalid;
            if (fs::is_directory(safe, ec)) names.push_back(name);
        }
        if (ec) return not_found;
        std::sort(names.begin(), names.end());
        return 0;
    }
};

// Use the OS implementation for the protocol's MD5 digest, not a new hash implementation.
bool file_digest(FILE* file, uint64_t& size, std::array<uint8_t, 16>& digest) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_MD5_ALGORITHM, nullptr, 0) < 0) return false;
    bool ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::array<uint8_t, 65536> bytes;
    size = 0;
    while (ok) {
        const auto n = std::fread(bytes.data(), 1, bytes.size(), file);
        if (n) {
            size += n;
            ok = size <= uint64_t(INT64_MAX) && BCryptHashData(hash, bytes.data(), ULONG(n), 0) >= 0;
        }
        if (n < bytes.size()) { ok = ok && !std::ferror(file); break; }
    }
    if (ok) ok = BCryptFinishHash(hash, digest.data(), ULONG(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok && plat::fseek64(file, 0, SEEK_SET) == 0;
#else
    return false;
#endif
}

struct DeliveryFile : LocalBcat {
    std::shared_ptr<DeliveryRoot> delivery;
    std::mutex mutex;
    FILE* file = nullptr;
    uint64_t size = 0;
    std::array<uint8_t, 16> digest{};
    explicit DeliveryFile(std::shared_ptr<DeliveryRoot> root)
        : LocalBcat("IDeliveryCacheFileService"), delivery(std::move(root)) {
        cmds[0] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (file) return already_open;
            std::string directory, name;
            if (!argument_name(c, 0, false, directory) || !argument_name(c, 32, true, name)) return invalid;
            const auto path = delivery->resolve(directory + "/" + name);
            std::error_code ec;
            if (path.empty() || !fs::is_regular_file(path, ec) || ec) return not_found;
            FILE* candidate = plat::fopen_utf8(path.string(), "rb");
            if (!candidate) return not_found;
            if (!file_digest(candidate, size, digest)) { std::fclose(candidate); return verification_failed; }
            file = candidate;
            log("bcat: local Open(%s/%s), %llu bytes", directory.c_str(), name.c_str(), (unsigned long long)size);
            return 0u;
        };
        cmds[1] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (!file) return not_open;
            const auto out = delivery_output(c);
            if (!c.in || c.in_size < 8 || !valid_output(out)) return invalid;
            const auto offset = c.arg<int64_t>(0);
            if (offset < 0 || uint64_t(offset) > size) return invalid;
            const auto count = size_t(std::min(out.size, size - uint64_t(offset)));
            if (plat::fseek64(file, offset, SEEK_SET) != 0) return verification_failed;
            const auto read = count ? std::fread(reinterpret_cast<void*>(out.addr), 1, count, file) : 0;
            if (read != count || std::ferror(file)) return verification_failed;
            c.push<int64_t>(int64_t(read));
            return 0u;
        };
        cmds[2] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (!file) return not_open;
            c.push<int64_t>(int64_t(size)); return 0u;
        };
        cmds[3] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (!file) return not_open;
            c.push(digest); return 0u;
        };
    }
    ~DeliveryFile() override { if (file) std::fclose(file); }
};

struct DeliveryEntry {
    std::array<char, 32> name{};
    int64_t size = 0;
    std::array<uint8_t, 16> digest{};
};
static_assert(sizeof(DeliveryEntry) == 0x38 && offsetof(DeliveryEntry, digest) == 0x28);

struct DeliveryDirectory : LocalBcat {
    std::shared_ptr<DeliveryRoot> delivery;
    std::mutex mutex;
    bool opened = false;
    std::vector<DeliveryEntry> entries;
    explicit DeliveryDirectory(std::shared_ptr<DeliveryRoot> root)
        : LocalBcat("IDeliveryCacheDirectoryService"), delivery(std::move(root)) {
        cmds[0] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (opened) return already_open;
            std::string directory;
            if (!argument_name(c, 0, false, directory)) return invalid;
            auto path = delivery->resolve(directory);
            std::error_code ec;
            if (path.empty() || !fs::is_directory(path, ec) || ec) return not_found;
            std::vector<DeliveryEntry> pending;
            for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
                const auto name = it->path().filename().string();
                if (!valid_name(name, true)) continue;
                const auto safe = delivery->resolve(directory + "/" + name);
                if (safe.empty()) return invalid;
                if (!fs::is_regular_file(safe, ec)) continue;
                DeliveryEntry entry;
                std::memcpy(entry.name.data(), name.data(), name.size());
                FILE* file = plat::fopen_utf8(safe.string(), "rb");
                if (!file) return not_found;
                uint64_t size;
                const bool ok = file_digest(file, size, entry.digest);
                std::fclose(file);
                if (!ok) return verification_failed;
                entry.size = int64_t(size);
                pending.push_back(entry);
                if (pending.size() > size_t(INT32_MAX)) return invalid;
            }
            if (ec) return not_found;
            std::sort(pending.begin(), pending.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
            entries = std::move(pending);
            opened = true;
            log("bcat: local directory %s, %zu files", directory.c_str(), entries.size());
            return 0u;
        };
        cmds[1] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (!opened) return not_open;
            const auto out = delivery_output(c);
            if (!valid_output(out) || out.size % sizeof(DeliveryEntry)) return invalid;
            const auto count = std::min(entries.size(), size_t(out.size / sizeof(DeliveryEntry)));
            // BCAT Read starts at entry zero on every call; it is not a directory cursor.
            if (count) std::memcpy(reinterpret_cast<void*>(out.addr), entries.data(), count * sizeof(DeliveryEntry));
            c.push<int32_t>(int32_t(count)); return 0u;
        };
        cmds[2] = [this](IpcCtx& c) {
            std::lock_guard lock(mutex);
            if (!opened) return not_open;
            c.push<int32_t>(int32_t(entries.size())); return 0u;
        };
    }
};

std::shared_ptr<Service> delivery_storage(std::shared_ptr<DeliveryRoot> root) {
    auto service = std::make_shared<LocalBcat>("IDeliveryCacheStorageService");
    service->cmds[0] = [root](IpcCtx& c) { c.push_object(std::make_shared<DeliveryFile>(root)); return 0u; };
    service->cmds[1] = [root](IpcCtx& c) { c.push_object(std::make_shared<DeliveryDirectory>(root)); return 0u; };
    service->cmds[10] = [root](IpcCtx& c) {
        const auto out = delivery_output(c);
        if (!valid_output(out) || out.size % 32) return invalid;
        std::vector<std::string> names;
        if (auto rc = root->directories(names)) return rc;
        const auto count = std::min(names.size(), size_t(out.size / 32));
        if (count > size_t(INT32_MAX)) return invalid;
        for (size_t i = 0; i < count; ++i) {
            std::array<char, 32> name{};
            std::memcpy(name.data(), names[i].data(), names[i].size());
            std::memcpy(reinterpret_cast<void*>(out.addr + i * 32), name.data(), name.size());
        }
        c.push<int32_t>(int32_t(count)); return 0u;
    };
    return service;
}

std::shared_ptr<Service> delivery_progress() {
    auto service = std::make_shared<LocalBcat>("IDeliveryCacheProgressService");
    auto event = std::make_shared<KEvent>();
    event->state = std::make_shared<EventState>();
    event->state->signaled = true;
    service->cmds[0] = [event](IpcCtx& c) { c.out_copy.push_back(handle_add(event)); return 0u; };
    service->cmds[1] = [](IpcCtx& c) {
        const auto out = delivery_output(c);
        if (!valid_output(out) || out.size < 0x200) return invalid;
        std::array<uint32_t, 0x80> progress{};
        progress[0] = 9; // Done: configured local files are already delivered. No download occurs.
        std::memcpy(reinterpret_cast<void*>(out.addr), progress.data(), sizeof(progress));
        return 0u;
    };
    return service;
}

std::shared_ptr<Service> bcat_creator() {
    auto service = std::make_shared<LocalBcat>("bcat:u");
    auto root = std::make_shared<DeliveryRoot>();
    service->cmds[0] = [root](IpcCtx& c) {
        if (!c.in || c.in_size < 8) return invalid;
        auto bcat = std::make_shared<LocalBcat>("IBcatService");
        bcat->cmds[10100] = [root](IpcCtx& c) {
            if (!c.in || c.in_size < 8) return invalid;
            if (!root->configured) return not_found;
            std::vector<std::string> names;
            if (auto rc = root->directories(names)) return rc;
            c.push_object(delivery_progress()); return 0u;
        };
        c.push_object(bcat); return 0u;
    };
    for (uint32_t command : {1u, 2u}) service->cmds[command] = [root, command](IpcCtx& c) {
        if (!c.in || c.in_size < 8) return invalid;
        if (command == 2 && c.arg<uint64_t>(0) != 0x01003bc0000a0000ull) return not_found;
        c.push_object(delivery_storage(root)); return 0u;
    };
    return service;
}
ServiceRegistrar r_bcat_u("bcat:u", bcat_creator);
} // namespace

bool list_local_bcat_files(const std::string& directory, std::vector<std::string>& names) {
    names.clear();
    if (!valid_name(directory, false)) return false;
    DeliveryDirectory service(std::make_shared<DeliveryRoot>());
    std::array<char, 32> argument{};
    std::memcpy(argument.data(), directory.data(), directory.size());
    IpcCtx open;
    open.in = reinterpret_cast<const uint8_t*>(argument.data());
    open.in_size = argument.size();
    if (service.handle(open) || service.entries.size() > 100) return false;
    for (const auto& entry : service.entries) names.emplace_back(entry.name.data());
    return true;
}

bool read_local_bcat_file(const std::string& directory, const std::string& name,
                          std::vector<uint8_t>& bytes) {
    bytes.clear();
    if (!valid_name(directory, false) || !valid_name(name, true)) return false;
    DeliveryFile file(std::make_shared<DeliveryRoot>());
    std::array<char, 64> names{};
    std::memcpy(names.data(), directory.data(), directory.size());
    std::memcpy(names.data() + 32, name.data(), name.size());
    IpcCtx open;
    open.in = reinterpret_cast<const uint8_t*>(names.data());
    open.in_size = names.size();
    if (file.handle(open) || !file.size || file.size > 32 * 1024 * 1024) return false;
    std::vector<uint8_t> pending(size_t(file.size));
    int64_t offset = 0;
    IpcCtx read;
    read.cmd = 1;
    read.in = reinterpret_cast<const uint8_t*>(&offset);
    read.in_size = sizeof(offset);
    read.b.push_back({reinterpret_cast<uint64_t>(pending.data()), pending.size()});
    if (file.handle(read) || read.out.size() != sizeof(int64_t)) return false;
    int64_t count;
    std::memcpy(&count, read.out.data(), sizeof(count));
    if (count != int64_t(pending.size())) return false;
    bytes = std::move(pending);
    return true;
}
} // namespace nx
