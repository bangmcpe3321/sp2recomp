#pragma once
#include <nx/cpu.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace nx {
void log(const char*, ...);

struct OfflineOctoRosterSnapshot {
    bool balanced_enabled = false;
    uint8_t valid_slots = 0;
    uint8_t alpha_slots = 0;
    uint8_t bravo_slots = 0;
    uint8_t alpha_ai_target = 0;
    uint8_t squads_seen = 0;
    uint8_t alpha_squads = 0;
    uint8_t bravo_squads = 0;
    uint64_t generation = 0;
};

struct FloorSpawnPoint {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct OfflineOctoRosterService {
    std::mutex mu;
    std::atomic<bool> balanced_active{false};
    OfflineOctoRosterSnapshot state{};
    bool next_squad_resets = false;
    bool base_captured = false;
    float base_x = 0.0f;
    float base_y = 0.0f;
    float base_z = 0.0f;
    FloorSpawnPoint floor_points[16]{};
    uint8_t floor_point_count = 0;
    uint64_t alpha_squad_ptrs[3] = {0, 0, 0};
    uint8_t alpha_squad_ptr_count = 0;
    uint8_t spawn_logs_in_gen = 0;
    uint32_t toggle_logs = 0;
    uint32_t squad_logs_in_gen = 0;
};

inline void add_floor_point(OfflineOctoRosterService& svc, float x, float y, float z) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return;
    if (x == 0.0f && y == 0.0f && z == 0.0f) return;
    for (uint8_t i = 0; i < svc.floor_point_count; ++i) {
        const float dx = svc.floor_points[i].x - x;
        const float dz = svc.floor_points[i].z - z;
        if (dx * dx + dz * dz < 25.0f) return;
    }
    if (svc.floor_point_count < 16u) {
        svc.floor_points[svc.floor_point_count++] = FloorSpawnPoint{x, y, z};
    }
}

inline OfflineOctoRosterService& offline_octo_roster_service() {
    static OfflineOctoRosterService service;
    return service;
}

inline bool offline_octo_roster_is_balanced_active() {
    return offline_octo_roster_service().balanced_active.load(std::memory_order_acquire);
}

inline bool offline_octo_roster_toggle() {
    auto& svc = offline_octo_roster_service();
    bool enabled = false;
    bool should_log = false;
    {
        std::lock_guard<std::mutex> lock(svc.mu);
        svc.state.balanced_enabled = !svc.state.balanced_enabled;
        enabled = svc.state.balanced_enabled;
        if (svc.toggle_logs < 64u) {
            ++svc.toggle_logs;
            should_log = true;
        }
    }
    if (should_log) {
        log("[sp2] offline octo roster: mode=%s", enabled ? "balanced" : "default");
    }
    return enabled;
}

inline OfflineOctoRosterSnapshot offline_octo_roster_snapshot() {
    auto& svc = offline_octo_roster_service();
    std::lock_guard<std::mutex> lock(svc.mu);
    return svc.state;
}

