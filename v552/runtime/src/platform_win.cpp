// Windows host: memory, threads, time, files, the game window (F11 / Alt+Enter fullscreen), XInput + keyboard,
// XAudio2, the Vulkan loader and win32 surface, crash handler, hardware watchpoints (NX_WATCH) and main().
#include <algorithm>
#include <cctype>
#include <atomic>
#include <mutex>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <thread>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <psapi.h>
#include <xaudio2.h>
#include <xinput.h>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <vulkan/vulkan.h>

#include <nx/game.h>
#include <nx/runtime.h>
#include <nx/mesh_failure_capture.h>
#include <nx/offline_octo_round_ui.h>
#include <nx/offline_octo_roster.h>
#include <nx/offline_octo_splatfest.h>
#include <nx/offline_octo_replay.h>
#include <nx/offline_octo_selector.h>
#include <nx/offline_octo_standalone.h>
#include <nx/versus_recon_bots.h>

#include "kernel.h"
#include "nvn/nvn_shader_progress.h"
#include "nvn/nvn_shader_warmup.h"
#include "nvn/pipeline_preparation.h"
#include "host_aes128.h"
#include "platform.h"
#include "display_settings.h"
#include "discord_presence.h"
#include "pc_input_bindings.h"
#include "mouse_gyro.h"
#include "mouse_auto_capture.h"
#include "mouse_cursor_clip.h"
#include "switch_pro_win.h"
#include "timer_win.h"  // PATCH-TIMER-RESOLUTION
#include "dev_stage_jump.h"

namespace nx::nvn { void save_pipeline_cache_on_exit(); }

extern "C" void nx_versus_debug_udp_send(const char*, int) {}

namespace nx {
namespace {
// While this file's statics initialise, before anything sleeps. Without it every sleep_for() rounds up to 15.6 ms.
struct RaiseTimerOnce {
    RaiseTimerOnce() { plat::raise_timer_resolution(); }
} g_raise_timer_once;
}  // namespace

HWND g_window = nullptr;
void boot();
}  // namespace nx

namespace nx::plat {

// ---- memory ---------------------------------------------------------------------------------------------------

namespace {

struct WwRegion {
    uintptr_t base = 0;
    size_t size = 0;
};

constexpr uint32_t kMaxWwRegions = 64;
std::mutex g_ww_mu;
WwRegion g_ww_regions[kMaxWwRegions]{};
std::atomic<uint32_t> g_ww_region_count{0};

constexpr uintptr_t kWwChunkShift = 21;
constexpr uintptr_t kWwChunkSize = uintptr_t(1) << kWwChunkShift;  // 2 MiB
constexpr uint32_t kMaxWwChunks = 2048;  // covers up to 4 GiB of actively used chunks
constexpr uint32_t kWwChunkKeySlots = 4096;
constexpr uint32_t kWwChunkKeyMask = kWwChunkKeySlots - 1;

constexpr uintptr_t kWwChunkKeyPresent = uintptr_t(1);
constexpr uintptr_t kWwChunkKeyBlacklisted = uintptr_t(2);
constexpr uintptr_t kWwChunkKeyFlags = kWwChunkKeyPresent | kWwChunkKeyBlacklisted;

struct WwChunk {
    uintptr_t base = 0;
    size_t size = 0;
    uint32_t key_slot = 0;
    uint8_t hot_strikes = 0;
    std::atomic<bool> blacklisted{false};
    std::atomic<bool> tex_watched{false};
    std::atomic<uint32_t> last_dirty_epoch{0};
    std::atomic<uint32_t> last_drained_epoch{0};
    std::atomic<uint32_t> last_active_epoch{0};
    std::atomic<uint32_t> min_valid_epoch{0};
};

struct TexWatch {
    uintptr_t base = 0;
    uintptr_t end = 0;
    std::atomic<bool> dirty{true};
    uint64_t checked_frame = UINT64_MAX;
};
constexpr uint32_t kMaxTexWatches = 32;
TexWatch g_tex_watches[kMaxTexWatches]{};
std::atomic<uint32_t> g_tex_watch_count{0};
std::atomic<uint64_t> g_tex_watch_clean_hits{0};
std::atomic<uint64_t> g_tex_watch_dirty_misses{0};

std::mutex g_ww_chunk_mu;
WwChunk g_ww_chunks[kMaxWwChunks]{};
std::atomic<uintptr_t> g_ww_chunk_keys[kWwChunkKeySlots]{};  // chunk_base_aligned | flags (0 = empty)
uint16_t g_ww_chunk_key_indices[kWwChunkKeySlots]{};
std::atomic<uint32_t> g_ww_chunk_count{0};
std::atomic<uint32_t> g_ww_blacklisted_chunks{0};
std::atomic<uint64_t> g_ww_syscalls_skipped{0};

inline uint32_t ww_chunk_hash(uintptr_t chunk_idx) {
    return uint32_t(((chunk_idx ^ (chunk_idx >> 16)) * 0x9e3779b1u) & kWwChunkKeyMask);
}

// Returns 0 = not tracked, 1 = tracked & clean, 2 = tracked & blacklisted.
inline uint8_t ww_chunk_lookup_lockfree(uintptr_t chunk_base_aligned, uint16_t* out_idx = nullptr) {
    const uint32_t slot = ww_chunk_hash(chunk_base_aligned >> kWwChunkShift);
    for (uint32_t i = 0; i < kWwChunkKeySlots; ++i) {
        const uint32_t pos = (slot + i) & kWwChunkKeyMask;
        const uintptr_t k = g_ww_chunk_keys[pos].load(std::memory_order_acquire);
        if (k == 0) return 0;
        if ((k & ~kWwChunkKeyFlags) == chunk_base_aligned) {
            if (out_idx) *out_idx = g_ww_chunk_key_indices[pos];
            return (k & kWwChunkKeyBlacklisted) ? 2 : 1;
        }
    }
    return 0;
}

inline uint8_t ww_chunk_state_lockfree(uintptr_t chunk_base_aligned) {
    return ww_chunk_lookup_lockfree(chunk_base_aligned, nullptr);
}

void register_ww_region(void* base, size_t size) {
    if (!base || !size) return;
    std::lock_guard<std::mutex> lk(g_ww_mu);
    const uint32_t n = g_ww_region_count.load(std::memory_order_relaxed);
    if (n >= kMaxWwRegions) {
        nx::log("win: write-watch region table full (%u); region %p..%p untracked",
                kMaxWwRegions, base, static_cast<uint8_t*>(base) + size);
        return;
    }
    g_ww_regions[n] = {reinterpret_cast<uintptr_t>(base), size};
    g_ww_region_count.store(n + 1, std::memory_order_release);
}

}  // namespace

bool write_watch_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_WRITE_WATCH");
        return !(e && e[0] == '0' && e[1] == '\0');
    }();
    return on;
}

bool write_watch_covers(uintptr_t addr, uint64_t size) {
    if (!size || !write_watch_enabled()) return false;
    if (size - 1 > UINTPTR_MAX - addr) return false;
    const uintptr_t end = addr + size;
    const uint32_t n = g_ww_region_count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < n; ++i) {
        const WwRegion& r = g_ww_regions[i];
        if (addr >= r.base && end <= r.base + r.size) return true;
    }
    return false;
}

uint32_t write_watch_chunk_count() {
    return g_ww_chunk_count.load(std::memory_order_acquire);
}

uint32_t write_watch_blacklisted_count() {
    return g_ww_blacklisted_chunks.load(std::memory_order_acquire);
}

uint64_t write_watch_syscalls_skipped() {
    return g_ww_syscalls_skipped.load(std::memory_order_relaxed);
}

uint16_t write_watch_chunk_index_if_single(uintptr_t addr, uint64_t size) {
    if (!size || !write_watch_enabled() || size - 1 > UINTPTR_MAX - addr) return UINT16_MAX;
    const uintptr_t first_chunk = addr >> kWwChunkShift;
    const uintptr_t last_chunk = (addr + size - 1) >> kWwChunkShift;
    if (first_chunk != last_chunk) return UINT16_MAX;
    uint16_t idx = UINT16_MAX;
    if (ww_chunk_lookup_lockfree(first_chunk << kWwChunkShift, &idx) != 1) return UINT16_MAX;
    return idx;
}

bool write_watch_chunk_fast_clean(uint16_t chunk_idx, uint32_t since_epoch, uint32_t cur_ep) {
    if (chunk_idx >= g_ww_chunk_count.load(std::memory_order_relaxed)) return false;
    WwChunk& c = g_ww_chunks[chunk_idx];
    if (c.blacklisted.load(std::memory_order_relaxed)) return false;
    if (c.last_drained_epoch.load(std::memory_order_relaxed) != cur_ep) return false;
    if (c.last_active_epoch.load(std::memory_order_relaxed) != cur_ep)
        c.last_active_epoch.store(cur_ep, std::memory_order_relaxed);
    if (since_epoch < c.min_valid_epoch.load(std::memory_order_relaxed)) return false;
    return c.last_dirty_epoch.load(std::memory_order_relaxed) < since_epoch;
}

bool write_watch_chunk_is_drained(uint16_t chunk_idx, uint32_t since_epoch, uint32_t cur_ep) {
    if (chunk_idx >= g_ww_chunk_count.load(std::memory_order_relaxed)) return false;
    WwChunk& c = g_ww_chunks[chunk_idx];
    if (c.blacklisted.load(std::memory_order_relaxed)) return false;
    if (c.last_drained_epoch.load(std::memory_order_relaxed) != cur_ep) return false;
    if (c.last_active_epoch.load(std::memory_order_relaxed) != cur_ep)
        c.last_active_epoch.store(cur_ep, std::memory_order_relaxed);
    return since_epoch >= c.min_valid_epoch.load(std::memory_order_relaxed);
}

