#pragma once
// Windows P-core pinning, EcoQoS/power-throttling disable, timer resolution,
// and high-resolution waitable-timer + spin pacing.
//
// All post-Win7 APIs are resolved dynamically from kernel32.dll via
// GetModuleHandleW + GetProcAddress so zero new static DLL imports are added.

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <immintrin.h>
#endif

namespace nx::perf {

using LogFn = void (*)(const char*, ...);

inline bool env_enabled_default_on(const char* name) {
    const char* e = std::getenv(name);
    return !(e && e[0] == '0' && e[1] == '\0');
}

inline bool pcore_pin_enabled() {
    static const bool on = env_enabled_default_on("NX_PCORE_PIN");
    return on;
}

inline bool precise_pacing_enabled() {
    static const bool on = env_enabled_default_on("NX_PRECISE_PACING");
    return on;
}

#if defined(_WIN32)

namespace detail {

// Official Windows PROCESS_POWER_THROTTLING_STATE ABI.
struct LocalPowerThrottlingState {
    ULONG version;       // PROCESS_POWER_THROTTLING_CURRENT_VERSION == 1
    ULONG control_mask;  // PROCESS_POWER_THROTTLING_EXECUTION_SPEED == 0x1
    ULONG state_mask;    // 0 == disable throttling
};

// Official Windows SYSTEM_CPU_SET_INFORMATION ABI (step by `size`).
struct LocalCpuSetInfo {
    DWORD size;
    DWORD type;  // 0 == CpuSetInformation
    struct {
        DWORD id;
        WORD group;
        BYTE logical_processor_index;
        BYTE core_index;
        BYTE last_level_cache_index;
        BYTE numa_node_index;
        BYTE efficiency_class;
        BYTE all_flags;
        DWORD reserved_or_scheduling_class;
        DWORD64 allocation_tag;
    } cpu_set;
};

using FnSetProcessInformation = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
using FnGetSystemCpuSetInformation = BOOL(WINAPI*)(LPVOID, ULONG, PULONG, HANDLE, ULONG);
using FnSetThreadSelectedCpuSets = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
using FnCreateWaitableTimerExW = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LPCWSTR, DWORD, DWORD);

constexpr int kProcessPowerThrottling = 4;
constexpr DWORD kCreateWaitableTimerHighResolution = 0x00000002u;

inline HMODULE kernel32() {
    static HMODULE mod = ::GetModuleHandleW(L"kernel32.dll");
    return mod;
}

inline uint64_t qpc_now_ns() {
    static const double scale = [] {
        LARGE_INTEGER freq{};
        ::QueryPerformanceFrequency(&freq);
        return freq.QuadPart > 0 ? (1e9 / double(freq.QuadPart)) : 1.0;
    }();
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return static_cast<uint64_t>(double(now.QuadPart) * scale);
}

struct CpuSetTopology {
    bool queried = false;
    bool hybrid = false;
    BYTE max_efficiency = 0;
    std::vector<ULONG> pcore_ids;
};

inline const CpuSetTopology& get_cpu_topology() {
    static CpuSetTopology topo;
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE k32 = kernel32();
        if (!k32) return;
        auto fn_get = reinterpret_cast<FnGetSystemCpuSetInformation>(
            ::GetProcAddress(k32, "GetSystemCpuSetInformation"));
        if (!fn_get) return;

        ULONG needed = 0;
        fn_get(nullptr, 0, &needed, ::GetCurrentProcess(), 0);
        if (needed == 0) return;

        std::vector<BYTE> buf(needed);
        if (!fn_get(buf.data(), needed, &needed, ::GetCurrentProcess(), 0)) return;

        topo.queried = true;
        bool has_any = false;
        BYTE min_eff = 0xFF;
        BYTE max_eff = 0;
        for (ULONG off = 0; off + sizeof(DWORD) * 2 <= needed;) {
            const auto* info = reinterpret_cast<const LocalCpuSetInfo*>(buf.data() + off);
            if (info->size == 0 || off + info->size > needed) break;
            if (info->type == 0) {
                const BYTE eff = info->cpu_set.efficiency_class;
                if (!has_any) {
                    min_eff = max_eff = eff;
                    has_any = true;
                } else {
                    if (eff < min_eff) min_eff = eff;
                    if (eff > max_eff) max_eff = eff;
                }
            }
            off += info->size;
        }
        if (!has_any) return;
        topo.max_efficiency = max_eff;
        topo.hybrid = (max_eff > min_eff);
        if (!topo.hybrid) return;

        for (ULONG off = 0; off + sizeof(DWORD) * 2 <= needed;) {
            const auto* info = reinterpret_cast<const LocalCpuSetInfo*>(buf.data() + off);
            if (info->size == 0 || off + info->size > needed) break;
            if (info->type == 0 && info->cpu_set.efficiency_class == max_eff) {
                topo.pcore_ids.push_back(info->cpu_set.id);
            }
            off += info->size;
        }
    });
    return topo;
}

}  // namespace detail

