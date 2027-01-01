// Opt-in Splatfest night-mode toggle for offline Octoling training arenas.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <nx/local_festival.h>
#include <nx/offline_octo.h>

namespace nx {
void log(const char*, ...);

struct OfflineOctoSplatfestSnapshot {
    bool match_enabled = false;
    uint32_t octo_night_applied = 0;
    uint32_t plaza_night_applied = 0;
    uint32_t last_phase = 0;
};

struct OfflineOctoSplatfestService {
    std::mutex mutex;
    std::atomic<int> override_state{-1};  // -1 follow local_festival_enabled(), 0 forced OFF, 1 forced ON
    uint32_t octo_night_applied = 0;
    uint32_t plaza_night_applied = 0;
    uint32_t last_phase = 0;
    uint32_t toggle_logs = 0;
    uint32_t sky_logs = 0;
};

inline OfflineOctoSplatfestService& offline_octo_splatfest_service() {
    static OfflineOctoSplatfestService service;
    return service;
}

inline bool offline_octo_splatfest_match_enabled() {
    const int ov = offline_octo_splatfest_service().override_state.load(std::memory_order_acquire);
    return ov == -1 ? local_festival_enabled() : (ov != 0);
}

inline bool offline_octo_splatfest_toggle() {
    auto& svc = offline_octo_splatfest_service();
    const bool next = !offline_octo_splatfest_match_enabled();
    svc.override_state.store(next ? 1 : 0, std::memory_order_release);
    bool should_log = false;
    {
        std::lock_guard lock(svc.mutex);
        if (svc.toggle_logs < 64u) {
            ++svc.toggle_logs;
            should_log = true;
        }
    }
    if (should_log) {
        log("[sp2] offline octo splatfest: mode=%s", next ? "fest" : "day");
    }
    return next;
}

inline bool offline_octo_splatfest_is_octo_arena(const char* map_name) {
    return offline_octo_arena(map_name) != nullptr;
}

inline bool offline_octo_splatfest_should_apply_map(const char* map_name) {
    if (!map_name) return false;
    if (std::strcmp(map_name, "Fld_Plaza00_Plz") == 0) return true;
    return offline_octo_splatfest_match_enabled() && offline_octo_splatfest_is_octo_arena(map_name);
}

inline void offline_octo_splatfest_record_sky(const char* map_name, uint32_t phase, bool applied) {
    auto& svc = offline_octo_splatfest_service();
    bool should_log = false;
    uint32_t octo_nights = 0;
    {
        std::lock_guard lock(svc.mutex);
        svc.last_phase = phase;
        if (applied && map_name) {
            if (std::strcmp(map_name, "Fld_Plaza00_Plz") == 0) {
                ++svc.plaza_night_applied;
            } else if (offline_octo_splatfest_is_octo_arena(map_name)) {
                ++svc.octo_night_applied;
            }
        }
        octo_nights = svc.octo_night_applied;
        if (svc.sky_logs < 32u) {
            ++svc.sky_logs;
            should_log = true;
        }
    }
    if (should_log) {
        log("[sp2] offline octo splatfest: sky map=%s phase=%u applied=%u octo_nights=%u",
            map_name ? map_name : "(null)", phase, applied ? 1u : 0u, octo_nights);
    }
}

inline OfflineOctoSplatfestSnapshot offline_octo_splatfest_snapshot() {
    auto& svc = offline_octo_splatfest_service();
    OfflineOctoSplatfestSnapshot out{};
    out.match_enabled = offline_octo_splatfest_match_enabled();
    std::lock_guard lock(svc.mutex);
    out.octo_night_applied = svc.octo_night_applied;
    out.plaza_night_applied = svc.plaza_night_applied;
    out.last_phase = svc.last_phase;
    return out;
}

}  // namespace nx