bool write_watch_range_drained(uintptr_t addr, uint64_t size, uint32_t since_epoch, uint32_t cur_ep) {
    if (!size || !write_watch_enabled() || size - 1 > UINTPTR_MAX - addr) return false;
    const uintptr_t first_chunk = addr >> kWwChunkShift;
    const uintptr_t last_chunk = (addr + size - 1) >> kWwChunkShift;
    for (uintptr_t c = first_chunk;; ++c) {
        uint16_t idx = UINT16_MAX;
        if (ww_chunk_lookup_lockfree(c << kWwChunkShift, &idx) != 1) return false;
        if (!write_watch_chunk_is_drained(idx, since_epoch, cur_ep)) return false;
        if (c == last_chunk) break;
    }
    return true;
}

void write_watch_mark_chunk_dirty(uintptr_t addr, uint64_t size, uint32_t epoch) {
    if (!size || !write_watch_enabled() || size - 1 > UINTPTR_MAX - addr) return;
    const uintptr_t end = addr + size;
    const uint32_t tw_n = g_tex_watch_count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < tw_n; ++i) {
        TexWatch& w = g_tex_watches[i];
        if (addr < w.end && end > w.base) {
            w.dirty.store(true, std::memory_order_release);
        }
    }
    const uintptr_t first_chunk = addr >> kWwChunkShift;
    const uintptr_t last_chunk = (end - 1) >> kWwChunkShift;
    for (uintptr_t c = first_chunk;; ++c) {
        uint16_t idx = UINT16_MAX;
        if (ww_chunk_lookup_lockfree(c << kWwChunkShift, &idx) != 0 && idx < kMaxWwChunks) {
            auto& d = g_ww_chunks[idx].last_dirty_epoch;
            if (d.load(std::memory_order_relaxed) < epoch)
                d.store(epoch, std::memory_order_relaxed);
        }
        if (c == last_chunk) break;
    }
}

bool write_watch_chunk_blacklisted(uintptr_t addr, uint64_t size) {
    if (!size || !write_watch_enabled()) return false;
    if (size - 1 > UINTPTR_MAX - addr) return true;
    const uintptr_t end = addr + size;
    const uintptr_t first_chunk = addr >> kWwChunkShift;
    const uintptr_t last_chunk = (end - 1) >> kWwChunkShift;
    for (uintptr_t c = first_chunk;; ++c) {
        if (ww_chunk_state_lockfree(c << kWwChunkShift) == 2) return true;
        if (c == last_chunk) break;
    }
    return false;
}

bool write_watch_track_range(uintptr_t addr, uint64_t size, uint32_t cur_ep) {
    if (!size || !write_watch_enabled()) return false;
    if (size - 1 > UINTPTR_MAX - addr) return false;
    const uintptr_t end = addr + size;
    WwRegion region{};
    bool found = false;
    const uint32_t n = g_ww_region_count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < n; ++i) {
        const WwRegion& r = g_ww_regions[i];
        if (addr >= r.base && end <= r.base + r.size) {
            region = r;
            found = true;
            break;
        }
    }
    if (!found) return false;

    // Fast reject if any covering chunk is already blacklisted as a hot scratch pool.
    const uintptr_t region_end = region.base + region.size;
    const uintptr_t first_chunk = addr >> kWwChunkShift;
    const uintptr_t last_chunk = (end - 1) >> kWwChunkShift;
    for (uintptr_t c = first_chunk;; ++c) {
        if (ww_chunk_state_lockfree(c << kWwChunkShift) == 2) return false;
        if (c == last_chunk) break;
    }

    for (uintptr_t c = first_chunk;; ++c) {
        const uintptr_t chunk_base_aligned = c << kWwChunkShift;
        uint16_t existing_idx = UINT16_MAX;
        const uint8_t state = ww_chunk_lookup_lockfree(chunk_base_aligned, &existing_idx);
        if (state == 2) return false;
        if (state == 1 && existing_idx < kMaxWwChunks) {
            WwChunk& existing = g_ww_chunks[existing_idx];
            if (existing.last_drained_epoch.load(std::memory_order_relaxed) != cur_ep) {
                std::lock_guard<std::mutex> lk(g_ww_chunk_mu);
                if (existing.blacklisted.load(std::memory_order_relaxed)) return false;
                if (existing.last_drained_epoch.load(std::memory_order_relaxed) != cur_ep) {
                    if (ResetWriteWatch(reinterpret_cast<void*>(existing.base), existing.size) != 0)
                        return false;
                    existing.last_dirty_epoch.store(cur_ep, std::memory_order_relaxed);
                    existing.min_valid_epoch.store(cur_ep + 1, std::memory_order_relaxed);
                    existing.last_drained_epoch.store(cur_ep, std::memory_order_relaxed);
                }
            }
            if (existing.last_active_epoch.load(std::memory_order_relaxed) != cur_ep)
                existing.last_active_epoch.store(cur_ep, std::memory_order_relaxed);
        } else if (state == 0) {
            std::lock_guard<std::mutex> lk(g_ww_chunk_mu);
            const uint8_t state2 = ww_chunk_lookup_lockfree(chunk_base_aligned, &existing_idx);
            if (state2 == 2) return false;
            if (state2 == 0) {
                const uint32_t count = g_ww_chunk_count.load(std::memory_order_relaxed);
                if (count >= kMaxWwChunks) return false;
                const uintptr_t cb = std::max(chunk_base_aligned, region.base);
                const uintptr_t chunk_end_aligned =
                    (chunk_base_aligned > UINTPTR_MAX - kWwChunkSize) ? region_end
                                                                      : (chunk_base_aligned + kWwChunkSize);
                const uintptr_t ce = std::min(chunk_end_aligned, region_end);
                if (ce > cb) {
                    const size_t cs = size_t(ce - cb);
                    if (ResetWriteWatch(reinterpret_cast<void*>(cb), cs) != 0) return false;
                    const uint32_t slot = ww_chunk_hash(c);
                    for (uint32_t i = 0; i < kWwChunkKeySlots; ++i) {
                        const uint32_t idx = (slot + i) & kWwChunkKeyMask;
                        auto& key_slot = g_ww_chunk_keys[idx];
                        if (key_slot.load(std::memory_order_relaxed) == 0) {
                            WwChunk& dst = g_ww_chunks[count];
                            dst.base = cb;
                            dst.size = cs;
                            dst.key_slot = idx;
                            dst.hot_strikes = 0;
                            dst.blacklisted.store(false, std::memory_order_relaxed);
                            dst.last_dirty_epoch.store(cur_ep, std::memory_order_relaxed);
                            dst.last_drained_epoch.store(cur_ep, std::memory_order_relaxed);
                            dst.last_active_epoch.store(cur_ep, std::memory_order_relaxed);
                            dst.min_valid_epoch.store(cur_ep + 1, std::memory_order_relaxed);
                            g_ww_chunk_key_indices[idx] = uint16_t(count);
                            g_ww_chunk_count.store(count + 1, std::memory_order_release);
                            key_slot.store(chunk_base_aligned | kWwChunkKeyPresent, std::memory_order_release);
                            break;
                        }
                    }
                }
            }
        }
        if (c == last_chunk) break;
    }
    return true;
}

