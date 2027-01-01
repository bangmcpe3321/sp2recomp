#pragma once
#include <nx/offline_octo_lifecycle.h>
#include <limits>

namespace nx {
enum class OfflineOctoRoundPhase : uint32_t { Unbound, Waiting, Playing, ResultReady, RetryPending, Interrupted };
enum class OfflineOctoSaveState : uint8_t { Unverified, Requested, Committed, Failed };
enum class OfflineOctoRoundEvent : uint32_t {
    Constructed = 0x00f080ac, Destroyed = 0x00f188c4,
    Progress = 0x00f0b1ec, Goal = 0x00f0ad98,
    Death = 0x00f0c198, Fall = 0x00f0c408, Respawn = 0x00f0c760,
    ContinueMenu = 0x00f0ca9c, GameOverMenu = 0x00f0d014,
    RetryRequested = 0x00f134bc, ResultWritten = 0x00f1156c,
};

struct OfflineOctoRoundSnapshot {
    uint64_t owner = 0;
    uint64_t generation = 0;
    uint64_t attempt = 0;
    OfflineOctoRoundPhase phase = OfflineOctoRoundPhase::Unbound;
    int32_t result_kind = -1;
    uint32_t death_callbacks = 0;
    uint32_t respawn_callbacks = 0;
    uint32_t octo_kills = 0;
    uint32_t turf_raw = 0;
    OfflineOctoSaveState save_state = OfflineOctoSaveState::Unverified;
};

struct OfflineOctoRoundScore {
    uint64_t clears = 0;
    uint64_t failures = 0;
    uint64_t kills = 0;
    uint64_t turf_raw = 0;
};

inline uint32_t offline_octo_turf_points(uint64_t raw) noexcept {
    return static_cast<uint32_t>(static_cast<double>(raw) * 0.015625 / 3.3);
}

enum class OfflineOctoSeriesPhase { Idle, Playing, ReplayReady, AwaitingStart, Complete, Stopped };
struct OfflineOctoSeries {
    uint32_t target = 1, completed = 0;
    OfflineOctoSeriesPhase phase = OfflineOctoSeriesPhase::Idle;
    uint64_t owner = 0, generation = 0, attempt = 0;
    bool active() const noexcept {
        return phase == OfflineOctoSeriesPhase::Playing || phase == OfflineOctoSeriesPhase::ReplayReady ||
               phase == OfflineOctoSeriesPhase::AwaitingStart;
    }
    bool matches(const OfflineOctoRoundSnapshot& state) const noexcept {
        return owner == state.owner && generation == state.generation && attempt == state.attempt;
    }
};

class OfflineOctoRounds {
public:
    static constexpr size_t history_capacity = 64;