inline void offline_octo_roster_on_create_players(uint64_t roster_ptr) {
    if (!roster_ptr) return;
    auto& svc = offline_octo_roster_service();
    OfflineOctoRosterSnapshot snap{};
    unsigned cloned_slot7 = 0u;
    {
        std::lock_guard<std::mutex> lock(svc.mu);
        uint8_t valid_slots = 0;
        for (uint64_t i = 0; i < 10ull; ++i) {
            const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
            if (slot != 0 && ld<uint8_t>(slot + 0x14ull) != 0) {
                ++valid_slots;
            }
        }
        if (svc.state.balanced_enabled && valid_slots == 7u) {
            const uint64_t slot6 = ld<uint64_t>(roster_ptr + 0x8ull + 6ull * 8ull);
            const uint64_t slot7 = ld<uint64_t>(roster_ptr + 0x8ull + 7ull * 8ull);
            if (slot6 != 0 && slot7 != 0 &&
                ld<uint8_t>(slot6 + 0x14ull) != 0u &&
                ld<uint8_t>(slot7 + 0x14ull) == 0u) {
                for (uint64_t off = 0x14ull; off < 0x1a0ull; off += 4ull) {
                    st<uint32_t>(slot7 + off, ld<uint32_t>(slot6 + off));
                }
                st<uint8_t>(slot7 + 0x14ull, 1u);
                st<uint32_t>(slot7 + 0x38ull, 1u);
                valid_slots = 8u;
                cloned_slot7 = 1u;
            }
        }
        ++svc.state.generation;
        svc.next_squad_resets = true;
        svc.base_captured = false;
        svc.base_x = 0.0f;
        svc.base_y = 0.0f;
        svc.base_z = 0.0f;
        svc.alpha_squad_ptrs[0] = 0;
        svc.alpha_squad_ptrs[1] = 0;
        svc.alpha_squad_ptrs[2] = 0;
        svc.alpha_squad_ptr_count = 0;
        svc.spawn_logs_in_gen = 0;
        svc.state.valid_slots = valid_slots;

        const uint8_t target =
            (svc.state.balanced_enabled && valid_slots >= 3)
                ? static_cast<uint8_t>(((valid_slots - 1) / 2) > 3 ? 3 : ((valid_slots - 1) / 2))
                : uint8_t(0);
        svc.state.alpha_ai_target = target;

        if (target > 0) {
            uint8_t flipped = 0;
            for (uint64_t i = 1; i < 10ull && flipped < target; ++i) {
                const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
                if (slot != 0 && ld<uint8_t>(slot + 0x14ull) != 0 && ld<uint32_t>(slot + 0x38ull) == 1u) {
                    st<uint32_t>(slot + 0x38ull, 0u);
                    ++flipped;
                }
            }
        }

        uint8_t alpha_slots = 0;
        uint8_t bravo_slots = 0;
        for (uint64_t i = 0; i < 10ull; ++i) {
            const uint64_t slot = ld<uint64_t>(roster_ptr + 0x8ull + i * 8ull);
            if (slot != 0 && ld<uint8_t>(slot + 0x14ull) != 0) {
                const uint32_t team = ld<uint32_t>(slot + 0x38ull);
                if (team == 0u) ++alpha_slots;
                else if (team == 1u) ++bravo_slots;
            }
        }
        svc.state.alpha_slots = alpha_slots;
        svc.state.bravo_slots = bravo_slots;
        svc.balanced_active.store(svc.state.balanced_enabled && alpha_slots >= 2u && bravo_slots >= 1u,
                                  std::memory_order_release);
        snap = svc.state;
    }
    log("[sp2] offline octo roster: create_players gen=%llu mode=%s valid=%u alpha=%u bravo=%u target_alpha_ai=%u cloned_slot7=%u",
        static_cast<unsigned long long>(snap.generation),
        snap.balanced_enabled ? "balanced" : "default",
        static_cast<unsigned>(snap.valid_slots),
        static_cast<unsigned>(snap.alpha_slots),
        static_cast<unsigned>(snap.bravo_slots),
        static_cast<unsigned>(snap.alpha_ai_target),
        cloned_slot7);
}

inline void offline_octo_roster_on_squad_team(uint64_t squad_ptr, uint32_t squad_idx) {
    if (!squad_ptr) return;
    auto& svc = offline_octo_roster_service();
    OfflineOctoRosterSnapshot snap{};
    uint32_t assigned = 0;
    bool should_log = false;
    {
        std::lock_guard<std::mutex> lock(svc.mu);
        if (svc.next_squad_resets) {
            svc.next_squad_resets = false;
            svc.state.squads_seen = 0;
            svc.state.alpha_squads = 0;
            svc.state.bravo_squads = 0;
            svc.floor_point_count = 0;
            svc.squad_logs_in_gen = 0;
        }
        add_floor_point(svc,
                        ld<float>(squad_ptr + 0x36cull),
                        ld<float>(squad_ptr + 0x370ull),
                        ld<float>(squad_ptr + 0x374ull));
        ++svc.state.squads_seen;
        if (svc.state.balanced_enabled && svc.state.alpha_squads < 3u) {
            st<uint32_t>(squad_ptr + 0x328ull, 0u);
            ++svc.state.alpha_squads;
            assigned = 0u;
        } else {
            assigned = ld<uint32_t>(squad_ptr + 0x328ull);
            ++svc.state.bravo_squads;
        }
        if (svc.squad_logs_in_gen < 16u) {
            ++svc.squad_logs_in_gen;
            should_log = true;
        }
        snap = svc.state;
    }
    if (should_log) {
        log("[sp2] offline octo roster: squad gen=%llu seq=%u idx=%u team=%u alpha_squads=%u bravo_squads=%u",
            static_cast<unsigned long long>(snap.generation),
            static_cast<unsigned>(snap.squads_seen),
            static_cast<unsigned>(squad_idx),
            static_cast<unsigned>(assigned),
            static_cast<unsigned>(snap.alpha_squads),
            static_cast<unsigned>(snap.bravo_squads));
    }
}