bool write_watch_texture_clean(uintptr_t addr, uint64_t size, uint32_t cur_ep, uint64_t frame) {
    if (!size || !write_watch_enabled() || size - 1 > UINTPTR_MAX - addr) return false;
    const uintptr_t end = addr + size;
    const uint32_t tw_n = g_tex_watch_count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < tw_n; ++i) {
        TexWatch& w = g_tex_watches[i];
        if (w.base == addr && w.end == end) {
            if (w.checked_frame == frame) {
                g_tex_watch_clean_hits.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
            if (!w.dirty.load(std::memory_order_acquire)) {
                w.checked_frame = frame;
                g_tex_watch_clean_hits.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
            w.dirty.store(false, std::memory_order_release);
            w.checked_frame = UINT64_MAX;
            g_tex_watch_dirty_misses.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
    }
    if (tw_n >= kMaxTexWatches) return false;
    // Find covering MEM_WRITE_WATCH region.
    WwRegion region{};
    bool found = false;
    const uint32_t rn = g_ww_region_count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < rn; ++i) {
        const WwRegion& r = g_ww_regions[i];
        if (addr >= r.base && end <= r.base + r.size) {
            region = r;
            found = true;
            break;
        }
    }
    if (!found) return false;

    const uintptr_t region_end = region.base + region.size;
    const uintptr_t first_chunk = addr >> kWwChunkShift;
    const uintptr_t last_chunk = (end - 1) >> kWwChunkShift;
    {
        std::lock_guard<std::mutex> lk(g_ww_chunk_mu);
        for (uintptr_t c = first_chunk;; ++c) {
            const uintptr_t chunk_base_aligned = c << kWwChunkShift;
            uint16_t idx = UINT16_MAX;
            const uint8_t state = ww_chunk_lookup_lockfree(chunk_base_aligned, &idx);
            if (state == 1 && idx < kMaxWwChunks) {
                WwChunk& existing = g_ww_chunks[idx];
                existing.tex_watched.store(true, std::memory_order_release);
                existing.last_active_epoch.store(cur_ep, std::memory_order_relaxed);
            } else if (state == 2 && idx < kMaxWwChunks) {
                WwChunk& existing = g_ww_chunks[idx];
                if (!existing.tex_watched.load(std::memory_order_relaxed)) {
                    if (ResetWriteWatch(reinterpret_cast<void*>(existing.base), existing.size) != 0) return false;
                    existing.tex_watched.store(true, std::memory_order_release);
                }
            } else if (state == 0) {
                const uint32_t count = g_ww_chunk_count.load(std::memory_order_relaxed);
                if (count >= kMaxWwChunks) return false;
                const uintptr_t cb = std::max(chunk_base_aligned, region.base);
                const uintptr_t chunk_end_aligned =
                    (chunk_base_aligned > UINTPTR_MAX - kWwChunkSize) ? region_end
                                                                      : (chunk_base_aligned + kWwChunkSize);
                const uintptr_t ce = std::min(chunk_end_aligned, region_end);
                if (ce > cb) {
                    const size_t cs = size_t(ce - cb);
                    if (ResetWriteWatch(reinterpret_cast<void*>(cb), cs) != 0) return false;
                    const uint32_t slot = ww_chunk_hash(c);
                    for (uint32_t i = 0; i < kWwChunkKeySlots; ++i) {
                        const uint32_t pos = (slot + i) & kWwChunkKeyMask;
                        auto& key_slot = g_ww_chunk_keys[pos];
                        if (key_slot.load(std::memory_order_relaxed) == 0) {
                            WwChunk& dst = g_ww_chunks[count];
                            dst.base = cb;
                            dst.size = cs;
                            dst.key_slot = pos;
                            dst.hot_strikes = 0;
                            dst.blacklisted.store(false, std::memory_order_relaxed);
                            dst.tex_watched.store(true, std::memory_order_release);
                            dst.last_dirty_epoch.store(cur_ep, std::memory_order_relaxed);
                            dst.last_drained_epoch.store(cur_ep, std::memory_order_relaxed);
                            dst.last_active_epoch.store(cur_ep, std::memory_order_relaxed);
                            dst.min_valid_epoch.store(cur_ep + 1, std::memory_order_relaxed);
                            g_ww_chunk_key_indices[pos] = uint16_t(count);
                            g_ww_chunk_count.store(count + 1, std::memory_order_release);
                            key_slot.store(chunk_base_aligned | kWwChunkKeyPresent, std::memory_order_release);
                            break;
                        }
                    }
                }
            }
            if (c == last_chunk) break;
        }
        const uint32_t cur_tw = g_tex_watch_count.load(std::memory_order_relaxed);
        if (cur_tw < kMaxTexWatches) {
            TexWatch& dst = g_tex_watches[cur_tw];
            dst.base = addr;
            dst.end = end;
            dst.dirty.store(false, std::memory_order_release);
            dst.checked_frame = UINT64_MAX;
            g_tex_watch_count.store(cur_tw + 1, std::memory_order_release);
        }
    }
    return false;  // initial registration: let caller run baseline content hash once
}

void write_watch_tex_stats(uint32_t* count, uint64_t* clean_hits, uint64_t* dirty_misses) {
    if (count) *count = g_tex_watch_count.load(std::memory_order_relaxed);
    if (clean_hits) *clean_hits = g_tex_watch_clean_hits.load(std::memory_order_relaxed);
    if (dirty_misses) *dirty_misses = g_tex_watch_dirty_misses.load(std::memory_order_relaxed);
}

void write_watch_drain_epoch(uint32_t cur_ep, void (*on_dirty_page)(uintptr_t page_addr, void* ctx), void* ctx) {
    if (!write_watch_enabled() || !on_dirty_page) return;
    const uint32_t n = g_ww_chunk_count.load(std::memory_order_acquire);
    if (!n) return;
    const uint32_t tw_n = g_tex_watch_count.load(std::memory_order_acquire);
    void* addrs[512];  // 2 MiB chunk has at most 512 4 KiB pages
    for (uint32_t i = 0; i < n; ++i) {
        WwChunk& c = g_ww_chunks[i];
        const bool blk = c.blacklisted.load(std::memory_order_relaxed);
        const bool tw = c.tex_watched.load(std::memory_order_relaxed);
        if (blk && !tw) continue;
        const uint32_t active_ep = c.last_active_epoch.load(std::memory_order_relaxed);
        if (!tw && cur_ep > active_ep + 8) {
            g_ww_syscalls_skipped.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        ULONG_PTR count = 512;
        DWORD granularity = 0;
        const UINT ret = GetWriteWatch(WRITE_WATCH_FLAG_RESET,
                                       reinterpret_cast<void*>(c.base), c.size,
                                       addrs, &count, &granularity);
        if (ret != 0) continue;
        if (!blk) {
            if (count >= 16) {
                if (++c.hot_strikes >= 4) {
                    c.blacklisted.store(true, std::memory_order_release);
                    g_ww_chunk_keys[c.key_slot].fetch_or(kWwChunkKeyBlacklisted, std::memory_order_release);
                    g_ww_blacklisted_chunks.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                c.hot_strikes = 0;
            }
            if (count > 0) {
                if (c.last_dirty_epoch.load(std::memory_order_relaxed) < cur_ep)
                    c.last_dirty_epoch.store(cur_ep, std::memory_order_relaxed);
                for (ULONG_PTR k = 0; k < count; ++k) {
                    on_dirty_page(reinterpret_cast<uintptr_t>(addrs[k]), ctx);
                }
            }
            c.last_drained_epoch.store(cur_ep, std::memory_order_relaxed);
        }
        if (count > 0 && tw && tw_n > 0) {
            const uintptr_t c_end = c.base + c.size;
            for (uint32_t wi = 0; wi < tw_n; ++wi) {
                TexWatch& w = g_tex_watches[wi];
                if (c.base >= w.end || c_end <= w.base) continue;
                if (w.dirty.load(std::memory_order_relaxed)) continue;
                for (ULONG_PTR k = 0; k < count; ++k) {
                    const uintptr_t pg = reinterpret_cast<uintptr_t>(addrs[k]);
                    if (pg >= w.base && pg < w.end) {
                        w.dirty.store(true, std::memory_order_release);
                        break;
                    }
                }
            }
        }
    }
}

bool reserve(uint64_t addr, uint64_t size) {
    void* p = nullptr;
    if (write_watch_enabled()) {
        p = VirtualAlloc(reinterpret_cast<void*>(addr), size, MEM_RESERVE | MEM_WRITE_WATCH, PAGE_NOACCESS);
        if (p) {
            register_ww_region(p, size);
            return true;
        }
    }
    p = VirtualAlloc(reinterpret_cast<void*>(addr), size, MEM_RESERVE, PAGE_NOACCESS);
    if (!p) {
        nx::log("win: reserve %llx..%llx (%llu MB) failed: error %lu", (unsigned long long)addr,
                (unsigned long long)(addr + size), (unsigned long long)(size >> 20), GetLastError());
        return false;
    }
    return true;
}

bool commit(uint64_t addr, uint64_t size) {
    uint64_t a = addr & ~0xFFFull, e = (addr + size + 0xFFF) & ~0xFFFull;
    void* p = VirtualAlloc(reinterpret_cast<void*>(a), e - a, MEM_COMMIT, PAGE_READWRITE);
    if (!p) {
        // "Make [addr, addr+size) read/write" must work even when nothing is reserved there yet -- the loader
        // commits module memory without a preceding reserve (platform_linux.cpp's comment), and MEM_COMMIT alone
        // then fails with ERROR_INVALID_ADDRESS (487). Reserve and commit in one step, as MAP_FIXED does there.
        DWORD first = GetLastError();
        if (write_watch_enabled()) {
            p = VirtualAlloc(reinterpret_cast<void*>(a), e - a, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE);
            if (p) {
                register_ww_region(p, e - a);
                return true;
            }
        }
        p = VirtualAlloc(reinterpret_cast<void*>(a), e - a, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (p) return true;
        MEMORYSTATUSEX ms{sizeof(ms)};
        GlobalMemoryStatusEx(&ms);
        nx::log("win: commit %llx..%llx (%llu MB) failed: commit error %lu, reserve+commit error %lu (headroom %llu MB of %llu MB)",
                (unsigned long long)a, (unsigned long long)e, (unsigned long long)((e - a) >> 20), (unsigned long)first,
                GetLastError(), (unsigned long long)(ms.ullAvailPageFile >> 20),
                (unsigned long long)(ms.ullTotalPageFile >> 20));
        return false;
    }
    return true;
}

void decommit(uint64_t addr, uint64_t size) { VirtualFree(reinterpret_cast<void*>(addr), size, MEM_DECOMMIT); }

// ---- threads and time -----------------------------------------------------------------------------------------

struct ThreadStart {
    ThreadFn fn;
    void* arg;
};

static DWORD WINAPI thread_entry(void* p) {
    ThreadStart s = *static_cast<ThreadStart*>(p);
    delete static_cast<ThreadStart*>(p);
    s.fn(s.arg);
    return 0;
}

void start_thread(ThreadFn fn, void* arg, size_t stack_size) {
    CreateThread(nullptr, stack_size, thread_entry, new ThreadStart{fn, arg}, STACK_SIZE_PARAM_IS_A_RESERVATION,
                 nullptr);
}

void exit_thread() { ExitThread(0); }
void exit_process(int code) { nx::discord_presence::stop(); ExitProcess(UINT(code)); }
void sleep_ns(int64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }
void yield() { SwitchToThread(); }
void set_thread_name(const char* name) {
    // A debugger (and crash reports) then tell the runtime's own threads from the game's: SetThreadDescription is
    // GetProcAddress'd (it does not exist before Windows 10 1607, where this is a no-op).
    using SetDesc = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static SetDesc set_desc = [] {
        return reinterpret_cast<SetDesc>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription")));
    }();
    if (!set_desc || !name) return;
    wchar_t wide[64];
    int n = MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 64);
    if (n > 0) set_desc(GetCurrentThread(), wide);
}

float default_render_scale() { return 1.0f; }
void release_window(void*) {}
uint64_t window_generation() { return 1; }
void audio_pause(bool) {}

std::string setting(const std::string& key) {
    std::string env = "NX_";
    for (char ch : key) env += char(std::toupper(static_cast<unsigned char>(ch)));
    const char* v = std::getenv(env.c_str());
    return v ? v : "";
}
int64_t current_thread_id() { return int64_t(GetCurrentThreadId()); }
// profile() lives in profile_win.cpp (PATCH-HOST-PROFILE).

// PATCH-CPU-ACCOUNTING: kernel + user time of every thread in the process. GetProcessTimes is exact (100 ns units),
// so a caller comparing it over a wall-clock interval measures how many cores the process really used.
bool process_cpu_100ns(uint64_t& out) {
    FILETIME c, e, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u)) return false;
    out = (uint64_t(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (uint64_t(u.dwHighDateTime) << 32 | u.dwLowDateTime);
    return true;
}

uint64_t monotonic_ns() {
    static const LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return uint64_t(double(t.QuadPart) * 1e9 / double(f.QuadPart));
}

// ---- files and output -----------------------------------------------------------------------------------------

FILE* fopen_utf8(const std::string& path, const char* mode) {
    std::wstring wp = std::filesystem::u8path(path).wstring();
    std::wstring wm(mode, mode + std::strlen(mode));
    return _wfopen(wp.c_str(), wm.c_str());
}
int64_t ftell64(FILE* f) { return _ftelli64(f); }
int fseek64(FILE* f, int64_t off, int origin) { return _fseeki64(f, off, origin); }
uint64_t read_at(FILE* f, int64_t off, void* buf, uint64_t size) {
    if (!f || off < 0 || (!buf && size)) return 0;
    _lock_file(f);  // seek + read as one step for this FILE
    if (_fseeki64_nolock(f, off, SEEK_SET) != 0) {
        _unlock_file(f);
        return 0;
    }
    uint64_t n = _fread_nolock(buf, 1, size, f);
    _unlock_file(f);
    return n;
}

std::atomic<uint64_t> g_log_pos{0};  // bytes log_line has written (log_pos, platform.h)

bool make_dirs(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(path), ec);
    return !ec;
}

void log_line(const char* line) {  // atomic per line: the game's threads and the replay threads share stderr
    static std::mutex m;
    // PATCH-LOG-BURST / PATCH-LOG-SLOW: a thread spending whole cores inside ZwWriteFile is not a guest spin. Count
    // lines per second (a flooded log hides the guest's own progress) and time the write itself: a single fprintf +
    // fflush taking tens of milliseconds names stderr as the slow part. NX_LOG_BURST=1.
    static const bool burst = std::getenv("NX_LOG_BURST") != nullptr;
    static std::atomic<uint64_t> n{0};
    static std::atomic<uint64_t> last_report{0}, last_count{0};
    uint64_t seen = ++n;
    if (burst) {
        uint64_t now0 = plat::monotonic_ns();
        uint64_t prev = last_report.load();
        if (now0 - prev >= 1'000'000'000ull && last_report.compare_exchange_strong(prev, now0)) {
            uint64_t before = last_count.exchange(seen);
            if (seen - before > 200) std::fprintf(stderr, "log: %llu lines in the last second\n",
                                                   (unsigned long long)(seen - before));
        }
    }
    const uint64_t t0 = plat::monotonic_ns();
    {
        std::lock_guard lk(m);
        std::fprintf(stderr, "%s\n", line);
        static uint32_t s_log_n = 0;
        const bool urgent = line && (std::strstr(line, "FATAL") || std::strstr(line, "CRASH") ||
                                     std::strstr(line, "ERROR") || std::strstr(line, "ShowError") ||
                                     std::strstr(line, "TIME UP"));
        if ((++s_log_n & 63u) == 0u || urgent) {
            std::fflush(stderr);
        }
        g_log_pos += std::strlen(line) + 1;
    }
    const uint64_t dt = plat::monotonic_ns() - t0;
    if (dt > 200'000'000ull)
        std::fprintf(stderr, "log: one line took %.1f ms to write\n", double(dt) / 1e6);
}

uint64_t log_pos() { return g_log_pos.load(); }

std::string data_root() {
    const char* r = std::getenv("NX_DATA_ROOT");
    return r ? r : nx::game::kInfo.pc_data_root;
}

// ---- window ---------------------------------------------------------------------------------------------------

static std::wstring widen(const char* s) { return std::wstring(s, s + std::strlen(s)); }  // ASCII titles
// The game renders its swapchain at the render resolution; the window can be any size (the compositor scales).

static constexpr DWORD kWindowed = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_placement{sizeof(WINDOWPLACEMENT)};

static void toggle_fullscreen(HWND h) {
    if (!g_fullscreen) {
        MONITORINFO mi{sizeof mi};
        GetWindowPlacement(h, &g_placement);
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowLongW(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongW(h, GWL_STYLE, kWindowed);
        SetWindowPlacement(h, &g_placement);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    g_fullscreen = !g_fullscreen;
}

// ---- FPS overlay ----------------------------------------------------------------------------------------------
// A small owned, click-through window is composed above the Vulkan surface. Only
// the window thread draws text, at 4 Hz; the render thread updates a few counters.
struct FpsCounters {
    std::atomic<uint64_t> frames{0}, last_ns{0}, peak_ns{0};
    void presented(uint64_t now) {
        const uint64_t previous = last_ns.exchange(now, std::memory_order_relaxed);
        if (previous && now >= previous) {
            const uint64_t gap = now - previous;
            uint64_t peak = peak_ns.load(std::memory_order_relaxed);
            while (peak < gap && !peak_ns.compare_exchange_weak(peak, gap, std::memory_order_relaxed)) {}
        }
        frames.fetch_add(1, std::memory_order_release);
    }
};
static FpsCounters g_fps_counters;
void fps_presented(uint64_t now) { g_fps_counters.presented(now); nx::discord_presence::presented(); }

static constexpr UINT_PTR kFpsTimer = 0x535032;
static HWND g_fps_window = nullptr;
static HFONT g_fps_font = nullptr;
static UINT g_fps_dpi = 0;
static bool g_fps_enabled = true;
static wchar_t g_fps_text[1024] = L"FPS: -- | -- ms";
static bool g_versus_recon_visible = false;

static void fps_overlay_position() {
    if (!g_fps_window) return;
    if (!g_fps_enabled || !g_window || !IsWindowVisible(g_window) || IsIconic(g_window) ||
        GetForegroundWindow() != g_window) {
        ShowWindow(g_fps_window, SW_HIDE);
        return;
    }
    const UINT dpi = std::max<UINT>(96, GetDpiForWindow(g_window));
    if (dpi != g_fps_dpi) {
        if (g_fps_font) DeleteObject(g_fps_font);
        g_fps_font = CreateFontW(-MulDiv(16, dpi, 96), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_MODERN, L"Consolas");
        g_fps_dpi = dpi;
    }
    POINT point{MulDiv(8, dpi, 96), MulDiv(8, dpi, 96)};
    ClientToScreen(g_window, &point);
    SetWindowPos(g_fps_window, HWND_TOP, point.x, point.y,
                 MulDiv(g_versus_recon_visible ? 360 : 300, dpi, 96),
                 MulDiv(g_versus_recon_visible ? 58 : 36, dpi, 96),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void fps_overlay_tick() {
    static uint64_t previous_ns = 0, previous_frames = 0;
    const uint64_t now = monotonic_ns();
    const uint64_t frames = g_fps_counters.frames.load(std::memory_order_acquire);
    const uint64_t last = g_fps_counters.last_ns.load(std::memory_order_relaxed);
    uint64_t peak = g_fps_counters.peak_ns.exchange(0, std::memory_order_relaxed);
    if (last && now >= last) peak = std::max(peak, now - last); // A stall is visible before the next present.
    if (!previous_ns) std::wcscpy(g_fps_text, L"FPS: -- | -- ms");
    if (previous_ns && now > previous_ns) {
        const uint64_t count = frames - previous_frames;
        const double fps = double(count) * 1e9 / double(now - previous_ns);
        if (count) {
            const char* fg_env = std::getenv("NX_FRAME_GEN");
            const bool fg_on = fg_env && fg_env[0] == '1';
            std::swprintf(g_fps_text, std::size(g_fps_text),
                          fg_on ? L"%.1f FPS (FSR3 FG) | %.1f ms" : L"%.1f FPS | %.1f ms",
                          fps, double(now - previous_ns) / double(count) / 1e6);
        } else
            std::swprintf(g_fps_text, std::size(g_fps_text),
                          L"0.0 FPS | stalled %.0f ms", double(peak) / 1e6);
    }
    char vr_line[320]{};
    g_versus_recon_visible = nx::versus_recon_hud_line(vr_line, std::size(vr_line));
    if (g_versus_recon_visible) {
        const size_t used = std::wcslen(g_fps_text);
        std::swprintf(g_fps_text + used, std::size(g_fps_text) - used, L"\n%hs", vr_line);
    }
    previous_ns = now, previous_frames = frames;
    fps_overlay_position();
    if (g_fps_window && IsWindowVisible(g_fps_window)) InvalidateRect(g_fps_window, nullptr, FALSE);
}

static LRESULT CALLBACK fps_overlay_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(h, &paint);
            RECT rect{}; GetClientRect(h, &rect);
            FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(225, 255, 225));
            HGDIOBJ previous = g_fps_font ? SelectObject(dc, g_fps_font) : nullptr;
            const int padding = MulDiv(7, g_fps_dpi ? g_fps_dpi : 96, 96);
            rect.left += padding, rect.top += padding;
            DrawTextW(dc, g_fps_text, -1, &rect, DT_LEFT | DT_NOPREFIX);
            if (previous) SelectObject(dc, previous);
            EndPaint(h, &paint);
            return 0;
        }
    }
    return DefWindowProcW(h, msg, w, l);
}

static void fps_overlay_create(HWND owner) {
    if (headless()) return;
    const char* env = std::getenv("NX_FPS_OVERLAY");
    g_fps_enabled = !(env && env[0] == '0');
    WNDCLASSW wc{};
    wc.lpfnWndProc = fps_overlay_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Sp2RecompFpsOverlay";
    RegisterClassW(&wc);
    g_fps_window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                  wc.lpszClassName, L"Performance", WS_POPUP, 0, 0, 480, 130,
                                  owner, nullptr, wc.hInstance, nullptr);
    if (!g_fps_window) return;
    SetLayeredWindowAttributes(g_fps_window, 0, 225, LWA_ALPHA);
    SetTimer(owner, kFpsTimer, 250, nullptr);
    fps_overlay_tick();
}

// ---- mouse look -------------------------------------------------------------------------------------------------
// Mouse aim captures automatically while focused, outside the settings panel.
// NX_MOUSE_GYRO=0 retains the former right-stick mapping and native Pro gyro.
std::atomic<bool> g_mouse_capture{false};
MouseAutoCapture g_mouse_auto; // window thread only
MouseCursorClip g_mouse_clip;
std::atomic<int32_t> g_mouse_dx{0}, g_mouse_dy{0};
POINT g_mouse_last{};
bool g_mouse_have_last = false;
static bool g_raw_input_ok = false;

static bool mouse_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_MOUSE");
        return !(e && e[0] == '0');
    }();
    return on;
}