    bool observe(uint64_t owner, OfflineOctoRoundEvent event, int32_t result_kind = -1) noexcept {
        if (!owner) return false;
        if (event == OfflineOctoRoundEvent::Constructed) {
            if (generation_ == std::numeric_limits<uint64_t>::max()) return false;
            retire();
            current_ = {};
            current_.owner = owner;
            current_.generation = ++generation_;
            current_.phase = OfflineOctoRoundPhase::Waiting;
            if (series_.phase == OfflineOctoSeriesPhase::AwaitingStart && series_.attempt) {
                series_.owner = current_.owner;
                series_.generation = current_.generation;
                series_.attempt = 0;
            } else if (series_.active()) series_.phase = OfflineOctoSeriesPhase::Stopped;
            return true;
        }
        if (owner != current_.owner) return false;
        if (event == OfflineOctoRoundEvent::Destroyed) {
            if (series_.active() && (series_.phase != OfflineOctoSeriesPhase::AwaitingStart || !series_.attempt))
                series_.phase = OfflineOctoSeriesPhase::Stopped;
            retire();
            current_ = {};
            return true;
        }
        if (event == OfflineOctoRoundEvent::Progress) {
            if (current_.phase == OfflineOctoRoundPhase::Playing) return false;
            if (attempt_ == std::numeric_limits<uint64_t>::max()) return false;
            retire();
            const auto generation = current_.generation;
            current_ = {};
            current_.owner = owner;
            current_.generation = generation;
            current_.attempt = ++attempt_;
            current_.phase = OfflineOctoRoundPhase::Playing;
            if (series_.phase == OfflineOctoSeriesPhase::AwaitingStart &&
                series_.owner == owner && series_.generation == generation) {
                series_.attempt = current_.attempt;
                series_.phase = OfflineOctoSeriesPhase::Playing;
            } else if (series_.active()) series_.phase = OfflineOctoSeriesPhase::Stopped;
            return true;
        }
        if (!current_.attempt) return false;
        if (event == OfflineOctoRoundEvent::ResultWritten) {
            if (current_.phase != OfflineOctoRoundPhase::Playing || result_kind < 0 || result_kind > 2)
                return false;
            if (current_.result_kind == result_kind) return false;
            current_.result_kind = result_kind;
            return true;
        }
        if (event == OfflineOctoRoundEvent::Goal || event == OfflineOctoRoundEvent::ContinueMenu ||
            event == OfflineOctoRoundEvent::GameOverMenu) {
            const bool goal = event == OfflineOctoRoundEvent::Goal;
            const bool matching_result = goal ? current_.result_kind == 1 || current_.result_kind == 2
                                              : current_.result_kind == 0;
            if (current_.phase != OfflineOctoRoundPhase::Playing || !matching_result) return false;
            current_.phase = OfflineOctoRoundPhase::ResultReady;
            auto& total = goal ? score_.clears : score_.failures;
            if (total != std::numeric_limits<uint64_t>::max()) ++total;
            if (series_.phase == OfflineOctoSeriesPhase::Playing && series_.matches(current_)) {
                if (!goal) series_.phase = OfflineOctoSeriesPhase::Stopped;
                else {
                    ++series_.completed;
                    series_.phase = series_.completed == series_.target ? OfflineOctoSeriesPhase::Complete
                                                                       : OfflineOctoSeriesPhase::ReplayReady;
                }
            }
            return true;
        }
        if (event == OfflineOctoRoundEvent::RetryRequested) {
            if (current_.phase != OfflineOctoRoundPhase::ResultReady || current_.result_kind != 0)
                return false;
            current_.phase = OfflineOctoRoundPhase::RetryPending;
            return true;
        }
        if (current_.phase != OfflineOctoRoundPhase::Playing) return false;
        if (event == OfflineOctoRoundEvent::Death || event == OfflineOctoRoundEvent::Fall) {
            if (current_.death_callbacks == std::numeric_limits<uint32_t>::max()) return false;
            ++current_.death_callbacks;
            return true;
        }
        if (event == OfflineOctoRoundEvent::Respawn) {
            if (current_.respawn_callbacks == std::numeric_limits<uint32_t>::max()) return false;
            ++current_.respawn_callbacks;
            return true;
        }
        return false;
    }

