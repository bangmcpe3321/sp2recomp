#pragma once
// Dev-only (NX_DEV_MENU=1) F8 Stage Jump Menu for sp2recomp.
// Queues Splatoon 2's own scene transition on the guest main thread without
// modifying save data or interfering when NX_DEV_MENU is unset/0.

#include <nx/cpu.h>
#include <nx/runtime.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

extern void main_000ACDF0(nx::CPU& c);  // Octo stage catalog lookup
extern void main_000E24D0(nx::CPU& c);  // Current game mode query
extern void main_01980078(nx::CPU& c);  // App scene registry lookup
extern void main_0197FE88(nx::CPU& c);  // App scene queue

namespace nx {

struct DevStageEntry {
    const char* group;
    const char* label;
    const char* scene;
    const char* map;
};

inline constexpr std::array<DevStageEntry, 26> kDevStages{{
    // Octo Expansion — Final Escape & Bosses
    {"Octo Bosses / Escape", "LastBoss 00 (Escape 1 - Belly)",      "MissionOcta", "Fld_OctLastBoss00_OctMsn"},
    {"Octo Bosses / Escape", "LastBoss 01 (Escape 2 - Intestinal)", "MissionOcta", "Fld_OctLastBoss01_OctMsn"},
    {"Octo Bosses / Escape", "LastBoss 02 (Escape 3 - Coccyx)",     "MissionOcta", "Fld_OctLastBoss02_OctMsn"},
    {"Octo Bosses / Escape", "LastBoss 03 (Escape 4 - Diaphragm)",  "MissionOcta", "Fld_OctLastBoss03_OctMsn"},
    {"Octo Bosses / Escape", "LastBoss 04 (Escape 5 - Peristalsis)","MissionOcta", "Fld_OctLastBoss04_OctMsn"},
    {"Octo Bosses / Escape", "LastBoss 05 (Escape 6 - Spinal)",     "MissionOcta", "Fld_OctLastBoss05_OctMsn"},
    {"Octo Bosses / Escape", "LastBoss 06 (Escape 7 - Agent 3)",    "MissionOcta", "Fld_OctLastBoss06_OctMsn"},
    {"Octo Bosses / Escape", "NILS Statue Final Fight (Octo Boss)", "MissionOcta", "Fld_OctBoss_OctMsn"},

    // Octo Expansion — Heavy Benchmark Arenas
    {"Octo Arenas", "A02 Far-Out Station (Amida)", "MissionOcta", "Fld_OctAmida01Hoko_OctMsn"},
    {"Octo Arenas", "Forest Battle",               "MissionOcta", "Fld_OctForestBattle_OctMsn"},
    {"Octo Arenas", "Defense Zones",               "MissionOcta", "Fld_OctDefenseZones_OctMsn"},
    {"Octo Arenas", "Pillar Rainmaker",            "MissionOcta", "Fld_OctPillarHoko_OctMsn"},
    {"Octo Arenas", "Kawa Tower",                  "MissionOcta", "Fld_OctKawaYagura_OctMsn"},
    {"Octo Arenas", "Venue Tower",                 "MissionOcta", "Fld_OctVenueYagura_OctMsn"},

    // Octo Expansion — Hubs & Credits
    {"Octo Hubs & Credits", "Deepsea Metro Hub",      "BaseCampOcta",  "Fld_BaseCamp00_Octa_OctBcp"},
    {"Octo Hubs & Credits", "Central Station",        "CentralOcta",   "Fld_CentralStation00_Octa_OctCnt"},
    {"Octo Hubs & Credits", "Octo Expansion Credits", "StaffRollOcta", "Fld_OctStaffRoll_OctStf"},

    // Salmon Run
    {"Salmon Run", "Lost Outpost (Shakehouse)",      "Coop", "Fld_Shakehouse00_Cop"},
    {"Salmon Run", "Spawning Grounds (Shakeup)",     "Coop", "Fld_Shakeup00_Cop"},
    {"Salmon Run", "Marooner's Bay (Shakeship)",     "Coop", "Fld_Shakeship00_Cop"},
    {"Salmon Run", "Salmonid Smokeyard (Shakelift)", "Coop", "Fld_Shakelift00_Cop"},
    {"Salmon Run", "Ruins of Ark Polaris (Shakeride)", "Coop", "Fld_Shakeride00_Cop"},

    // Hubs & Hero Mode
    {"Plaza & Hero Mode", "Inkopolis Square (Plaza)", "Plaza",         "Fld_Plaza00_Plz"},
    {"Plaza & Hero Mode", "Weapon Test Range",        "ShootingRange", "Fld_ShootingRange_Shr"},
    {"Plaza & Hero Mode", "Octo Canyon Hub 1",        "World",         "Fld_World01_Wld"},
    {"Plaza & Hero Mode", "DJ Octavio Final Boss",    "Mission",       "Fld_BossLastKing_Msn"},
}};

struct DevStageJumpState {
    std::atomic<int> requested{-1};
    std::atomic<bool> auto_done{false};
};

inline DevStageJumpState& dev_stage_jump_state() {
    static DevStageJumpState state;
    return state;
}

inline int dev_auto_jump_index() {
    static const int idx = [] {
        const char* e = std::getenv("NX_DEV_AUTO_JUMP");
        if (!e || !*e) return -1;
        char* end = nullptr;
        long v = std::strtol(e, &end, 10);
        if (end && !*end && v >= 0 && size_t(v) < kDevStages.size()) return int(v);
        for (size_t i = 0; i < kDevStages.size(); ++i) {
            if (std::strcmp(kDevStages[i].map, e) == 0) return int(i);
        }
        return -1;
    }();
    return idx;
}

inline bool dev_stage_jump_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_DEV_MENU");
        return (e && e[0] == '1') || dev_auto_jump_index() >= 0;
    }();
    return on;
}