static double mouse_sens() {
    static const double s = [] {
        const char* e = std::getenv("NX_MOUSE_SENS");
        return e && *e ? std::atof(e) : 1.0;
    }();
    return s;
}

static bool mouse_gyro_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_MOUSE_GYRO");
        return e ? std::atoi(e)!=0 : std::strcmp(nx::game::kInfo.id,"sp2")==0;
    }();
    return mouse_on() && on;
}
static double& mouse_gyro_sens() {
    static double value = [] {
        const char* e=std::getenv("NX_MOUSE_GYRO_SENS");
        double v=e ? std::atof(e) : 0.09; // degrees per pixel (exact 1/4000 rev/count)
        return std::isfinite(v) && v>0 && v<=10 ? v : 0.09;
    }();
    return value;
}
static std::mutex g_mouse_motion_mutex;
static MouseGyro g_mouse_motion;
static void mouse_motion(int32_t dx, int32_t dy) {
    if (!mouse_gyro_on()) return;
    std::lock_guard lock(g_mouse_motion_mutex);
    g_mouse_motion.move(dx,dy,mouse_gyro_sens(),monotonic_ns());
}
bool read_mouse_gyro(unsigned sensor, MouseGyroSample& sample) {
    if(nx::display::settings().panel_open.load())return false;
    if(!g_window || GetForegroundWindow()!=g_window)return false; // PATCH-GYRO-STREAM-CONTINUITY
    if ((!mouse_gyro_on() || !g_mouse_capture.load()) && g_window && GetForegroundWindow()==g_window &&
        switch_pro_motion_selected()) return read_switch_pro_motion(sensor,&sample,1)>0; // PATCH-GYRO-STREAM-CONTINUITY
    if (!mouse_gyro_on()) return false;
    std::lock_guard lock(g_mouse_motion_mutex);
    sample=g_mouse_motion.sample(sensor,monotonic_ns());
    return true;
}

