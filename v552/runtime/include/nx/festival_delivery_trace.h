// Optional local-delivery diagnostics. No guest memory reads or state changes.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <mutex>

namespace nx {
void log(const char* fmt, ...);

inline bool festival_delivery_trace_enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("NX_FESTIVAL_DELIVERY_TRACE");
        return value && value[0] == '1' && value[1] == '\0';
    }();
    return enabled;
}

template<uint32_t Site> inline void festival_delivery_trace(uint64_t value) {
    if (!festival_delivery_trace_enabled()) return;
    static std::mutex mutex;
    static bool seen = false;
    static uint64_t last = 0;
    static unsigned events = 0;
    std::lock_guard lock(mutex);
    // ponytail: 16 value changes per site/process; add a capture file for longer traces.
    if (events == 16 || (seen && last == value)) return;
    seen = true;
    last = value;
    ++events;
    log("festival delivery: site=%08x value=%llx (read-only diagnostic)", Site,
        static_cast<unsigned long long>(value));
}
} // namespace nx