    const OfflineOctoRoundSnapshot& current() const noexcept { return current_; }
    const OfflineOctoRoundScore& score() const noexcept { return score_; }
    const OfflineOctoSeries& series() const noexcept { return series_; }
    bool observe_save_request(uint64_t owner, bool accepted) noexcept {
        if (!owner || owner != current_.owner || !current_.attempt) return false;
        if (current_.phase != OfflineOctoRoundPhase::Playing &&
            current_.phase != OfflineOctoRoundPhase::ResultReady) return false;
        if (current_.save_state == OfflineOctoSaveState::Committed) return false;
        current_.save_state = accepted ? OfflineOctoSaveState::Requested : OfflineOctoSaveState::Failed;
        return true;
    }
    bool observe_save_commit(uint32_t result) noexcept {
        if (!current_.owner || !current_.attempt ||
            current_.save_state != OfflineOctoSaveState::Requested) return false;
        current_.save_state = result == 0 ? OfflineOctoSaveState::Committed : OfflineOctoSaveState::Failed;
        return true;
    }
    bool observe_kill() noexcept {
        if (!current_.owner || !current_.attempt || current_.phase != OfflineOctoRoundPhase::Playing)
            return false;
        if (current_.octo_kills != std::numeric_limits<uint32_t>::max())
            ++current_.octo_kills;
        if (score_.kills != std::numeric_limits<uint64_t>::max())
            ++score_.kills;
        return true;
    }
    bool observe_turf(uint32_t delta_raw) noexcept {
        if (!current_.owner || !current_.attempt ||
            current_.phase != OfflineOctoRoundPhase::Playing || delta_raw == 0)
            return false;
        const uint32_t room32 = std::numeric_limits<uint32_t>::max() - current_.turf_raw;
        current_.turf_raw = delta_raw > room32 ? std::numeric_limits<uint32_t>::max()
                                               : current_.turf_raw + delta_raw;
        const uint64_t room64 = std::numeric_limits<uint64_t>::max() - score_.turf_raw;
        score_.turf_raw = uint64_t(delta_raw) > room64 ? std::numeric_limits<uint64_t>::max()
                                                       : score_.turf_raw + delta_raw;
        return true;
    }
    bool series_select() noexcept {
        if (series_.active()) return false;
        series_ = {series_.target == 1 ? 3u : series_.target == 3 ? 5u : 1u};
        return true;
    }
    bool series_toggle() noexcept {
        if (series_.active()) { series_.phase = OfflineOctoSeriesPhase::Stopped; return true; }
        if (current_.phase != OfflineOctoRoundPhase::Playing) return false;
        series_.completed = 0;
        series_.phase = OfflineOctoSeriesPhase::Playing;
        series_.owner = current_.owner;
        series_.generation = current_.generation;
        series_.attempt = current_.attempt;
        return true;
    }
    void series_queued(const OfflineOctoRoundSnapshot& state, bool accepted) noexcept {
        if (series_.phase == OfflineOctoSeriesPhase::ReplayReady && series_.matches(state))
            series_.phase = accepted ? OfflineOctoSeriesPhase::AwaitingStart : OfflineOctoSeriesPhase::Stopped;
    }
    size_t history_size() const noexcept { return history_size_; }
    const OfflineOctoRoundSnapshot* history(size_t oldest_index) const noexcept {
        if (oldest_index >= history_size_) return nullptr;
        return &history_[(history_next_ + history_capacity - history_size_ + oldest_index) % history_capacity];
    }

private:
    void retire() noexcept {
        if (!current_.attempt) return;
        auto previous = current_;
        if (previous.phase == OfflineOctoRoundPhase::Playing)
            previous.phase = OfflineOctoRoundPhase::Interrupted;
        history_[history_next_] = previous;
        history_next_ = (history_next_ + 1) % history_capacity;
        if (history_size_ < history_capacity) ++history_size_;
    }