unsigned read_mouse_gyro_states(unsigned sensor,MouseGyroSample* samples,unsigned capacity) {
    if(nx::display::settings().panel_open.load())return 0;
    if(!g_window || GetForegroundWindow()!=g_window)return 0; // PATCH-GYRO-STREAM-CONTINUITY
    if ((!mouse_gyro_on() || !g_mouse_capture.load()) && g_window && GetForegroundWindow()==g_window &&
        switch_pro_motion_selected()) return read_switch_pro_motion(sensor,samples,capacity); // PATCH-GYRO-STREAM-CONTINUITY
    if (!mouse_gyro_on()) return 0;
    std::lock_guard lock(g_mouse_motion_mutex);
    return g_mouse_motion.samples(sensor,monotonic_ns(),samples,capacity);
}

// Re-centre the cursor so it cannot reach the screen edge and stop generating movement.
static void mouse_recenter(HWND w) {
    RECT r{};
    GetClientRect(w, &r);
    POINT c{(r.right - r.left) / 2, (r.bottom - r.top) / 2};
    ClientToScreen(w, &c);
    SetCursorPos(c.x, c.y);
    g_mouse_last = c;
    g_mouse_have_last = true;
}

static void mouse_set_capture(bool on) {
    if (on && !g_mouse_clip.update(g_window)) on = false;
    if (!on) g_mouse_clip.release();
    if (g_mouse_capture.exchange(on) == on) return;
    g_mouse_dx=0; g_mouse_dy=0;
    {
        std::lock_guard lock(g_mouse_motion_mutex);
        g_mouse_motion.capture(on,monotonic_ns());
    }
    if (on) {
        ShowCursor(FALSE);
        g_mouse_have_last = false;
        if (!g_raw_input_ok && g_window) mouse_recenter(g_window);
    } else {
        ShowCursor(TRUE);
    }
}

static void mouse_refresh_capture() {
    const bool foreground=g_window&&GetForegroundWindow()==g_window;
    const bool panel=nx::display::settings().panel_open.load();
    mouse_set_capture(g_mouse_auto.wanted(mouse_on(),foreground,g_window&&IsIconic(g_window),panel));
    set_switch_pro_focus(g_mouse_auto.focused&&!g_mouse_auto.closing&&foreground&&!panel&&(!g_mouse_capture.load()||!mouse_gyro_on()));
}

static HWND g_settings_window=nullptr;
static unsigned g_settings_row=0;
static void settings_panel_position(){
    if(!g_settings_window)return;
    if(!nx::display::settings().panel_open.load()||!g_window||IsIconic(g_window)||GetForegroundWindow()!=g_window){ShowWindow(g_settings_window,SW_HIDE);return;}
    RECT client{};GetClientRect(g_window,&client);
    const UINT dpi=std::max<UINT>(96,GetDpiForWindow(g_window));
    const int width=MulDiv(540,dpi,96),height=MulDiv(360,dpi,96);
    POINT origin{std::max(0L,(client.right-width)/2),std::max(0L,(client.bottom-height)/2)};
    ClientToScreen(g_window,&origin);
    SetWindowPos(g_settings_window,HWND_TOP,origin.x,origin.y,width,height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    InvalidateRect(g_settings_window,nullptr,FALSE);
}
static void settings_panel_close(){
    nx::display::settings().panel_open.store(false);
    if(g_settings_window)ShowWindow(g_settings_window,SW_HIDE);
    mouse_refresh_capture();
}
static void settings_panel_action(int direction){
    auto& state=nx::display::settings();
    switch(g_settings_row){
        case 0:state.fsr.store(!state.fsr.load());log("display panel: FSR request %s",state.fsr.load()?"on":"off");break;
        case 1:state.adjust_sharpness(direction);break;
        case 2:g_fps_enabled=!g_fps_enabled;fps_overlay_tick();break;
        case 3:toggle_fullscreen(g_window);break;
    }
    settings_panel_position();
}
static LRESULT CALLBACK settings_panel_proc(HWND h,UINT msg,WPARAM w,LPARAM l){
    if(msg==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
    if(msg==WM_ERASEBKGND)return 1;
    if(msg==WM_LBUTTONDOWN){
        const UINT dpi=std::max<UINT>(96,GetDpiForWindow(g_window));
        const int y=MulDiv(int(short(HIWORD(l))),96,dpi);
        if(y>=76&&y<220){g_settings_row=unsigned((y-76)/36);settings_panel_action(1);}
        return 0;
    }
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);RECT all{};GetClientRect(h,&all);
        HBRUSH background=CreateSolidBrush(RGB(18,22,29));FillRect(dc,&all,background);DeleteObject(background);
        const UINT dpi=std::max<UINT>(96,GetDpiForWindow(g_window));
        HFONT font=CreateFontW(-MulDiv(16,dpi,96),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
        HGDIOBJ old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(230,240,245));
        auto line=[&](int y,const wchar_t* value){RECT r{MulDiv(20,dpi,96),MulDiv(y,dpi,96),all.right-MulDiv(16,dpi,96),all.bottom};DrawTextW(dc,value,-1,&r,DT_LEFT|DT_NOPREFIX|DT_SINGLELINE);};
        line(14,L"Display settings — current session");
        line(42,L"Up/Down: select   Left/Right: change   Esc: close");
        RECT selected{MulDiv(12,dpi,96),MulDiv(76+int(g_settings_row)*36,dpi,96),all.right-MulDiv(12,dpi,96),MulDiv(110+int(g_settings_row)*36,dpi,96)};
        HBRUSH highlight=CreateSolidBrush(RGB(25,65,73));FillRect(dc,&selected,highlight);DeleteObject(highlight);
        auto& state=nx::display::settings();wchar_t text[160];
        line(82,state.fsr.load()?L"FSR 1: On (active only when upscaling)":L"FSR 1: Off");
        std::swprintf(text,std::size(text),L"Sharpening: %.1f stops (0 strongest, 2 weakest)",double(state.sharpness.load())/100);line(118,text);
        line(154,g_fps_enabled?L"FPS / RAM display: On":L"FPS / RAM display: Off");
        line(190,g_fullscreen?L"Fullscreen: On":L"Fullscreen: Off");
        line(238,L"Language, ultrawide and memory:");
        line(264,L"change in RecompLauncher; restart required.");
        line(302,L"Game is not paused. Ctrl+F3 closes this panel.");
        SelectObject(dc,old);DeleteObject(font);EndPaint(h,&ps);return 0;
    }
    return DefWindowProcW(h,msg,w,l);
}
static void settings_panel_toggle(){
    auto& state=nx::display::settings();
    if(state.panel_open.load()){settings_panel_close();return;}
    if(!g_settings_window){
        WNDCLASSW wc{};wc.lpfnWndProc=settings_panel_proc;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"Sp2DisplaySettings";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);RegisterClassW(&wc);
        g_settings_window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,wc.lpszClassName,L"Display settings",WS_POPUP|WS_BORDER,0,0,540,360,g_window,nullptr,wc.hInstance,nullptr);
        if(!g_settings_window){log("display panel: window creation failed");return;}
    }
    state.panel_open.store(true);mouse_refresh_capture();settings_panel_position();
}

bool headless() {  // NX_HEADLESS (platform.h)
    static const bool on = std::getenv("NX_HEADLESS") != nullptr;
    return on;
}

static bool key(int vk) { return g_window && GetForegroundWindow() == g_window && (GetAsyncKeyState(vk) & 0x8000); }

