#pragma once
#include <nx/offline_octo.h>
#include <array>
#include <exception>
#include <mutex>

namespace nx {
void log(const char*, ...);

enum class OfflineOctoCallback : uint32_t {
    ProgressEntry = 0x00f0b1ec,
    GoalEntry = 0x00f0ad98,
    DeathEntry = 0x00f0c198,
    FallEntry = 0x00f0c408,
    RespawnEntry = 0x00f0c760,
};

struct OfflineOctoLifecycleEvent {
    uint64_t sequence = 0;
    uint64_t owner = 0;
    OfflineOctoCallback callback = OfflineOctoCallback::ProgressEntry;
};

class OfflineOctoLifecycleJournal {
public:
    static constexpr size_t capacity = 256;

    bool record(uint64_t owner, OfflineOctoCallback callback) noexcept {
        if (!owner || count_ == capacity) return false;
        switch (callback) {
        case OfflineOctoCallback::ProgressEntry:
        case OfflineOctoCallback::GoalEntry:
        case OfflineOctoCallback::DeathEntry:
        case OfflineOctoCallback::FallEntry:
        case OfflineOctoCallback::RespawnEntry:
            break;
        default:
            return false;
        }
        events_[count_] = {uint64_t(count_) + 1, owner, callback};
        ++count_;
        return true;
    }

    size_t size() const noexcept { return count_; }
    const OfflineOctoLifecycleEvent* data() const noexcept { return events_.data(); }

private:
    std::array<OfflineOctoLifecycleEvent, capacity> events_{};
    size_t count_ = 0;
};

inline bool offline_octo_lifecycle_requested() {
    const char* flag = std::getenv("NX_OFFLINE_OCTO_LIFECYCLE");
    if (!flag || !*flag || std::strcmp(flag, "0") == 0) return false;
    if (std::strcmp(flag, "1") != 0)
        throw std::runtime_error("NX_OFFLINE_OCTO_LIFECYCLE must be 0 or 1");
    if (!offline_octo_enabled())
        throw std::runtime_error("Octoling lifecycle observation requires NX_OFFLINE_OCTO=1");
    return true;
}

template<class ModeQuery>
bool offline_octo_lifecycle_selected(CPU& cpu, ModeQuery query) {
    if (!offline_octo_lifecycle_requested()) return false;
    const CPU saved = cpu;
    bool selected = false;
    try {
        query(cpu);
        const uint32_t mode = uint32_t(cpu.x[0]);
        const uint64_t slot = ld<uint64_t>(NX_BASE + 0x2cfcf88ull);
        const uint64_t status = slot ? ld<uint64_t>(slot) : 0;
        const char* map = status ? reinterpret_cast<const char*>(ld<uint64_t>(status + 0x50)) : nullptr;
        selected = mode == 15 && offline_octo_arena(map);
    } catch (...) {
        cpu = saved;
        throw;
    }
    cpu = saved;
    return selected;
}

inline void offline_octo_lifecycle_record(uint64_t owner, OfflineOctoCallback callback) noexcept {
    static std::mutex mutex;
    static OfflineOctoLifecycleJournal journal;
    try {
        std::lock_guard lock(mutex);
        if (!journal.record(owner, callback)) return;
        log("offline octo lifecycle: seq=%llu owner=%llx callback=%08x returned; result/restart unverified",
            static_cast<unsigned long long>(journal.size()),
            static_cast<unsigned long long>(owner), static_cast<uint32_t>(callback));
    } catch (...) {
    }
}

class OfflineOctoCallbackScope {
public:
    OfflineOctoCallbackScope(bool selected, uint64_t owner, OfflineOctoCallback callback) noexcept
        : selected_(selected), owner_(owner), callback_(callback), exceptions_(std::uncaught_exceptions()) {}
    OfflineOctoCallbackScope(const OfflineOctoCallbackScope&) = delete;
    OfflineOctoCallbackScope& operator=(const OfflineOctoCallbackScope&) = delete;
    ~OfflineOctoCallbackScope() noexcept {
        if (selected_ && std::uncaught_exceptions() == exceptions_)
            offline_octo_lifecycle_record(owner_, callback_);
    }

private:
    bool selected_;
    uint64_t owner_;
    OfflineOctoCallback callback_;
    int exceptions_;
};
}
