// Verified USA v5.5.2 Rival probes. Observation only; no guest memory access.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace nx {
void log(const char* fmt, ...);

inline bool ai_observe_enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("NX_AI_OBSERVE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    return enabled;
}

inline void ai_observe(uint32_t site, uint64_t owner, uint64_t request = UINT64_MAX) {
    if (!ai_observe_enabled()) return;
    // ponytail: 256 process-wide events, not persistent actor identities or telemetry.
    static std::atomic<unsigned> events{0};
    unsigned event = events.load(std::memory_order_relaxed);
    while (event < 256) {
        if (events.compare_exchange_weak(event, event + 1, std::memory_order_relaxed)) {
            log("AI observe: event=%u site=%08x owner=%llx request=%llx (request=ffffffffffffffff means entry; observation only)",
                event, site, static_cast<unsigned long long>(owner),
                static_cast<unsigned long long>(request));
            return;
        }
    }
}

template<uint32_t Site> inline void ai_observe_callback(uint64_t owner) {
    // ponytail: one entry per callback site/process, not per-actor transition tracing.
    static std::atomic<bool> seen{false};
    if (ai_observe_enabled() && !seen.exchange(true, std::memory_order_relaxed))
        ai_observe(Site, owner);
}
}  // namespace nx