void read_pad(PadState& p) {
    if(nx::display::settings().panel_open.load()){p={};return;}
    const bool native_pro=read_switch_pro(p);
    if (native_pro && (!g_window || GetForegroundWindow()!=g_window)) p={};
    XINPUT_STATE xs{};
    if (!native_pro && XInputGetState(0, &xs) == ERROR_SUCCESS) {
        const auto& g = xs.Gamepad;
        if (g.wButtons & XINPUT_GAMEPAD_B) p.buttons |= kA;  // Nintendo layout
        if (g.wButtons & XINPUT_GAMEPAD_A) p.buttons |= kB;
        if (g.wButtons & XINPUT_GAMEPAD_Y) p.buttons |= kX;
        if (g.wButtons & XINPUT_GAMEPAD_X) p.buttons |= kY;
        if (g.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) p.buttons |= kL;
        if (g.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) p.buttons |= kR;
        if (g.bLeftTrigger > 100) p.buttons |= kZL;
        if (g.bRightTrigger > 100) p.buttons |= kZR;
        if (g.wButtons & XINPUT_GAMEPAD_START) p.buttons |= kPlus;
        if (g.wButtons & XINPUT_GAMEPAD_BACK) p.buttons |= kMinus;
        if (g.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) p.buttons |= kStickL;
        if (g.wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) p.buttons |= kStickR;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) p.buttons |= kLeft;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_UP) p.buttons |= kUp;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) p.buttons |= kRight;
        if (g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) p.buttons |= kDown;
        auto dz = [](int v) { return (v > -7849 && v < 7849) ? 0 : std::max(-kStickMax, std::min(kStickMax, v)); };
        p.lx = dz(g.sThumbLX);
        p.ly = dz(g.sThumbLY);
        p.rx = dz(g.sThumbRX);
        p.ry = dz(g.sThumbRY);
    }
    // PATCH-LAUNCHER-INPUTS: apply saved PC bindings without changing native controller input.
    const auto& bindings = pc_inputs();
    if (bindings.pressed(PcAction::Left, key)) p.lx = -kStickMax;
    if (bindings.pressed(PcAction::Right, key)) p.lx = kStickMax;
    if (bindings.pressed(PcAction::Up, key)) p.ly = kStickMax;
    if (bindings.pressed(PcAction::Down, key)) p.ly = -kStickMax;
    if (bindings.pressed(PcAction::A, key)) p.buttons |= kA;
    if (bindings.pressed(PcAction::B, key)) p.buttons |= kB;
    if (bindings.pressed(PcAction::X, key)) p.buttons |= kX;
    if (bindings.pressed(PcAction::Y, key)) p.buttons |= kY;
    if (bindings.pressed(PcAction::L, key)) p.buttons |= kL;
    if (bindings.pressed(PcAction::R, key)) p.buttons |= kR;
    if (bindings.pressed(PcAction::ZL, key)) p.buttons |= kZL;
    if (bindings.pressed(PcAction::ZR, key)) p.buttons |= kZR;
    if (bindings.pressed(PcAction::Plus, key)) p.buttons |= kPlus;
    if (bindings.pressed(PcAction::Minus, key)) p.buttons |= kMinus;
    if (bindings.pressed(PcAction::StickL, key)) p.buttons |= kStickL;
    if (bindings.pressed(PcAction::StickR, key)) p.buttons |= kStickR;
    if (bindings.pressed(PcAction::DpadLeft, key)) p.buttons |= kLeft;
    if (bindings.pressed(PcAction::DpadUp, key)) p.buttons |= kUp;
    if (bindings.pressed(PcAction::DpadRight, key)) p.buttons |= kRight;
    if (bindings.pressed(PcAction::DpadDown, key)) p.buttons |= kDown;
    // END PATCH-LAUNCHER-INPUTS
    // Mouse -> right stick: the accumulated movement since the last frame, as stick deflection. Clamped to the stick
    // range so a fast flick cannot wrap or overflow; there is no spring-back, so the camera keeps the position the
    // player left it at (which is how a mouse should behave).
    if (mouse_on() && !mouse_gyro_on() && g_mouse_capture.load(std::memory_order_relaxed)) {
        static double s_rem_x = 0.0, s_rem_y = 0.0;
        const int32_t dx = g_mouse_dx.exchange(0, std::memory_order_relaxed);
        const int32_t dy = g_mouse_dy.exchange(0, std::memory_order_relaxed);
        const double k = mouse_sens() * 128.0;  // 128 counts per mouse count at sensitivity 1
        const double tot_x = s_rem_x + double(dx) * k;
        const double tot_y = s_rem_y + double(-dy) * k;  // screen down is stick down
        const double mx = double(kStickMax);
        const double out_x = std::clamp(tot_x, -mx, mx);
        const double out_y = std::clamp(tot_y, -mx, mx);
        s_rem_x = tot_x - out_x;
        s_rem_y = tot_y - out_y;
        if (out_x != 0.0 || out_y != 0.0) {
            p.rx = int32_t(out_x);
            p.ry = int32_t(out_y);
        }
    }
    input_script(p);  // NX_INPUT_SCRIPT (input_script.cpp): unattended runs
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_CLOSE:
            nx::discord_presence::stop();
            g_mouse_auto.closing=true;mouse_refresh_capture();
            if (g_fps_window) ShowWindow(g_fps_window, SW_HIDE);
            nx::nvn::save_pipeline_cache_on_exit();
            log("window closed");
            ExitProcess(0);
        case WM_TIMER:
            if (w == kFpsTimer) {
                mouse_refresh_capture();
                fps_overlay_tick();settings_panel_position(); return 0;
            }
            break;
        case WM_MOVE: case WM_SIZE: case WM_DPICHANGED:
            if (g_mouse_capture.load()) {
                if (!g_mouse_clip.update(h)) mouse_set_capture(false);
                else if (!g_raw_input_ok) mouse_recenter(h);
            }
            fps_overlay_position();
            break;
        case WM_ENTERSIZEMOVE: case WM_ENTERMENULOOP:
            g_mouse_auto.suspend();mouse_refresh_capture();
            break;
        case WM_EXITSIZEMOVE: case WM_EXITMENULOOP:
            g_mouse_auto.resume();mouse_refresh_capture();
            break;
        case WM_DESTROY:
            g_mouse_auto.closing=true;mouse_refresh_capture();
            break;
        case WM_KEYDOWN:
            if(w==VK_F3&&(GetKeyState(VK_CONTROL)&0x8000)&&!(l&(LPARAM(1)<<30))){settings_panel_toggle();return 0;}
            if(nx::display::settings().panel_open.load()){
                if(!(l&(LPARAM(1)<<30))){
                    if(w==VK_ESCAPE)settings_panel_close();
                    else if(w==VK_UP)g_settings_row=(g_settings_row+3)%4;
                    else if(w==VK_DOWN)g_settings_row=(g_settings_row+1)%4;
                    else if(w==VK_LEFT||w==VK_RIGHT||w==VK_RETURN||w==VK_SPACE)settings_panel_action(w==VK_LEFT?-1:1);
                    else if(w==VK_F11)toggle_fullscreen(h);
                    settings_panel_position();
                }
                return 0;
            }
            if ((w == VK_OEM_4 || w == VK_OEM_6) && !(l & (LPARAM(1) << 30)) &&
                g_mouse_capture.load() && mouse_gyro_on()) {
                auto& sensitivity=mouse_gyro_sens();
                sensitivity=std::clamp(sensitivity*(w == VK_OEM_4 ? 0.8 : 1.25),0.001,10.0);
                log("mouse gyro sensitivity: %.4f degrees/pixel",sensitivity);
                return 0;
            }
            if (w == VK_F3 && !(l & (LPARAM(1) << 30))) {
                g_fps_enabled = !g_fps_enabled;
                fps_overlay_tick();
                return 0;
            }
            if (w == VK_F8 && !(l & (LPARAM(1) << 30)) && nx::dev_stage_jump_enabled()) {
                const bool was_captured = g_mouse_capture.load();
                if (was_captured) mouse_set_capture(false);
                HMENU root_menu = CreatePopupMenu();
                if (root_menu) {
                    const char* cur_group = nullptr;
                    HMENU sub = nullptr;
                    for (size_t i = 0; i < nx::kDevStages.size(); ++i) {
                        const auto& st = nx::kDevStages[i];
                        if (!cur_group || std::strcmp(cur_group, st.group) != 0) {
                            cur_group = st.group;
                            sub = CreatePopupMenu();
                            AppendMenuA(root_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), cur_group);
                        }
                        AppendMenuA(sub, MF_STRING, UINT_PTR(5000 + i), st.label);
                    }
                    RECT cr{};
                    GetClientRect(h, &cr);
                    POINT pt{(cr.left + cr.right) / 2, (cr.top + cr.bottom) / 3};
                    ClientToScreen(h, &pt);
                    UINT cmd = TrackPopupMenu(root_menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                              pt.x, pt.y, 0, h, nullptr);
                    DestroyMenu(root_menu);
                    if (cmd >= 5000 && cmd < 5000 + nx::kDevStages.size()) {
                        nx::dev_stage_jump_request(int(cmd - 5000));
                    }
                }
                if (was_captured) mouse_set_capture(true);
                return 0;
            }
            if (w == VK_F9 && !(l & (LPARAM(1) << 30))) {
                if (nx::versus_recon_is_walkthrough()) {
                    nx::versus_recon_reset_match();
                    fps_overlay_tick();
                    return 0;
                }
            }
            if (w == VK_F11) toggle_fullscreen(h);
            break;
        case WM_SYSKEYDOWN:
            if (w == VK_RETURN) {  // Alt+Enter
                toggle_fullscreen(h);
                return 0;
            }
            break;
        case WM_SYSCHAR:
            if (w == VK_RETURN) return 0;  // no beep
            break;
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
            if(nx::display::settings().panel_open.load())return 0;
            break;
        case WM_INPUT: {
            if (g_mouse_capture.load(std::memory_order_relaxed)) {
                if (GetForegroundWindow() != h) {
                    mouse_refresh_capture();
                } else {
                    RAWINPUT raw{};
                    UINT size = sizeof(raw);
                    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) != UINT(-1) &&
                        raw.header.dwType == RIM_TYPEMOUSE &&
                        !(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
                        const int32_t dx = raw.data.mouse.lLastX;
                        const int32_t dy = raw.data.mouse.lLastY;
                        if (dx || dy) {
                            mouse_motion(dx, dy);
                            g_mouse_dx.fetch_add(dx, std::memory_order_relaxed);
                            g_mouse_dy.fetch_add(dy, std::memory_order_relaxed);
                        }
                    }
                }
            }
            break;
        }
        case WM_MOUSEMOVE:
            if (g_mouse_capture.load() && GetForegroundWindow() != h)
                mouse_refresh_capture();
            if (!g_raw_input_ok && g_mouse_capture.load()) {
                POINT c{};
                GetCursorPos(&c);
                if (g_mouse_have_last) {
                    mouse_motion(c.x - g_mouse_last.x,c.y - g_mouse_last.y);
                    g_mouse_dx.fetch_add(c.x - g_mouse_last.x, std::memory_order_relaxed);
                    g_mouse_dy.fetch_add(c.y - g_mouse_last.y, std::memory_order_relaxed);
                    g_mouse_last = c;
                    // Re-centre once the cursor drifts away from the middle, so it never pins against a screen edge.
                    RECT r{};
                    GetClientRect(h, &r);
                    const int cx = (r.right - r.left) / 2, cy = (r.bottom - r.top) / 2;
                    POINT own = c;
                    ScreenToClient(h, &own);
                    if (std::abs(own.x - cx) > 100 || std::abs(own.y - cy) > 100) mouse_recenter(h);
                } else {
                    g_mouse_last = c;
                    g_mouse_have_last = true;
                }
            }
            break;
        case WM_KILLFOCUS:
            g_mouse_auto.focused=false;
            settings_panel_close();
            mouse_refresh_capture();
            break;
        case WM_SETFOCUS:
            g_mouse_auto.focused=true;mouse_refresh_capture();
            break;
        case WM_ACTIVATE:
            g_mouse_auto.focused=LOWORD(w)!=WA_INACTIVE;mouse_refresh_capture();
            fps_overlay_position();
            break;
    }
    return DefWindowProcW(h, msg, w, l);
}