inline void init_process_qos(LogFn log_fn = nullptr) {
    static std::once_flag once;
    std::call_once(once, [log_fn] {
        if (!pcore_pin_enabled()) {
            if (log_fn) log_fn("perf: process QoS/P-core tuning disabled (NX_PCORE_PIN=0)");
            return;
        }
        bool eco_disabled = false;
        if (HMODULE k32 = detail::kernel32()) {
            auto fn_set_proc_info = reinterpret_cast<detail::FnSetProcessInformation>(
                ::GetProcAddress(k32, "SetProcessInformation"));
            if (fn_set_proc_info) {
                detail::LocalPowerThrottlingState pts{};
                pts.version = 1;       // PROCESS_POWER_THROTTLING_CURRENT_VERSION
                pts.control_mask = 1;  // PROCESS_POWER_THROTTLING_EXECUTION_SPEED
                pts.state_mask = 0;    // Disable EcoQoS / power throttling
                eco_disabled = fn_set_proc_info(::GetCurrentProcess(),
                                                detail::kProcessPowerThrottling,
                                                &pts, sizeof(pts)) != FALSE;
            }
        }
        const bool prio_ok = ::SetPriorityClass(::GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS) != FALSE;
        const bool timer_ok = ::timeBeginPeriod(1) == TIMERR_NOERROR;
        if (log_fn) {
            log_fn("perf: process QoS: EcoQoS-off=%s, priority=ABOVE_NORMAL(%s), timeBeginPeriod(1)=%s",
                   eco_disabled ? "ok" : "skip", prio_ok ? "ok" : "fail", timer_ok ? "ok" : "fail");
        }
    });
}

inline void pin_current_thread_pcores(const char* label, LogFn log_fn = nullptr) {
    if (!pcore_pin_enabled()) return;
    const char* name = label ? label : "thread";
    const bool prio_ok = ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL) != FALSE;
    const auto& topo = detail::get_cpu_topology();
    if (!topo.queried) {
        if (log_fn) {
            log_fn("perf: [%s] CPU set query unavailable; priority=ABOVE_NORMAL(%s)",
                   name, prio_ok ? "ok" : "fail");
        }
        return;
    }
    if (!topo.hybrid || topo.pcore_ids.empty()) {
        if (log_fn) {
            log_fn("perf: [%s] uniform CPU (no hybrid E-cores); affinity unrestricted, priority=ABOVE_NORMAL(%s)",
                   name, prio_ok ? "ok" : "fail");
        }
        return;
    }
    bool pinned = false;
    if (HMODULE k32 = detail::kernel32()) {
        auto fn_set = reinterpret_cast<detail::FnSetThreadSelectedCpuSets>(
            ::GetProcAddress(k32, "SetThreadSelectedCpuSets"));
        if (fn_set) {
            pinned = fn_set(::GetCurrentThread(),
                            topo.pcore_ids.data(),
                            static_cast<ULONG>(topo.pcore_ids.size())) != FALSE;
        }
    }
    if (log_fn) {
        log_fn("perf: [%s] hybrid CPU P-core pin %s (%zu logical CPUs, maxEfficiencyClass=%u), priority=ABOVE_NORMAL(%s)",
               name, pinned ? "ok" : "failed", topo.pcore_ids.size(),
               unsigned(topo.max_efficiency), prio_ok ? "ok" : "fail");
    }
}

inline void precise_wait_until_ns(uint64_t target_ns, uint64_t (*now_ns_fn)() = nullptr) {
    auto now_fn = now_ns_fn ? now_ns_fn : &detail::qpc_now_ns;
    uint64_t now = now_fn();
    if (now >= target_ns) return;

    if (!precise_pacing_enabled()) {
        const uint64_t rem_ns = target_ns - now;
        const DWORD ms = static_cast<DWORD>(rem_ns / 1000000ULL);
        if (ms > 0) ::Sleep(ms);
        return;
    }

    thread_local HANDLE tl_timer = []() -> HANDLE {
        HMODULE k32 = detail::kernel32();
        if (k32) {
            auto fn_create_ex = reinterpret_cast<detail::FnCreateWaitableTimerExW>(
                ::GetProcAddress(k32, "CreateWaitableTimerExW"));
            if (fn_create_ex) {
                HANDLE h = fn_create_ex(nullptr, nullptr,
                                        detail::kCreateWaitableTimerHighResolution,
                                        TIMER_ALL_ACCESS);
                if (h) return h;
            }
        }
        return ::CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }();

    while (now < target_ns) {
        const uint64_t rem = target_ns - now;
        if (rem > 600000ULL && tl_timer) {
            // Sleep until ~0.5 ms before target in negative 100 ns relative units.
            const uint64_t sleep_100ns = (rem - 500000ULL) / 100ULL;
            if (sleep_100ns > 0) {
                LARGE_INTEGER due{};
                due.QuadPart = -static_cast<LONGLONG>(sleep_100ns);
                if (::SetWaitableTimer(tl_timer, &due, 0, nullptr, nullptr, FALSE)) {
                    ::WaitForSingleObject(tl_timer, INFINITE);
                }
            }
        } else {
            YieldProcessor();
        }
        now = now_fn();
    }
}

#else

inline void init_process_qos(LogFn = nullptr) {}
inline void pin_current_thread_pcores(const char*, LogFn = nullptr) {}
inline void precise_wait_until_ns(uint64_t, uint64_t (*)() = nullptr) {}

#endif

}  // namespace nx::perf
