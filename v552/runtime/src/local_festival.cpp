#include <nx/local_festival.h>
#include <nx/festival_clock.h>
#include <nx/runtime.h>
#include <algorithm>
#include <cstdlib>
#include <map>
#include <mutex>
#include <stdexcept>

namespace nx {
bool local_festival_enabled() {
    const char* flag = std::getenv("NX_LOCAL_SPLATFEST");
    if (!flag || !*flag || std::string(flag) == "0") return false;
    if (std::string(flag) != "1" || !guest_festival_clock_enabled())
        throw std::runtime_error("NX_LOCAL_SPLATFEST requires 1, configured guest festival time and isolated local delivery");
    return true;
}

namespace {
bool safe_string(uint64_t object, std::string& result) {
    result.clear();
    if (!object) return false;
    const auto data = ld<uint64_t>(object + 8);
    if (!data) return false;
    for (size_t i = 0; i < 32; ++i) {
        const char ch = ld<char>(data + i);
        if (!ch) return !result.empty();
        result += ch;
    }
    return false;
}
}

bool local_festival_list(CPU& c, uint64_t list, uint64_t directory_object, uint64_t vtable) {
    if (!local_festival_enabled()) return false;
    std::string directory;
    std::vector<std::string> names;
    c.x[0] = 0;
    if (!safe_string(directory_object, directory) || directory != "fesdata" ||
        !list_local_bcat_files(directory, names)) return true;
    if (!list || !vtable || ld<int32_t>(list) != 0)
        throw std::runtime_error("Local festival name pool was not reset");
    const auto capacity = ld<int32_t>(list + 4);
    const auto entries = ld<uint64_t>(list + 8);
    if (capacity < 0 || capacity > 100 || names.size() > size_t(capacity) || (!entries && !names.empty()))
        throw std::runtime_error("Local festival name pool capacity is insufficient");
    std::vector<uint64_t> nodes;
    auto next = ld<uint64_t>(list + 0x10);
    for (size_t i = 0; i < names.size(); ++i) {
        if (!next || std::find(nodes.begin(), nodes.end(), next) != nodes.end())
            throw std::runtime_error("Local festival name pool is incomplete or cyclic");
        nodes.push_back(next);
        next = ld<uint64_t>(next);
    }
    for (size_t i = 0; i < names.size(); ++i) {
        const auto node = nodes[i];
        st<uint64_t>(node, vtable);
        st<uint64_t>(node + 8, node + 0x14);
        st<uint32_t>(node + 0x10, 32);
        std::memcpy(reinterpret_cast<void*>(node + 0x14), names[i].c_str(), names[i].size() + 1);
        st<uint64_t>(entries + i * 8, node);
    }
    st<uint64_t>(list + 0x10, next);
    st<uint32_t>(list, uint32_t(names.size()));
    c.x[0] = names.size();
    log("festival local: directory %s, %zu files", directory.c_str(), names.size());
    return true;
}

bool local_festival_read(CPU& c) {
    if (!local_festival_enabled()) return false;
    const auto size_output = c.x[4];
    std::string directory, name;
    const bool names_valid = safe_string(c.x[1], directory) && safe_string(c.x[2], name);
    // ponytail: immutable process-lifetime delivery snapshots, capped at 64 MiB;
    // replace with owner-scoped release when the guest reader's destruction contract is integrated.
    static std::mutex mutex;
    static std::map<std::string, std::vector<uint8_t>> snapshots;
    static size_t total = 0;
    std::lock_guard lock(mutex);
    c.x[0] = 0;
    if (size_output) st<uint64_t>(size_output, 0);
    if (!names_valid || directory != "fesdata") return true;
    auto it = snapshots.find(name);
    if (it == snapshots.end()) {
        std::vector<uint8_t> bytes;
        if (!read_local_bcat_file(directory, name, bytes) || bytes.size() > 64 * 1024 * 1024 - total) {
            log("festival local: read failed %s/%s", directory.c_str(), name.c_str());
            return true;
        }
        it = snapshots.emplace(name, std::move(bytes)).first;
        total += it->second.size();
        log("festival local: snapshot %s/%s, %zu bytes", directory.c_str(), name.c_str(), it->second.size());
    }
    if (size_output) st<uint64_t>(size_output, it->second.size());
    c.x[0] = reinterpret_cast<uint64_t>(it->second.data());
    return true;
}
}