// The window lives on its own thread so its message loop keeps running whatever the game threads do.
static void window_thread(std::atomic<bool>* ready) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(nullptr);
    const std::wstring cls = widen(nx::game::kInfo.title) + L"Recomp";  // tools/capture.ps1 finds the window by it
    wc.lpszClassName = cls.c_str();
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    // The render resolution's aspect (NX_RESOLUTION, default 16:9), about 80% of the screen height, centred.
    unsigned rw = 16, rh = 9;
    if (const char* r = std::getenv("NX_RESOLUTION")) std::sscanf(r, "%ux%u", &rw, &rh);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int ch = std::max(540, sh * 8 / 10), cw = int(int64_t(ch) * rw / std::max(1u, rh));
    const int max_width = GetSystemMetrics(SM_CXSCREEN) * 9 / 10;
    if (cw > max_width) { cw = max_width; ch = int(int64_t(cw) * rh / std::max(1u, rw)); }
    RECT r{0, 0, cw, ch};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    int w = r.right - r.left, h = r.bottom - r.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2, y = (sh - h) / 2;
    // NX_HEADLESS: created hidden (the surface still needs a window), never brought to the front.
    const DWORD style = headless() ? (kWindowed & ~WS_VISIBLE) : kWindowed;
    g_window = CreateWindowW(wc.lpszClassName, (widen(nx::game::kInfo.title) + L" (Switch recomp)  -  F11: fullscreen").c_str(), style,
                             std::max(0, x), std::max(0, y), w, h, nullptr, nullptr, wc.hInstance, nullptr);
    if (g_window) {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01; // HID_USAGE_PAGE_GENERIC
        rid.usUsage = 0x02;     // HID_USAGE_GENERIC_MOUSE
        rid.dwFlags = 0;
        rid.hwndTarget = g_window;
        g_raw_input_ok = RegisterRawInputDevices(&rid, 1, sizeof(rid)) != FALSE;
        log("input: win32 raw mouse input %s", g_raw_input_ok ? "registered" : "unavailable (WM_MOUSEMOVE fallback)");
    }
    if (const char* f = std::getenv("NX_FULLSCREEN"); f && *f == '1' && !headless()) toggle_fullscreen(g_window);
    if (!headless()) SetForegroundWindow(g_window);
    fps_overlay_create(g_window);
    start_switch_pro();
    g_mouse_auto.focused=GetForegroundWindow()==g_window;
    mouse_refresh_capture();
    *ready = true;
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

void* create_window() {
    if (!g_window) {
        static std::atomic<bool> ready{false};
        std::thread(window_thread, &ready).detach();
        while (!ready) Sleep(1);
    }
    return g_window;
}

bool window_minimized() { return g_window && IsIconic(g_window); }

void window_size(uint32_t& w, uint32_t& h) {
    RECT r{};
    if (g_window) GetClientRect(g_window, &r);
    w = uint32_t(r.right - r.left);
    h = uint32_t(r.bottom - r.top);
}

void screen_size(uint32_t& w, uint32_t& h) { window_size(w, h); }

// ---- input: XInput pad 0 + keyboard ---------------------------------------------------------------------------


// ---- audio: XAudio2 -------------------------------------------------------------------------------------------

namespace {

std::atomic<uint32_t> g_queued{0};
AudioDone g_done = nullptr;

struct Voice : IXAudio2VoiceCallback {
    void STDMETHODCALLTYPE OnBufferEnd(void* ctx) noexcept override {
        auto* p = static_cast<std::pair<void*, std::vector<uint8_t>>*>(ctx);
        g_queued--;
        g_done(p->first);
        delete p;
    }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
    void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) noexcept override {}
    void STDMETHODCALLTYPE OnLoopEnd(void*) noexcept override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT result) noexcept override { log("audio: XAudio2 voice error: 0x%08x", unsigned(result)); } // PATCH-SP2-AUDIO-OUTPUT
};

IXAudio2* g_xa = nullptr;
IXAudio2SourceVoice* g_voice = nullptr;
Voice g_callback;

}  // namespace

bool audio_open(AudioDone done) {
    g_done = done;
    // Headless test runs (and NX_MUTE=1) are silent: no device, the callers pace themselves with a timer.
    if (headless() || std::getenv("NX_MUTE")) return false;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT result=XAudio2Create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(result)) { log("audio: XAudio2Create failed: 0x%08x", unsigned(result)); return false; }
    IXAudio2MasteringVoice* master = nullptr;
    result=g_xa->CreateMasteringVoice(&master);
    if (FAILED(result)) { log("audio: CreateMasteringVoice failed: 0x%08x", unsigned(result)); g_xa->Release(); g_xa=nullptr; return false; }
    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = 48000 * 4;
    result=g_xa->CreateSourceVoice(&g_voice, &wf, 0, 2.0f, &g_callback);
    if (SUCCEEDED(result)) result=g_voice->Start();
    if (FAILED(result)) {
        log("audio: XAudio2 source setup failed: 0x%08x", unsigned(result));
        if(g_voice)g_voice->DestroyVoice(); g_voice=nullptr; master->DestroyVoice(); g_xa->Release(); g_xa=nullptr; return false;
    }
    log("audio: XAudio2 output ready (48000 Hz, stereo PCM16)");
    return true;
}

bool audio_submit(const void* data, size_t bytes, void* ctx) {
    if (!g_voice || !data || !bytes || bytes%4 || bytes>XAUDIO2_MAX_BUFFER_BYTES) return false; // PATCH-SP2-AUDIO-OUTPUT
    auto* p = new std::pair<void*, std::vector<uint8_t>>(
        ctx, std::vector<uint8_t>(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + bytes));
    XAUDIO2_BUFFER xb{};
    xb.AudioBytes = UINT32(bytes);
    xb.pAudioData = p->second.data();
    xb.pContext = p;
    g_queued++;
    HRESULT result=g_voice->SubmitSourceBuffer(&xb);
    if(FAILED(result)) {
        g_queued--; delete p;
        log("audio: SubmitSourceBuffer failed: 0x%08x", unsigned(result));
        return false;
    }
    return true;
}

uint32_t audio_queued() { return g_queued; }

// ---- Vulkan ---------------------------------------------------------------------------------------------------

void* vulkan_get_instance_proc_addr() {
    HMODULE m = LoadLibraryW(L"vulkan-1.dll");
    return m ? reinterpret_cast<void*>(GetProcAddress(m, "vkGetInstanceProcAddr")) : nullptr;
}

const char* vulkan_surface_extension() { return VK_KHR_WIN32_SURFACE_EXTENSION_NAME; }

int vulkan_create_surface(void* instance, void* native_window, uint64_t* surface, void* gipa) {
    auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa)(static_cast<VkInstance>(instance), "vkCreateWin32SurfaceKHR"));
    VkWin32SurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    ci.hinstance = GetModuleHandleW(nullptr);
    ci.hwnd = static_cast<HWND>(native_window);
    VkSurfaceKHR s = VK_NULL_HANDLE;
    VkResult r = create(static_cast<VkInstance>(instance), &ci, nullptr, &s);
    *surface = reinterpret_cast<uint64_t>(s);
    return r;
}

}  // namespace nx::plat

// ---- crash handler, watchpoints, entry --------------------------------------------------------------------------

namespace {

// NX_WATCH=<hex address>: hardware write watchpoint (DR0, 8 bytes) on the main thread; each write (up to 30) logs
// the host module/offset and the guest context.
uint64_t g_watch = 0;

void arm_watch(HANDLE thread) {
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    GetThreadContext(thread, &ctx);
    ctx.Dr0 = g_watch;
    ctx.Dr7 = (1ull << 0) | (1ull << 16) | (3ull << 18);  // L0, R/W0 = write, LEN0 = 8 bytes
    SetThreadContext(thread, &ctx);
}

void dump_guest(nx::CPU& c) {
    using namespace nx;
    log("  guest lr %s  sp %llx  tpidr %llx  tpidrro %llx", describe(c.x[30]).c_str(), (unsigned long long)c.x[31],
        (unsigned long long)c.tpidr, (unsigned long long)c.tpidrro);
    for (int k = 0; k < 32; k += 4)
        log("  x%-2d %016llx %016llx %016llx %016llx", k, (unsigned long long)c.x[k], (unsigned long long)c.x[k + 1],
            (unsigned long long)c.x[k + 2], (unsigned long long)c.x[k + 3]);
    backtrace(c);
}

uint64_t exe_va(void* p) { return uint64_t(p) - uint64_t(GetModuleHandleW(nullptr)) + 0x140000000ull; }

LONG WINAPI watch_handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !g_watch) return EXCEPTION_CONTINUE_SEARCH;
    nx::log("WATCH: %llx written (now %llx) at %s.exe+%llx (tools/symbolize.py)", (unsigned long long)g_watch,
            (unsigned long long)nx::ld<uint64_t>(g_watch), nx::game::kInfo.id, (unsigned long long)exe_va(e->ExceptionRecord->ExceptionAddress));
    dump_guest(nx::current_cpu());
    static int hits = 0;
    if (++hits >= 30) e->ContextRecord->Dr7 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}

