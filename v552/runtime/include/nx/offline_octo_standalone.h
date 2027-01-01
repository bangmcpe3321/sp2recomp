#pragma once
#include <nx/offline_octo_lifecycle.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace nx {

struct OfflineOctoStandaloneService {
    std::atomic<bool> pending{false};
    std::mutex mutex;
    size_t selected = 0;
};

inline OfflineOctoStandaloneService& offline_octo_standalone_service() {
    static OfflineOctoStandaloneService service;
    return service;
}

inline const char* offline_octo_standalone_selected() {
    auto& service = offline_octo_standalone_service();
    std::lock_guard lock(service.mutex);
    return kOfflineOctoArenas[service.selected];
}

inline const char* offline_octo_standalone_select() {
    if (!offline_octo_lifecycle_requested()) return nullptr;
    auto& service = offline_octo_standalone_service();
    std::lock_guard lock(service.mutex);
    service.selected = (service.selected + 1) % kOfflineOctoArenas.size();
    return kOfflineOctoArenas[service.selected];
}

inline bool offline_octo_standalone_request() {
    if (!offline_octo_lifecycle_requested()) return false;
    auto& service = offline_octo_standalone_service();
    return !service.pending.exchange(true, std::memory_order_acq_rel);
}

template<class ModeQuery, class CatalogLookup, class SceneLookup, class SceneQueue>
bool offline_octo_standalone_poll(CPU& cpu, ModeQuery mode_query, CatalogLookup catalog_lookup,
                                  SceneLookup scene_lookup, SceneQueue scene_queue) {
    auto& service = offline_octo_standalone_service();
    if (!service.pending.load(std::memory_order_acquire)) return false;
    if (!service.pending.exchange(false, std::memory_order_acq_rel)) return false;
    if (!offline_octo_lifecycle_requested()) return false;

    const char* target = offline_octo_standalone_selected();
    const CPU saved = cpu;

    auto reject = [&](const char* fmt, auto... args) -> bool {
        log(fmt, args...);
        cpu = saved;
        return false;
    };

    try {
        mode_query(cpu);
        const uint32_t mode = uint32_t(cpu.x[0]);
        if (mode != 3 && mode != 16)
            return reject("offline octo standalone: rejected from_mode=%u", mode);

        auto global = [](uint64_t offset) -> uint64_t {
            const uint64_t slot = ld<uint64_t>(NX_BASE + offset);
            return slot ? ld<uint64_t>(slot) : 0;
        };

        const uint64_t app = global(0x2cfeea0ull);
        const uint64_t registry = global(0x2cfefc0ull);
        const uint64_t status = global(0x2cfcf88ull);
        const uint64_t save_mgr = global(0x2cfea98ull);
        const uint64_t manager = global(0x2cfd4c0ull);
        const uint64_t catalog = manager ? ld<uint64_t>(manager + 0x118ull) : 0;
        const uint64_t strings = ld<uint64_t>(NX_BASE + 0x2cfce28ull);
        const uint64_t destination = status ? ld<uint64_t>(status + 0x280ull) : 0;
        const uint32_t capacity = status ? ld<uint32_t>(status + 0x288ull) : 0;

        if (!app || !registry || !status || !catalog || !strings || !target || !destination)
            return reject("offline octo standalone: missing runtime state from_mode=%u", mode);

        const size_t target_len = std::strlen(target) + 1;
        if (capacity < target_len || capacity > 1024)
            return reject("offline octo standalone: invalid map buffer capacity=%u from_mode=%u", capacity, mode);
        if (ld<uint8_t>(app + 0x34cull) != 0)
            return reject("offline octo standalone: scene transition active from_mode=%u", mode);
        if (save_mgr && ld<uint8_t>(save_mgr + 0x34cull) != 0)
            return reject("offline octo standalone: save commit in flight from_mode=%u", mode);
        if (!ld<uint64_t>(app + 0x6e0ull) || !ld<uint64_t>(app + 0x358ull) || !ld<uint32_t>(app + 0x360ull))
            return reject("offline octo standalone: app scene manager incomplete from_mode=%u", mode);

        uint64_t text[2]{strings + 0x10ull, reinterpret_cast<uint64_t>(target)};
        cpu.x[0] = catalog;
        cpu.x[1] = reinterpret_cast<uint64_t>(text);
        catalog_lookup(cpu);
        const uint64_t record = cpu.x[0];
        if (!record)
            return reject("offline octo standalone: catalog lookup failed arena=%s from_mode=%u", target, mode);
        const uint32_t stage_id = ld<uint32_t>(record);
        const char* actual = reinterpret_cast<const char*>(ld<uint64_t>(record + 0x10ull));
        if (!actual || std::strcmp(actual, target) != 0)
            return reject("offline octo standalone: catalog arena mismatch arena=%s from_mode=%u", target, mode);

        uint64_t name[2]{strings + 0x10ull, NX_BASE + 0x2416df5ull};
        cpu.x[0] = registry;
        cpu.x[1] = reinterpret_cast<uint64_t>(name);
        cpu.x[2] = 1;
        scene_lookup(cpu);
        const uint32_t scene_index = uint32_t(cpu.x[0]);
        if (scene_index == UINT32_MAX)
            return reject("offline octo standalone: MissionOcta scene lookup failed from_mode=%u", mode);

        std::array<uint8_t, 1024> previous_map{};
        auto* dest = reinterpret_cast<uint8_t*>(destination);
        std::memcpy(previous_map.data(), dest, capacity);
        std::memcpy(dest, target, target_len);

        bool accepted = false;
        try {
            cpu.x[0] = app;
            cpu.x[1] = scene_index;
            cpu.x[2] = 0;
            cpu.x[3] = 0;
            scene_queue(cpu);
            accepted = (cpu.x[0] & 1) != 0;
        } catch (...) {
            std::memcpy(dest, previous_map.data(), capacity);
            cpu = saved;
            throw;
        }

        if (accepted) {
            st<uint32_t>(status + 0x1640ull, stage_id);
            log("offline octo standalone: queued MissionOcta arena=%s stage_id=%u from_mode=%u",
                target, stage_id, mode);
        } else {
            std::memcpy(dest, previous_map.data(), capacity);
            log("offline octo standalone: scene queue rejected arena=%s from_mode=%u", target, mode);
        }

        cpu = saved;
        return accepted;
    } catch (...) {
        cpu = saved;
        throw;
    }
}

}  // namespace nx