inline bool offline_octo_roster_relocate_alpha_spawn(uint64_t squad_ptr, uint64_t player_mgr_got_addr) {
    if (!offline_octo_roster_is_balanced_active() || !squad_ptr || ld<uint32_t>(squad_ptr + 0x328ull) != 0u) {
        return false;
    }
    auto& svc = offline_octo_roster_service();
    bool should_log = false;
    uint64_t gen = 0;
    uint8_t ally_idx = 0;
    uint8_t pts_count = 0;
    float bx = 0.0f, by = 0.0f, bz = 0.0f;
    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    {
        std::lock_guard<std::mutex> lock(svc.mu);
        if (!svc.base_captured) {
            const uint64_t got_slot = player_mgr_got_addr ? ld<uint64_t>(player_mgr_got_addr) : 0ull;
            const uint64_t mgr = got_slot ? ld<uint64_t>(got_slot) : 0ull;
            if (mgr != 0ull) {
                const int32_t count = ld<int32_t>(mgr + 0x660ull);
                const uint64_t arr = ld<uint64_t>(mgr + 0x668ull);
                if (count > 0 && arr != 0ull) {
                    const uint64_t p0 = ld<uint64_t>(arr);
                    if (p0 != 0ull) {
                        const float x = ld<float>(p0 + 0x748ull);
                        const float y = ld<float>(p0 + 0x74cull);
                        const float z = ld<float>(p0 + 0x750ull);
                        if (x != 0.0f || y != 0.0f || z != 0.0f) {
                            svc.base_captured = true;
                            svc.base_x = x;
                            svc.base_y = y;
                            svc.base_z = z;
                        }
                    }
                }
            }
        }
        const uint32_t sp_count_raw = ld<uint32_t>(squad_ptr + 0x630ull);
        const uint32_t sp_count = sp_count_raw > 16u ? 16u : sp_count_raw;
        const uint64_t sp_arr = ld<uint64_t>(squad_ptr + 0x638ull);
        if (sp_arr != 0ull) {
            for (uint32_t i = 0; i < sp_count; ++i) {
                const uint64_t sp = ld<uint64_t>(sp_arr + static_cast<uint64_t>(i) * 8ull);
                if (sp != 0ull) {
                    add_floor_point(svc,
                                    ld<float>(sp + 0x24ull),
                                    ld<float>(sp + 0x28ull),
                                    ld<float>(sp + 0x2cull));
                }
            }
        }
        if (!svc.base_captured || svc.floor_point_count == 0u) {
            return false;
        }
        bool found = false;
        for (uint8_t i = 0; i < svc.alpha_squad_ptr_count && i < 3u; ++i) {
            if (svc.alpha_squad_ptrs[i] == squad_ptr) {
                ally_idx = i;
                found = true;
                break;
            }
        }
        if (!found) {
            if (svc.alpha_squad_ptr_count < 3u) {
                ally_idx = svc.alpha_squad_ptr_count;
                svc.alpha_squad_ptrs[svc.alpha_squad_ptr_count++] = squad_ptr;
            } else {
                ally_idx = 2u;
            }
        }
        bx = svc.base_x;
        by = svc.base_y;
        bz = svc.base_z;
        pts_count = svc.floor_point_count;
        uint8_t order[16];
        for (uint8_t i = 0; i < pts_count; ++i) order[i] = i;
        auto dist_sq = [&](uint8_t idx) {
            const float dx = svc.floor_points[idx].x - bx;
            const float dz = svc.floor_points[idx].z - bz;
            return dx * dx + dz * dz;
        };
        for (uint8_t i = 1; i < pts_count; ++i) {
            const uint8_t key = order[i];
            const float key_d = dist_sq(key);
            int j = static_cast<int>(i) - 1;
            while (j >= 0 && dist_sq(order[j]) > key_d) {
                order[j + 1] = order[j];
                --j;
            }
            order[j + 1] = key;
        }
        const uint8_t rank = static_cast<uint8_t>(ally_idx % pts_count);
        const FloorSpawnPoint& pt = svc.floor_points[order[rank]];
        tx = pt.x;
        ty = pt.y;
        tz = pt.z;
        st<float>(squad_ptr + 0x36cull, tx);
        st<float>(squad_ptr + 0x370ull, ty);
        st<float>(squad_ptr + 0x374ull, tz);
        st<float>(squad_ptr + 0x39cull, tx);
        st<float>(squad_ptr + 0x3a0ull, ty);
        st<float>(squad_ptr + 0x3a4ull, tz);
        st<float>(squad_ptr + 0x5bcull, tx);
        st<float>(squad_ptr + 0x5ccull, ty);
        st<float>(squad_ptr + 0x5dcull, tz);
        st<uint32_t>(squad_ptr + 0x630ull, 0u);
        st<uint8_t>(squad_ptr + 0xe90ull, 0u);
        if (svc.spawn_logs_in_gen < 16u) {
            ++svc.spawn_logs_in_gen;
            should_log = true;
            gen = svc.state.generation;
        }
    }
    if (should_log) {
        log("[sp2] offline octo roster: alpha_spawn gen=%llu ally=%u ref=(%.1f,%.1f,%.1f) floor=(%.1f,%.1f,%.1f) pts=%u",
            static_cast<unsigned long long>(gen),
            static_cast<unsigned>(ally_idx),
            bx, by, bz, tx, ty, tz,
            static_cast<unsigned>(pts_count));
    }
    return true;
}

}  // namespace nx
