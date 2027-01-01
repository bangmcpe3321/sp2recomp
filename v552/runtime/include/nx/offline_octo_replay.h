#pragma once
#include <nx/offline_octo_rounds.h>

namespace nx {
struct OfflineOctoReplayRequest {
    uint64_t owner = 0, generation = 0, attempt = 0;
    bool operator==(const OfflineOctoReplayRequest&) const = default;
};
enum class OfflineOctoReplayStatus { None, Armed, Processing, Queued, Rejected };
struct OfflineOctoReplayService {
    std::mutex mutex;
    OfflineOctoReplayRequest request;
    OfflineOctoReplayStatus status = OfflineOctoReplayStatus::None;
};
inline OfflineOctoReplayService& offline_octo_replay_service() {
    static OfflineOctoReplayService service;
    return service;
}
inline bool offline_octo_series_request(bool select) {
    if (!offline_octo_lifecycle_requested()) return false;
    auto& rounds = offline_octo_round_service();
    auto& service = offline_octo_replay_service();
    std::scoped_lock lock(rounds.mutex, service.mutex);
    if (!(select ? rounds.rounds.series_select() : rounds.rounds.series_toggle())) return false;
    service.request = {};
    service.status = OfflineOctoReplayStatus::None;
    return true;
}
inline bool offline_octo_replay_eligible(const OfflineOctoRoundSnapshot& state) {
    return state.owner && state.attempt &&
        (state.phase == OfflineOctoRoundPhase::Playing ||
         (state.phase == OfflineOctoRoundPhase::ResultReady &&
          (state.result_kind == 1 || state.result_kind == 2)));
}
inline const wchar_t* offline_octo_replay_label(const OfflineOctoRoundSnapshot& state) {
    if (!offline_octo_replay_eligible(state)) return nullptr;
    auto& service = offline_octo_replay_service();
    std::lock_guard lock(service.mutex);
    if (service.request == OfflineOctoReplayRequest{state.owner, state.generation, state.attempt}) {
        switch (service.status) {
        case OfflineOctoReplayStatus::Armed: return L"Replay ARMED: finish once, then exit results";
        case OfflineOctoReplayStatus::Processing: return L"Replay handoff in progress";
        case OfflineOctoReplayStatus::Queued: return L"Replay queued through original scene flow";
        case OfflineOctoReplayStatus::Rejected: return L"Replay rejected: no automatic retry";
        default: break;
        }
    }
    return L"F8: arm replay after success";
}
inline bool offline_octo_replay_request() {
    if (!offline_octo_lifecycle_requested()) return false;
    auto& rounds = offline_octo_round_service();
    auto& service = offline_octo_replay_service();
    std::scoped_lock lock(rounds.mutex, service.mutex);
    if (rounds.rounds.series().active()) return false; // F7 owns cancellation while a finite series is active.
    const auto state = rounds.rounds.current();
    if (!offline_octo_replay_eligible(state)) return false;
    const OfflineOctoReplayRequest request{state.owner, state.generation, state.attempt};
    if (service.request == request && service.status != OfflineOctoReplayStatus::None &&
        service.status != OfflineOctoReplayStatus::Rejected) return false;
    service.request = request;
    service.status = OfflineOctoReplayStatus::Armed;
    return true;
}

// Consume only at the original result-exit scene request, never from the window thread.
template<class ModeQuery, class SceneLookup, class SceneQueue>
bool offline_octo_replay_exit(CPU& cpu, uint64_t owner, ModeQuery mode_query,
                              SceneLookup lookup, SceneQueue queue) {
    const auto card = offline_octo_round_scorecard();
    const bool series_replay = offline_octo_lifecycle_requested() && card.current.owner == owner &&
        card.series.phase == OfflineOctoSeriesPhase::ReplayReady && card.series.matches(card.current);
    if (card.series.active() && !series_replay) return false;
    OfflineOctoReplayRequest request;
    {
        auto& service = offline_octo_replay_service();
        std::lock_guard lock(service.mutex);
        if (series_replay) {
            service.request = {card.current.owner, card.current.generation, card.current.attempt};
            service.status = OfflineOctoReplayStatus::Armed;
        }
        if (service.request.owner != owner || service.status != OfflineOctoReplayStatus::Armed) return false;
        request = service.request;
        service.status = OfflineOctoReplayStatus::Processing;
    }
    if (!request.owner) return false;
    auto complete = [&](bool accepted) {
        {
            auto& rounds = offline_octo_round_service();
            std::lock_guard lock(rounds.mutex);
            OfflineOctoRoundSnapshot state{};
            state.owner = request.owner; state.generation = request.generation; state.attempt = request.attempt;
            rounds.rounds.series_queued(state, accepted);
        }
        auto& service = offline_octo_replay_service();
        std::lock_guard lock(service.mutex);
        if (service.request == request && service.status == OfflineOctoReplayStatus::Processing)
            service.status = accepted ? OfflineOctoReplayStatus::Queued : OfflineOctoReplayStatus::Rejected;
    };
    const CPU saved = cpu;
    try {
        const auto state = offline_octo_round_snapshot();
        if (state.owner != request.owner ||
            state.generation != request.generation || state.attempt != request.attempt ||
            state.phase != OfflineOctoRoundPhase::ResultReady ||
            (state.result_kind != 1 && state.result_kind != 2) ||
            !offline_octo_lifecycle_selected(cpu, mode_query)) {
            log("offline octo replay: rejected stale or unfinished round");
            complete(false);
            cpu = saved;
            return false;
        }
        auto global = [](uint64_t offset) {
            const auto slot = ld<uint64_t>(NX_BASE + offset);
            return slot ? ld<uint64_t>(slot) : 0;
        };
        const auto app = global(0x2cfeea0), registry = global(0x2cfefc0);
        const auto status = global(0x2cfcf88);
        const auto save_mgr = global(0x2cfea98);
        if (save_mgr && ld<uint8_t>(save_mgr + 0x34c)) {
            log("offline octo replay: rejected while save commit is in flight");
            complete(false);
            cpu = saved;
            return false;
        }
        const auto stage = ld<uint64_t>(request.owner + 0x538);
        const auto map = status ? ld<uint64_t>(status + 0x50) : 0;
        const auto destination = status ? ld<uint64_t>(status + 0x280) : 0;
        const auto capacity = status ? ld<uint32_t>(status + 0x288) : 0;
        const char* expected = offline_octo_arena(reinterpret_cast<const char*>(map));
        const auto stage_map = stage ? ld<uint64_t>(stage + 0x10) : 0; // Original catalog SafeString at +8.
        if (!app || !registry || !stage_map || !expected || !destination ||
            capacity < std::strlen(expected) + 1 || capacity > 1024 ||
            std::strcmp(reinterpret_cast<const char*>(stage_map), expected) != 0 ||
            ld<uint8_t>(app + 0x34c) || !ld<uint64_t>(app + 0x6e0) ||
            !ld<uint64_t>(app + 0x358) || !ld<uint32_t>(app + 0x360)) {
            log("offline octo replay: scene prerequisites unavailable");
            complete(false);
            cpu = saved;
            return false;
        }
        uint64_t name[2] = {ld<uint64_t>(NX_BASE + 0x2cfce28) + 0x10,
                            NX_BASE + 0x2416df5}; // Original SafeString and MissionOcta literal.
        cpu.x[0] = registry;
        cpu.x[1] = reinterpret_cast<uint64_t>(name);
        cpu.x[2] = 1;
        lookup(cpu);
        const auto index = uint32_t(cpu.x[0]);
        if (index == UINT32_MAX) {
            log("offline octo replay: MissionOcta is not registered");
            complete(false);
            cpu = saved;
            return false;
        }
        std::array<uint8_t, 1024> previous_map{};
        std::memcpy(previous_map.data(), reinterpret_cast<const void*>(destination), capacity);
        // Serialize cancellation with the original non-forced queue. That queue only
        // copies its request; it does not execute scene construction or round callbacks.
        std::unique_lock<std::mutex> series_lock;
        if (series_replay) {
            auto& rounds = offline_octo_round_service();
            series_lock = std::unique_lock(rounds.mutex);
            const auto& latest = rounds.rounds.series();
            if (latest.phase != OfflineOctoSeriesPhase::ReplayReady || !latest.matches(state)) {
                series_lock.unlock(); complete(false); cpu = saved; return false;
            }
        }
        std::memcpy(reinterpret_cast<void*>(destination), expected, std::strlen(expected) + 1);
        cpu.x[0] = app;
        cpu.x[1] = index;
        cpu.x[2] = 0;
        cpu.x[3] = 0; // Preserve the original queue's busy-state rejection; never force.
        try {
            queue(cpu);
        } catch (...) {
            std::memcpy(reinterpret_cast<void*>(destination), previous_map.data(), capacity);
            if (series_lock.owns_lock()) series_lock.unlock();
            throw;
        }
        const bool accepted = (cpu.x[0] & 1) != 0;
        if (!accepted) std::memcpy(reinterpret_cast<void*>(destination), previous_map.data(), capacity);
        if (series_lock.owns_lock()) {
            offline_octo_round_service().rounds.series_queued(state, accepted);
            series_lock.unlock();
        }
        log("offline octo replay: original scene queue accepted=%u arena=%s; no automatic retry", unsigned(accepted), expected);
        complete(accepted);
        cpu = saved;
        cpu.x[0] = accepted;
        return true;
    } catch (...) {
        complete(false);
        cpu = saved;
        throw;
    }
}
}