inline bool dev_stage_jump_pending() {
    if (!dev_stage_jump_enabled()) return false;
    auto& st = dev_stage_jump_state();
    if (st.requested.load(std::memory_order_acquire) >= 0) return true;
    return dev_auto_jump_index() >= 0 && !st.auto_done.load(std::memory_order_acquire);
}

inline void dev_stage_jump_request(int index) {
    if (!dev_stage_jump_enabled()) return;
    if (index < 0 || size_t(index) >= kDevStages.size()) return;
    dev_stage_jump_state().requested.store(index, std::memory_order_release);
    log("dev-menu: queued jump [%d] %s (%s / %s)",
        index, kDevStages[size_t(index)].label,
        kDevStages[size_t(index)].scene, kDevStages[size_t(index)].map);
}

inline bool dev_stage_jump_poll(CPU& cpu) {
    if (!dev_stage_jump_enabled()) return false;
    auto& state = dev_stage_jump_state();
    int idx = state.requested.exchange(-1, std::memory_order_acq_rel);
    bool is_auto = false;
    if (idx < 0) {
        if (dev_auto_jump_index() >= 0 && !state.auto_done.load(std::memory_order_acquire)) {
            idx = dev_auto_jump_index();
            is_auto = true;
        } else {
            return false;
        }
    }
    if (idx < 0 || size_t(idx) >= kDevStages.size()) return false;

    const DevStageEntry& target = kDevStages[size_t(idx)];
    const CPU saved = cpu;

    auto reject = [&](const char* fmt, auto... args) -> bool {
        log(fmt, args...);
        cpu = saved;
        return false;
    };

    try {
        main_000E24D0(cpu);
        const uint32_t mode = uint32_t(cpu.x[0]);
        if (is_auto && mode != 3 && mode != 16) {
            cpu = saved;
            return false;  // wait until Plaza (3) or Deepsea Metro (16) is loaded
        }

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

        if (!app || !registry || !status || !strings || !destination)
            return reject("dev-menu: missing runtime state (from_mode=%u)", mode);

        const size_t map_len = std::strlen(target.map) + 1;
        if (capacity < map_len || capacity > 1024)
            return reject("dev-menu: invalid map buffer capacity=%u", capacity);
        if (ld<uint8_t>(app + 0x34cull) != 0)
            return reject("dev-menu: scene transition already active (from_mode=%u)", mode);
        if (save_mgr && ld<uint8_t>(save_mgr + 0x34cull) != 0)
            return reject("dev-menu: save commit in flight, retry in a moment (from_mode=%u)", mode);
        if (!ld<uint64_t>(app + 0x6e0ull) || !ld<uint64_t>(app + 0x358ull) || !ld<uint32_t>(app + 0x360ull))
            return reject("dev-menu: app scene manager not ready (from_mode=%u)", mode);

        uint32_t stage_id = UINT32_MAX;
        if (catalog && std::strcmp(target.scene, "MissionOcta") == 0) {
            uint64_t text[2]{strings + 0x10ull, reinterpret_cast<uint64_t>(target.map)};
            cpu.x[0] = catalog;
            cpu.x[1] = reinterpret_cast<uint64_t>(text);
            main_000ACDF0(cpu);
            const uint64_t record = cpu.x[0];
            if (record) {
                const char* actual = reinterpret_cast<const char*>(ld<uint64_t>(record + 0x10ull));
                if (actual && std::strcmp(actual, target.map) == 0) {
                    stage_id = ld<uint32_t>(record);
                }
            }
        }

        uint64_t scene_str[2]{strings + 0x10ull, reinterpret_cast<uint64_t>(target.scene)};
        cpu.x[0] = registry;
        cpu.x[1] = reinterpret_cast<uint64_t>(scene_str);
        cpu.x[2] = 1;
        main_01980078(cpu);
        const uint32_t scene_index = uint32_t(cpu.x[0]);
        if (scene_index == UINT32_MAX)
            return reject("dev-menu: scene lookup failed for '%s'", target.scene);

        std::array<uint8_t, 1024> previous_map{};
        auto* dest = reinterpret_cast<uint8_t*>(destination);
        std::memcpy(previous_map.data(), dest, capacity);
        std::memcpy(dest, target.map, map_len);

        bool accepted = false;
        try {
            cpu.x[0] = app;
            cpu.x[1] = scene_index;
            cpu.x[2] = 0;
            cpu.x[3] = 0;
            main_0197FE88(cpu);
            accepted = (cpu.x[0] & 1) != 0;
        } catch (...) {
            std::memcpy(dest, previous_map.data(), capacity);
            cpu = saved;
            throw;
        }

        if (accepted) {
            if (is_auto) state.auto_done.store(true, std::memory_order_release);
            if (stage_id != UINT32_MAX) st<uint32_t>(status + 0x1640ull, stage_id);
            log("dev-menu: jumped to %s (scene=%s idx=%u map=%s stage_id=%u from_mode=%u auto=%d)",
                target.label, target.scene, scene_index, target.map, stage_id, mode, int(is_auto));
        } else {
            std::memcpy(dest, previous_map.data(), capacity);
            if (!is_auto) {
                log("dev-menu: scene queue rejected %s (scene=%s map=%s from_mode=%u)",
                    target.label, target.scene, target.map, mode);
            }
        }

        cpu = saved;
        return accepted;
    } catch (...) {
        cpu = saved;
        throw;
    }
}

}  // namespace nx