    OfflineOctoRoundSnapshot current_{};
    OfflineOctoRoundScore score_{};
    OfflineOctoSeries series_{};
    std::array<OfflineOctoRoundSnapshot, history_capacity> history_{};
    size_t history_next_ = 0;
    size_t history_size_ = 0;
    uint64_t generation_ = 0;
    uint64_t attempt_ = 0;
};

struct OfflineOctoRoundService {
    std::mutex mutex;
    OfflineOctoRounds rounds;
    unsigned emitted = 0;
    unsigned turf_emitted = 0;
};

inline OfflineOctoRoundService& offline_octo_round_service() {
    static OfflineOctoRoundService service;
    return service;
}

inline OfflineOctoRoundSnapshot offline_octo_round_snapshot() {
    auto& service = offline_octo_round_service();
    std::lock_guard lock(service.mutex);
    return service.rounds.current();
}

struct OfflineOctoRoundScorecard {
    OfflineOctoRoundSnapshot current;
    OfflineOctoRoundScore score;
    OfflineOctoSeries series;
};

inline OfflineOctoRoundScorecard offline_octo_round_scorecard() {
    auto& service = offline_octo_round_service();
    std::lock_guard lock(service.mutex);
    return {service.rounds.current(), service.rounds.score(), service.rounds.series()};
}

inline void offline_octo_round_record(uint64_t owner, OfflineOctoRoundEvent event,
                                     int32_t result_kind = -1) noexcept {
    try {
        auto& service = offline_octo_round_service();
        std::lock_guard lock(service.mutex);
        if (!service.rounds.observe(owner, event, result_kind) || service.emitted == 256) return;
        ++service.emitted;
        const auto& state = service.rounds.current();
        log("offline octo round: owner=%llx generation=%llu attempt=%llu event=%08x phase=%u kind=%d; save/replay unverified",
            static_cast<unsigned long long>(owner), static_cast<unsigned long long>(state.generation),
            static_cast<unsigned long long>(state.attempt), static_cast<uint32_t>(event),
            static_cast<uint32_t>(state.phase), state.result_kind);
    } catch (...) {
    }
}

inline void offline_octo_save_requested(uint64_t owner, bool accepted) noexcept {
    try {
        auto& service = offline_octo_round_service();
        std::lock_guard lock(service.mutex);
        if (!service.rounds.observe_save_request(owner, accepted) || service.emitted == 256) return;
        ++service.emitted;
        const auto& state = service.rounds.current();
        log("offline octo save: owner=%llx generation=%llu attempt=%llu requested accepted=%u state=%u",
            static_cast<unsigned long long>(owner), static_cast<unsigned long long>(state.generation),
            static_cast<unsigned long long>(state.attempt), unsigned(accepted), unsigned(state.save_state));
    } catch (...) {
    }
}

inline void offline_octo_save_committed(const char* mount, uint32_t result) noexcept {
    try {
        auto& service = offline_octo_round_service();
        std::lock_guard lock(service.mutex);
        if (!service.rounds.observe_save_commit(result) || service.emitted == 256) return;
        ++service.emitted;
        const auto& state = service.rounds.current();
        log("offline octo save: owner=%llx generation=%llu attempt=%llu commit mount=%s result=%#x state=%u",
            static_cast<unsigned long long>(state.owner), static_cast<unsigned long long>(state.generation),
            static_cast<unsigned long long>(state.attempt), mount ? mount : "", result, unsigned(state.save_state));
    } catch (...) {
    }
}

inline void offline_octo_kill_record(uint64_t actor, uint32_t arg1, uint32_t arg2) noexcept {
    try {
        auto& service = offline_octo_round_service();
        std::lock_guard lock(service.mutex);
        if (!service.rounds.observe_kill() || service.emitted == 256) return;
        ++service.emitted;
        const auto& state = service.rounds.current();
        const auto& total = service.rounds.score();
        log("offline octo kill: owner=%llx generation=%llu attempt=%llu actor=%llx a1=%u a2=%u round_kills=%u total_kills=%llu",
            static_cast<unsigned long long>(state.owner), static_cast<unsigned long long>(state.generation),
            static_cast<unsigned long long>(state.attempt), static_cast<unsigned long long>(actor),
            arg1, arg2, state.octo_kills, static_cast<unsigned long long>(total.kills));
    } catch (...) {
    }
}

inline bool offline_octo_observe_turf(uint32_t player_idx, uint32_t delta_raw,
                                      uint32_t player_raw) noexcept {
    if (player_idx != 0 || delta_raw == 0) return false;
    try {
        auto& service = offline_octo_round_service();
        std::lock_guard lock(service.mutex);
        const uint32_t prev_round_raw = service.rounds.current().turf_raw;
        if (!service.rounds.observe_turf(delta_raw)) return false;
        const auto& state = service.rounds.current();
        const auto& total = service.rounds.score();
        const uint32_t old_p = offline_octo_turf_points(prev_round_raw);
        const uint32_t new_p = offline_octo_turf_points(state.turf_raw);
        if (service.turf_emitted < 32 && (prev_round_raw == 0 || new_p / 50 > old_p / 50)) {
            ++service.turf_emitted;
            const uint32_t total_p = offline_octo_turf_points(total.turf_raw);
            log("[sp2] offline octo turf: player=%u delta=%u player_raw=%u round_raw=%u round_p=%u total_p=%u gen=%llu attempt=%u",
                player_idx, delta_raw, player_raw, state.turf_raw, new_p, total_p,
                static_cast<unsigned long long>(state.generation),
                static_cast<unsigned>(state.attempt));
        }
        return true;
    } catch (...) {
        return false;
    }
}

class OfflineOctoRoundScope {
public:
    OfflineOctoRoundScope(bool selected, uint64_t owner, OfflineOctoRoundEvent event) noexcept
        : selected_(selected), owner_(owner), event_(event), exceptions_(std::uncaught_exceptions()) {}
    OfflineOctoRoundScope(const OfflineOctoRoundScope&) = delete;
    OfflineOctoRoundScope& operator=(const OfflineOctoRoundScope&) = delete;
    ~OfflineOctoRoundScope() noexcept {
        if (selected_ && std::uncaught_exceptions() == exceptions_)
            offline_octo_round_record(owner_, event_);
    }

private:
    bool selected_;
    uint64_t owner_;
    OfflineOctoRoundEvent event_;
    int exceptions_;
};
}
