// Offline training uses original mission actors/controllers, not player-slot bots.
#pragma once
#include <nx/cpu.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace nx {
inline bool offline_octo_enabled() {
    const char* flag = std::getenv("NX_OFFLINE_OCTO");
    if (!flag || !*flag || std::strcmp(flag, "0") == 0) return false;
    if (std::strcmp(flag, "1") != 0)
        throw std::runtime_error("NX_OFFLINE_OCTO must be 0 or 1");
    const char* data = std::getenv("RECOMPLAUNCHER_DATA");
    const char* peer = std::getenv("NX_LAN_PEER");
    if (!data || !*data || (peer && *peer))
        throw std::runtime_error("Offline Octoling training requires isolated data and no LAN peer");
    return true;
}

inline bool offline_octo_map(uint32_t mode, const char* name) {
    return mode == 15 && name && std::strcmp(name, "Fld_OctAmida01Hoko_OctMsn") == 0;
}

// The original mission map owns selection, unlocks and entry costs. These names
// only bound which already-loaded missions can use local round/replay controls
// and which stations F9 can highlight when unlocked.
inline constexpr std::array<const char*, 7> kOfflineOctoArenas{
    "Fld_OctAmida01Hoko_OctMsn",
    "Fld_OctForestBattle_OctMsn",
    "Fld_OctDefenseZones_OctMsn",
    "Fld_OctKawaYagura_OctMsn",
    "Fld_OctNightTutorial_OctMsn",
    "Fld_OctPillarHoko_OctMsn",
    "Fld_OctVenueYagura_OctMsn",
};

inline const char* offline_octo_arena(const char* name) {
    if (!name) return nullptr;
    for (const char* arena : kOfflineOctoArenas)
        if (std::strcmp(name, arena) == 0) return arena;
    return nullptr;
}
}
