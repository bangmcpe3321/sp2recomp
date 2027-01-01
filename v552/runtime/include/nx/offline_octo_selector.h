#pragma once
#include <nx/offline_octo_lifecycle.h>
#include <nx/festival_delivery_trace.h>
#include <chrono>

namespace nx {
struct OfflineOctoSelectorService {
    std::mutex mutex;
    uint64_t owner = 0;
    std::chrono::steady_clock::time_point updated{};
    bool pending = false;
};

inline OfflineOctoSelectorService& offline_octo_selector_service() {
    static OfflineOctoSelectorService service;
    return service;
}

inline bool offline_octo_selector_request() {
    if (!offline_octo_lifecycle_requested()) return false;
    auto& service = offline_octo_selector_service();
    std::lock_guard lock(service.mutex);
    // ponytail: one request from a recently updated map; use explicit UI ownership for more menus.
    if (!service.owner || service.pending ||
        std::chrono::steady_clock::now() - service.updated > std::chrono::milliseconds(500)) return false;
    service.pending = true;
    return true;
}

template<class Lookup, class Available, class Dispatch>
void offline_octo_selector_update(CPU& cpu, uint64_t owner, Lookup lookup,
                                  Available available, Dispatch dispatch) {
    if (!offline_octo_lifecycle_requested()) return;
    const uint64_t parent = owner ? ld<uint64_t>(owner + 8) : 0;
    const uint32_t state = parent ? ld<uint32_t>(parent + 0x478) : 0;
    const int32_t count = owner ? ld<int32_t>(owner + 0x50) : 0;
    const uint64_t entries = owner ? ld<uint64_t>(owner + 0x58) : 0;
    const uint32_t visibility = owner ? ld<uint32_t>(owner + 0x540) : 0;
    const bool ready = parent && state >= 2 && state <= 4 && count > 0 && count <= 95 && entries &&
                       visibility == 0;
    festival_delivery_trace<0x012d0be8>((uint64_t(state) << 48) |
                                        (uint64_t(visibility & 0xffff) << 32) | uint32_t(count));
    auto& service = offline_octo_selector_service();
    {
        std::lock_guard lock(service.mutex);
        if (!ready) {
            if (service.owner == owner) {
                service.owner = 0;
                service.pending = false;
            }
            return;
        }
        if (service.owner && service.owner != owner &&
            std::chrono::steady_clock::now() - service.updated <= std::chrono::milliseconds(500)) return;
        const bool requested = service.owner == owner && service.pending &&
            std::chrono::steady_clock::now() - service.updated <= std::chrono::milliseconds(500);
        service.pending = false;
        service.owner = ready ? owner : 0;
        service.updated = std::chrono::steady_clock::now();
        if (!requested) return;
    }
    const CPU saved = cpu;
    try {
        const uint64_t slot = ld<uint64_t>(NX_BASE + 0x2cfd4c0);
        const uint64_t manager = slot ? ld<uint64_t>(slot) : 0;
        const uint64_t catalog = manager ? ld<uint64_t>(manager + 0x118) : 0;
        const uint64_t strings = ld<uint64_t>(NX_BASE + 0x2cfce28);
        if (catalog && strings) {
            struct Candidate { uint32_t index; const char* name; } candidates[kOfflineOctoArenas.size()]{};
            size_t found = 0;
            for (const char* name : kOfflineOctoArenas) {
                uint64_t text[2]{strings + 0x10, reinterpret_cast<uint64_t>(name)};
                cpu.x[0] = catalog;
                cpu.x[1] = reinterpret_cast<uint64_t>(text);
                lookup(cpu);
                const uint64_t record = cpu.x[0];
                if (!record) continue;
                const uint32_t index = ld<uint32_t>(record);
                const char* actual = reinterpret_cast<const char*>(ld<uint64_t>(record + 0x10));
                if (index >= uint32_t(count) || !actual || std::strcmp(actual, name)) continue;
                cpu.x[0] = owner;
                cpu.x[1] = index;
                available(cpu);
                if (!(cpu.x[0] & 1) || !ld<uint64_t>(entries + index * 8ull)) continue;
                candidates[found++] = {index, name};
            }
            if (found) {
                const uint32_t current = ld<uint32_t>(owner + 0x528);
                size_t next = 0;
                bool matched = false;
                for (size_t i = 0; i < found; ++i) {
                    if (candidates[i].index == current) {
                        next = (i + 1) % found;
                        matched = true;
                        break;
                    }
                }
                if (!matched || found > 1) {
                    const auto& pick = candidates[next];
                    // Original event 0: select the catalog-backed button, not a launch/confirm event.
                    alignas(8) uint8_t event[0x20]{};
                    st<uint64_t>(reinterpret_cast<uint64_t>(event) + 0x18,
                                 ld<uint64_t>(entries + pick.index * 8ull));
                    cpu.x[0] = owner;
                    cpu.x[1] = reinterpret_cast<uint64_t>(event);
                    dispatch(cpu);
                    log("offline octo selector: original map highlight requested arena=%s index=%u; confirm and entry cost unchanged",
                        pick.name, pick.index);
                }
            }
        }
    } catch (...) {
        cpu = saved;
        throw;
    }
    cpu = saved;
}
}