// "<module>+<offset>" for a host code address; our own exe as the linker's VA (tools/symbolize.py reads the map).
std::string host_where(uint64_t pc) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(pc), &m))
        return "?";
    char b[MAX_PATH + 32];
    if (m == GetModuleHandleW(nullptr)) {
        std::snprintf(b, sizeof b, "%s.exe+%llx", nx::game::kInfo.id, (unsigned long long)exe_va(reinterpret_cast<void*>(pc)));
        return b;
    }
    char path[MAX_PATH] = "?";
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* name = std::max(std::strrchr(path, '\\'), std::strrchr(path, '/'));
    std::snprintf(b, sizeof b, "%s+%llx", name ? name + 1 : path, (unsigned long long)(pc - uint64_t(m)));
    return b;
}

// The host call stack at the fault, unwound from its context with the x64 unwind tables.
void host_backtrace(const CONTEXT& at) {
    CONTEXT c = at;
    for (int k = 0; k < 16 && c.Rip; k++) {
        nx::log("  host #%-2d %s", k, host_where(c.Rip).c_str());
        DWORD64 base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (!f) {  // a leaf function: the return address is at rsp
            c.Rip = *reinterpret_cast<DWORD64*>(c.Rsp);
            c.Rsp += 8;
            continue;
        }
        void* handler_data = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handler_data, &frame, nullptr);
    }
}

LONG WINAPI crash_handler(EXCEPTION_POINTERS* e) {
    auto* r = e->ExceptionRecord;
    uint64_t info = r->NumberParameters > 1 ? r->ExceptionInformation[1] : 0;
    nx::log("CRASH: exception %08lx at %s (tools/symbolize.py for the exe), data address %llx", r->ExceptionCode,
            host_where(uint64_t(r->ExceptionAddress)).c_str(), (unsigned long long)info);
    {
        const CONTEXT& g = *e->ContextRecord;
        nx::log("  host regs rip %llx rsp %llx rbp %llx", (unsigned long long)g.Rip, (unsigned long long)g.Rsp,
                (unsigned long long)g.Rbp);
        nx::log("  host regs rax %llx rbx %llx rcx %llx rdx %llx", (unsigned long long)g.Rax,
                (unsigned long long)g.Rbx, (unsigned long long)g.Rcx, (unsigned long long)g.Rdx);
        nx::log("  host regs rsi %llx rdi %llx r8 %llx r9 %llx", (unsigned long long)g.Rsi,
                (unsigned long long)g.Rdi, (unsigned long long)g.R8, (unsigned long long)g.R9);
        nx::log("  host regs r10 %llx r11 %llx r12 %llx r13 %llx r14 %llx r15 %llx",
                (unsigned long long)g.R10, (unsigned long long)g.R11, (unsigned long long)g.R12,
                (unsigned long long)g.R13, (unsigned long long)g.R14, (unsigned long long)g.R15);
    }
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
        nx::capture_mesh_failure(nx::current_cpu(), info);
    host_backtrace(*e->ContextRecord);
    dump_guest(nx::current_cpu());
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

// NX_THROW_TRACE=1: log the host call stack of every C++ throw that is not a guest longjmp (first chance).
LONG WINAPI throw_tracer(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != 0xE06D7363) return EXCEPTION_CONTINUE_SEARCH;
    void* frames[24];
    USHORT n = RtlCaptureStackBackTrace(0, 24, frames, nullptr);
    std::string s = "C++ throw, host stack:";
    for (USHORT k = 0; k < n; k++) {
        char b[32];
        std::snprintf(b, sizeof b, " %llx", (unsigned long long)exe_va(frames[k]));
        s += b;
    }
    nx::log("%s", s.c_str());
    return EXCEPTION_CONTINUE_SEARCH;
}

int main(int argc, char** argv) {
    if(const char* aes=std::getenv("NX_HOST_AES");aes&&aes[0]=='1')nx::log("host AES-128: %s (CPUID checked; scalar fallback retained)",nx::host_aes128_enabled()?"hardware enabled":"hardware unavailable/disabled");
    nx::plat::start_memory_guard();  // before anything can grow: a leak must never freeze the machine (memguard_win.cpp)
    {
        // PATCH-TIMER-RESOLUTION: prove the period the sleeps are rounded to (15 or 16 = the 15.6 ms default, 1 = asked
        // for). A host build that calls sleep_for() in the frame loop at 15.6 ms cannot run a 60 Hz game.
        auto period = [] {
            DWORD now = timeGetTime();
            while (timeGetTime() == now) {
            }
            DWORD a = timeGetTime();
            Sleep(1);
            return timeGetTime() - a;
        }();
        nx::log("host: timer period %lu ms", (unsigned long)period);
    }
    SetUnhandledExceptionFilter(crash_handler);
    if (const char* t = std::getenv("NX_THROW_TRACE"); t && *t == '1') AddVectoredExceptionHandler(1, throw_tracer);
    if (const char* w = std::getenv("NX_WATCH")) {
        g_watch = std::strtoull(w, nullptr, 16);
        AddVectoredExceptionHandler(1, watch_handler);
        arm_watch(GetCurrentThread());
        nx::log("watching writes to %llx", (unsigned long long)g_watch);
    }
    try {
        if (argc == 2 && !std::strcmp(argv[1], "--compile-shaders-only"))
            return int(nx::nvn::prepare_shader_warmup());
        if(argc==2&&!std::strcmp(argv[1],"--prepare-known-pipelines")){
            _putenv_s("NX_PIPELINE_PREPARE_ONLY","1");_putenv_s("NX_HEADLESS","1");
            _putenv_s("NX_PIPE_CAP","128");_putenv_s("NX_SHADER_MODULE_CAP","32");
            return nx::nvn::prepare_known_pipelines_ui();
        }
#ifdef NX_PIPELINE_PREPARATION_FIXTURE
        if(argc==2&&!std::strcmp(argv[1],"--parallel-upload-fixture")){
            _putenv_s("NX_HEADLESS","1");return nx::nvn::parallel_upload_fixture();
        }
        if(argc==2&&!std::strcmp(argv[1],"--compact-uniform-fixture")){
            _putenv_s("NX_HEADLESS","1");return nx::nvn::compact_uniform_fixture();
        }
        if(argc==2&&!std::strcmp(argv[1],"--buffer-range-fixture")){
            _putenv_s("NX_HEADLESS","1");return nx::nvn::buffer_range_fixture();
        }
        if(argc==2&&!std::strcmp(argv[1],"--sync-chunk-fixture")){
            _putenv_s("NX_PIPELINE_PREPARE_ONLY","1");_putenv_s("NX_HEADLESS","1");return nx::nvn::sync_chunk_fixture();
        }
        if(argc==2&&!std::strcmp(argv[1],"--host-aes-wrapper-fixture"))return nx::nvn::host_aes_wrapper_fixture();
        if(argc==2&&!std::strcmp(argv[1],"--resource-reuse-fixture")){
            _putenv_s("NX_PIPELINE_PREPARE_ONLY","1");_putenv_s("NX_HEADLESS","1");return nx::nvn::resource_reuse_fixture();
        }
        if(argc==2&&!std::strcmp(argv[1],"--resource-profile-fixture"))return nx::nvn::resource_profile_fixture();
        if(argc==2&&(!std::strcmp(argv[1],"--cancel-first-pipeline-fixture")||!std::strcmp(argv[1],"--cancel-last-pipeline-fixture"))){
            _putenv_s("NX_PIPELINE_PREPARE_ONLY","1");_putenv_s("NX_HEADLESS","1");
            std::atomic<bool> cancel=false;const uint32_t after=std::strstr(argv[1],"first")?1:2;
            return nx::nvn::prepare_known_pipelines(cancel,[&](auto p){if(p.done>=after)cancel=true;});
        }
        if(argc==2&&!std::strcmp(argv[1],"--cancel-pipeline-fixture")){
            std::atomic<bool> cancel=true;
            return nx::nvn::prepare_known_pipelines(cancel,[](auto){});
        }
        if(argc==2&&!std::strcmp(argv[1],"--record-pipeline-fixture")){
            _putenv_s("NX_PIPELINE_PREPARE_ONLY","1");_putenv_s("NX_HEADLESS","1");_putenv_s("NX_PIPELINE_RECIPES","1");
            return nx::nvn::record_pipeline_fixture();
        }
#endif
        if (argc != 1) {
            nx::log("usage: sp2-v552.exe [--compile-shaders-only | --prepare-known-pipelines]");
            return 1;
        }
        if(const char* warm=std::getenv("NX_PIPELINE_RESIDENT_WARMUP");warm&&!std::strcmp(warm,"1")){
            // Cancellation must not silently boot the guest. Device, layouts and
            // live pipelines stay in this process when preparation succeeds.
            const int result=nx::nvn::prepare_known_pipelines_ui(true);
            if(result)return result;
        }
        nx::boot();
    } catch (const nx::LongJmp& j) {
        nx::fatal("longjmp to buffer %llx with no setjmp frame", (unsigned long long)j.buf);
    } catch (const std::exception& e) {
        nx::fatal("host exception: %s", e.what());
    }
    return 0;
}
