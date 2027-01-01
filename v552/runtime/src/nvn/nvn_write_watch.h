#pragma once
// Windows MEM_WRITE_WATCH + GetWriteWatch page-epoch tracker and persistent
// cross-submit static GPU upload cache.
// Owned by fast6/src-o3/ only (zero edits to v552/runtime/src/*).

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "nvn_vk.h"

namespace nx::plat {
bool write_watch_enabled();
bool write_watch_covers(uintptr_t addr, uint64_t size);
bool write_watch_chunk_blacklisted(uintptr_t addr, uint64_t size);
bool write_watch_track_range(uintptr_t addr, uint64_t size, uint32_t cur_ep);
uint16_t write_watch_chunk_index_if_single(uintptr_t addr, uint64_t size);
bool write_watch_chunk_fast_clean(uint16_t chunk_idx, uint32_t since_epoch, uint32_t cur_ep);
bool write_watch_chunk_is_drained(uint16_t chunk_idx, uint32_t since_epoch, uint32_t cur_ep);
bool write_watch_range_drained(uintptr_t addr, uint64_t size, uint32_t since_epoch, uint32_t cur_ep);
void write_watch_mark_chunk_dirty(uintptr_t addr, uint64_t size, uint32_t epoch);
uint32_t write_watch_chunk_count();
uint32_t write_watch_blacklisted_count();
uint64_t write_watch_syscalls_skipped();
void write_watch_drain_epoch(uint32_t cur_ep, void (*on_dirty_page)(uintptr_t page_addr, void* ctx), void* ctx);
bool write_watch_texture_clean(uintptr_t addr, uint64_t size, uint32_t cur_ep, uint64_t frame);
void write_watch_tex_stats(uint32_t* count, uint64_t* clean_hits, uint64_t* dirty_misses);
uint64_t monotonic_ns();
}  // namespace nx::plat

namespace nx::nvn {

// ---- Page-Epoch Table (O(1), lock-free atomic) ----------------------------------
// Direct-mapped hash table: collisions only cause conservative false-dirty
// (safe cache miss), never a false-clean.

inline constexpr uint32_t kWwEpochTableSize = 1u << 18;  // 262,144 entries = 1 MiB
inline constexpr uint32_t kWwEpochTableMask = kWwEpochTableSize - 1;
inline constexpr uint32_t kWwMaxRangePages = 512;        // 2 MiB max check range

inline std::atomic<uint32_t> g_ww_page_dirty_epoch[kWwEpochTableSize]{};
inline std::atomic<uint32_t> g_ww_submit_epoch{1};
inline std::atomic<uint32_t> g_ww_invalidated_epoch{0};
inline std::mutex g_ww_drain_mu;
inline std::atomic<uint64_t> g_ww_drains{0};
inline std::atomic<uint64_t> g_ww_dirty_pages{0};
inline std::atomic<uint64_t> g_ww_drain_ns{0};

inline uint32_t ww_page_hash(uintptr_t page_num) {
    return uint32_t(((page_num ^ (page_num >> 16)) * 0x9e3779b1u) & kWwEpochTableMask);
}

inline void ww_stamp_page(uintptr_t page_addr, void* ctx) {
    const uint32_t ep = *static_cast<const uint32_t*>(ctx);
    const uint32_t idx = ww_page_hash(page_addr >> 12);
    if (g_ww_page_dirty_epoch[idx].load(std::memory_order_relaxed) < ep)
        g_ww_page_dirty_epoch[idx].store(ep, std::memory_order_relaxed);
    g_ww_dirty_pages.fetch_add(1, std::memory_order_relaxed);
}

// Mark CPU/GPU writes discovered through dedup_invalidate in the exact same table.
// Stamps (cur_epoch + 1) so entries promoted earlier in the current submit are
// also invalidated immediately rather than waiting for the next submit drain.
inline void ww_mark_dirty(const uint8_t* p, uint64_t size) {
    if (!p || !size || !nx::plat::write_watch_enabled()) return;
    const uint32_t ep = g_ww_submit_epoch.load(std::memory_order_relaxed) + 1;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(p);
    if (size - 1 > UINTPTR_MAX - begin) {
        if (g_ww_invalidated_epoch.load(std::memory_order_relaxed) < ep)
            g_ww_invalidated_epoch.store(ep, std::memory_order_relaxed);
        return;
    }
    nx::plat::write_watch_mark_chunk_dirty(begin, size, ep);
    const uintptr_t first = begin >> 12;
    const uintptr_t last = (begin + size - 1) >> 12;
    if (last - first >= 4096) {
        if (g_ww_invalidated_epoch.load(std::memory_order_relaxed) < ep)
            g_ww_invalidated_epoch.store(ep, std::memory_order_relaxed);
        return;
    }
    for (uintptr_t pg = first;; ++pg) {
        const uint32_t idx = ww_page_hash(pg);
        if (g_ww_page_dirty_epoch[idx].load(std::memory_order_relaxed) < ep)
            g_ww_page_dirty_epoch[idx].store(ep, std::memory_order_relaxed);
        if (pg == last) break;
    }
}

inline bool ww_range_clean_since_no_cover_check(uintptr_t addr, uint64_t size, uint32_t since_epoch) {
    if (!size) return false;
    if (since_epoch <= g_ww_invalidated_epoch.load(std::memory_order_relaxed)) return false;
    if (size - 1 > UINTPTR_MAX - addr) return false;
    const uintptr_t first = addr >> 12;
    const uintptr_t last = (addr + size - 1) >> 12;
    if (last - first >= kWwMaxRangePages) return false;
    for (uintptr_t pg = first;; ++pg) {
        if (g_ww_page_dirty_epoch[ww_page_hash(pg)].load(std::memory_order_relaxed) >= since_epoch)
            return false;
        if (pg == last) break;
    }
    return true;
}

inline bool ww_range_clean_since(uintptr_t addr, uint64_t size, uint32_t since_epoch) {
    if (!size || !nx::plat::write_watch_enabled()) return false;
    if (!nx::plat::write_watch_covers(addr, size)) return false;
    return ww_range_clean_since_no_cover_check(addr, size, since_epoch);
}

// ---- Persistent Cross-Submit Static GPU Upload Cache ----------------------------
// 2-Arena ping-pong self-recycling cache:
// Default 192 MiB per arena (384 MiB total) on >= 4 GiB ReBAR heaps, or 64 MiB per arena
// on smaller heaps. NX_STATIC_CACHE_MB overrides per-arena MB.
// Gated by NX_STATIC_UPLOAD_CACHE != "0" and write_watch_enabled(). Uses 2-submit clean
// promotion so streaming buffers stay on the normal upload ring. Returns Upload{buf, off, nullptr}
// so WC VRAM is never read.

inline bool static_upload_cache_enabled_env() {
    static const bool on = [] {
        const char* e = std::getenv("NX_STATIC_UPLOAD_CACHE");
        return !(e && e[0] == '0' && e[1] == '\0');
    }();
    return on;
}

inline uint64_t static_upload_cache_mb_env(bool& has_override) {
    static const uint64_t mb = [] {
        const char* e = std::getenv("NX_STATIC_CACHE_MB");
        if (!e || !e[0]) return uint64_t(0);
        const uint64_t v = std::strtoull(e, nullptr, 10);
        return std::clamp<uint64_t>(v, 16, 512);
    }();
    has_override = (mb != 0);
    return mb;
}

struct StaticCacheEntry {
    const uint8_t* p = nullptr;
    uint64_t size = 0;
    uint64_t padded = 0;
    uint64_t offset = 0;
    uint32_t upload_epoch = 0;
    uint32_t arena_gen = 0;
    uint16_t chunk_idx = UINT16_MAX;
    uint8_t arena_idx = 0;
    bool valid = false;
};

struct StaticCacheCandidate {
    const uint8_t* p = nullptr;
    uint64_t size = 0;
    uint32_t first_seen_epoch = 0;
};

inline constexpr uint32_t kStaticCacheSets = 8192;  // 2-way => 16,384 slots (~640 KiB)
inline constexpr uint32_t kStaticCacheSetMask = kStaticCacheSets - 1;
inline constexpr uint32_t kStaticCandSlots = 4096;
inline constexpr uint32_t kStaticCandMask = kStaticCandSlots - 1;
inline constexpr uint64_t kStaticMinSize = 256;
inline constexpr uint64_t kStaticMaxPadded = 2u << 20;  // 2 MiB

struct StaticUploadCacheState {
    struct Arena {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        uint8_t* mapped = nullptr;
        uint64_t capacity = 0;
        uint64_t head = 0;
        uint32_t arena_gen = 1;
        uint64_t last_used_frame = 0;
    };

    Arena arenas[2]{};
    uint32_t active_arena = 0;
    std::atomic<uint64_t> completed_serial{0};
    std::atomic<uint64_t> current_serial{0};
    bool ready = false;
    bool arena_full_logged = false;
    bool stats_logged = false;
    std::mutex mu;  // guards init/shutdown only (replay lookup/promote is single-threaded)

    StaticCacheEntry slots[kStaticCacheSets][2]{};
    StaticCacheCandidate cands[kStaticCandSlots]{};

    uint64_t hits = 0;
    uint64_t hit_bytes = 0;
    uint64_t promotions = 0;
    uint64_t evictions = 0;
    uint64_t recycles = 0;
};

inline StaticUploadCacheState g_static_cache;

inline void ww_on_submit(uint64_t completed_serial, uint64_t current_serial) {
    if (!nx::plat::write_watch_enabled()) return;
    g_static_cache.completed_serial.store(completed_serial, std::memory_order_relaxed);
    g_static_cache.current_serial.store(current_serial, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(g_ww_drain_mu);
    const uint64_t t0 = nx::plat::monotonic_ns();
    uint32_t ep = g_ww_submit_epoch.fetch_add(1, std::memory_order_acq_rel) + 1;
    nx::plat::write_watch_drain_epoch(ep, &ww_stamp_page, &ep);
    g_ww_drain_ns.fetch_add(nx::plat::monotonic_ns() - t0, std::memory_order_relaxed);
    g_ww_drains.fetch_add(1, std::memory_order_relaxed);
}

inline uint32_t static_cache_hash(const uint8_t* p, uint64_t size) {
    const uint64_t x = (reinterpret_cast<uintptr_t>(p) >> 4) ^ (size * 0x9e3779b97f4a7c15ull);
    return uint32_t((x ^ (x >> 19)) & kStaticCacheSetMask);
}

inline uint32_t static_cand_hash(const uint8_t* p, uint64_t size) {
    const uint64_t x = (reinterpret_cast<uintptr_t>(p) >> 4) ^ (size * 0xbf58476d1ce4e5b9ull);
    return uint32_t((x ^ (x >> 17)) & kStaticCandMask);
}

inline uint32_t pick_static_cache_mem_type(const VkPhysicalDeviceMemoryProperties& mp, uint32_t bits,
                                           bool& out_device_local, uint64_t& out_heap_size) {
    constexpr VkMemoryPropertyFlags kRebar =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr VkMemoryPropertyFlags kHost =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr uint64_t kMinRebarHeap = 1024ULL << 20;  // 1 GiB (skip 256 MiB BAR aperture)

    uint32_t best = UINT32_MAX;
    uint64_t best_size = 0;
    for (uint32_t k = 0; k < mp.memoryTypeCount; ++k) {
        if (!((bits >> k) & 1u)) continue;
        const auto& mt = mp.memoryTypes[k];
        if ((mt.propertyFlags & kRebar) != kRebar) continue;
        if (mt.heapIndex >= mp.memoryHeapCount) continue;
        const auto& heap = mp.memoryHeaps[mt.heapIndex];
        if (!(heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
        if (heap.size < kMinRebarHeap) continue;
        if (best == UINT32_MAX || heap.size > best_size) {
            best = k;
            best_size = heap.size;
        }
    }
    if (best != UINT32_MAX) {
        out_device_local = true;
        out_heap_size = best_size;
        return best;
    }
    out_device_local = false;
    out_heap_size = 0;
    return nx::nvn::memory_type(bits, kHost);
}

inline bool has_large_rebar_heap(const VkPhysicalDeviceMemoryProperties& mp) {
    constexpr VkMemoryPropertyFlags kRebar =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr uint64_t kLargeRebarHeap = 4ULL << 30;  // 4 GiB
    for (uint32_t k = 0; k < mp.memoryTypeCount; ++k) {
        const auto& mt = mp.memoryTypes[k];
        if ((mt.propertyFlags & kRebar) != kRebar) continue;
        if (mt.heapIndex >= mp.memoryHeapCount) continue;
        const auto& heap = mp.memoryHeaps[mt.heapIndex];
        if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heap.size >= kLargeRebarHeap)
            return true;
    }
    return false;
}

inline bool init_static_cache_arena(VkDevice device, const VkPhysicalDeviceMemoryProperties& mp,
                                    uint64_t cap, StaticUploadCacheState::Arena& arena,
                                    uint32_t& out_mem_type, bool& out_is_dev_local,
                                    uint64_t& out_heap_size) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = cap;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
               VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    VkBuffer buf = VK_NULL_HANDLE;
    if (nx::vk::p_vkCreateBuffer(device, &bi, nullptr, &buf) != VK_SUCCESS || !buf) {
        log("nvn: write-watch static cache: vkCreateBuffer(%llu MiB) failed",
            (unsigned long long)(cap >> 20));
        return false;
    }

    VkMemoryRequirements req{};
    nx::vk::p_vkGetBufferMemoryRequirements(device, buf, &req);
    bool is_dev_local = false;
    uint64_t heap_size = 0;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = pick_static_cache_mem_type(mp, req.memoryTypeBits, is_dev_local, heap_size);

    VkDeviceMemory mem = VK_NULL_HANDLE;
    if (nx::vk::p_vkAllocateMemory(device, &ai, nullptr, &mem) != VK_SUCCESS || !mem) {
        nx::vk::p_vkDestroyBuffer(device, buf, nullptr);
        log("nvn: write-watch static cache: vkAllocateMemory(%llu MiB) failed",
            (unsigned long long)(req.size >> 20));
        return false;
    }

    if (nx::vk::p_vkBindBufferMemory(device, buf, mem, 0) != VK_SUCCESS) {
        nx::vk::p_vkDestroyBuffer(device, buf, nullptr);
        nx::vk::p_vkFreeMemory(device, mem, nullptr);
        return false;
    }

    void* ptr = nullptr;
    if (nx::vk::p_vkMapMemory(device, mem, 0, VK_WHOLE_SIZE, 0, &ptr) != VK_SUCCESS || !ptr) {
        nx::vk::p_vkDestroyBuffer(device, buf, nullptr);
        nx::vk::p_vkFreeMemory(device, mem, nullptr);
        return false;
    }

    arena.buffer = buf;
    arena.memory = mem;
    arena.mapped = static_cast<uint8_t*>(ptr);
    arena.capacity = cap;
    arena.head = 0;
    arena.arena_gen = 1;
    arena.last_used_frame = 0;
    out_mem_type = ai.memoryTypeIndex;
    out_is_dev_local = is_dev_local;
    out_heap_size = heap_size;
    return true;
}

inline void destroy_static_cache_arena(VkDevice device, StaticUploadCacheState::Arena& arena) {
    if (device) {
        if (arena.mapped && arena.memory)
            nx::vk::p_vkUnmapMemory(device, arena.memory);
        if (arena.buffer)
            nx::vk::p_vkDestroyBuffer(device, arena.buffer, nullptr);
        if (arena.memory)
            nx::vk::p_vkFreeMemory(device, arena.memory, nullptr);
    }
    arena = {};
}

inline void static_upload_cache_init(VkDevice device, const VkPhysicalDeviceMemoryProperties& mp) {
    if (!device || g_static_cache.ready) return;
    if (!nx::plat::write_watch_enabled() || !static_upload_cache_enabled_env()) {
        log("nvn: write-watch static cache disabled (write_watch=%u, NX_STATIC_UPLOAD_CACHE=%u)",
            unsigned(nx::plat::write_watch_enabled()), unsigned(static_upload_cache_enabled_env()));
        return;
    }

    bool has_override = false;
    const uint64_t override_mb = static_upload_cache_mb_env(has_override);
    const uint64_t cap_mb = has_override ? override_mb : (has_large_rebar_heap(mp) ? 192ULL : 64ULL);
    const uint64_t cap = cap_mb << 20;

    StaticUploadCacheState::Arena a0{}, a1{};
    uint32_t mem_type = 0;
    bool is_dev_local = false;
    uint64_t heap_size = 0;
    if (!init_static_cache_arena(device, mp, cap, a0, mem_type, is_dev_local, heap_size)) return;
    if (!init_static_cache_arena(device, mp, cap, a1, mem_type, is_dev_local, heap_size)) {
        destroy_static_cache_arena(device, a0);
        return;
    }

    std::lock_guard<std::mutex> lk(g_static_cache.mu);
    g_static_cache.arenas[0] = a0;
    g_static_cache.arenas[1] = a1;
    g_static_cache.active_arena = 0;
    g_static_cache.completed_serial.store(0, std::memory_order_relaxed);
    g_static_cache.current_serial.store(0, std::memory_order_relaxed);
    g_static_cache.arena_full_logged = false;
    g_static_cache.stats_logged = false;
    g_static_cache.recycles = 0;
    g_static_cache.ready = true;
    log("nvn: write-watch static cache: 2 x %llu MiB ping-pong arenas ready (%llu MiB total, mem_type %u, %s)",
        (unsigned long long)cap_mb, (unsigned long long)(cap_mb * 2), mem_type,
        is_dev_local ? "DEVICE_LOCAL|HOST_VISIBLE (ReBAR)" : "HOST_VISIBLE|HOST_COHERENT");
}

inline void static_upload_cache_log() {
    auto& sc = g_static_cache;
    const uint64_t drains = g_ww_drains.load(std::memory_order_relaxed);
    if (!sc.ready && drains == 0) return;
    if (sc.stats_logged) return;
    sc.stats_logged = true;
    const uint64_t drain_ns = g_ww_drain_ns.load(std::memory_order_relaxed);
    const double avg_us = drains ? (double(drain_ns) / 1000.0) / double(drains) : 0.0;
    const uint64_t used_bytes = sc.arenas[0].head + sc.arenas[1].head;
    const uint64_t total_cap_mb = (sc.arenas[0].capacity + sc.arenas[1].capacity) >> 20;
    uint32_t tw_count = 0;
    uint64_t tw_hits = 0, tw_dirty = 0;
    nx::plat::write_watch_tex_stats(&tw_count, &tw_hits, &tw_dirty);
    log("nvn: write-watch static cache: %llu hits (%.2f MiB saved), %llu promotions (%.2f MiB / %llu MiB used), %llu dirty evictions, recycles=%llu, %llu ww drains (%llu dirty pages, avg %.2f us/drain, %u chunks, blacklisted_chunks=%u, syscalls_skipped=%llu, tex_watch=%u/%llu/%llu)",
        (unsigned long long)sc.hits, double(sc.hit_bytes) / double(1 << 20),
        (unsigned long long)sc.promotions, double(used_bytes) / double(1 << 20),
        (unsigned long long)total_cap_mb, (unsigned long long)sc.evictions,
        (unsigned long long)sc.recycles,
        (unsigned long long)drains,
        (unsigned long long)g_ww_dirty_pages.load(std::memory_order_relaxed),
        avg_us, nx::plat::write_watch_chunk_count(),
        nx::plat::write_watch_blacklisted_count(),
        (unsigned long long)nx::plat::write_watch_syscalls_skipped(),
        tw_count, (unsigned long long)tw_hits, (unsigned long long)tw_dirty);
}

inline void static_upload_cache_shutdown(VkDevice device) {
    static_upload_cache_log();
    std::lock_guard<std::mutex> lk(g_static_cache.mu);
    if (!g_static_cache.ready) return;
    destroy_static_cache_arena(device, g_static_cache.arenas[0]);
    destroy_static_cache_arena(device, g_static_cache.arenas[1]);
    g_static_cache.active_arena = 0;
    g_static_cache.ready = false;
}

inline bool static_upload_cache_lookup_or_promote(const uint8_t* p, uint64_t size, uint64_t padded,
                                                  uint64_t align, bool written_overlaps_now,
                                                  Upload& out_upload) {
    auto& sc = g_static_cache;
    if (!sc.ready || !p || size < kStaticMinSize || padded > kStaticMaxPadded || written_overlaps_now)
        return false;

    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    const uint32_t cur_ep = g_ww_submit_epoch.load(std::memory_order_relaxed);
    const uint32_t inv_ep = g_ww_invalidated_epoch.load(std::memory_order_relaxed);
    const uint32_t set_idx = static_cache_hash(p, size);
    const uint64_t eff_align = std::max<uint64_t>(align, 16);
    const uint64_t cur_ser = sc.current_serial.load(std::memory_order_relaxed);

    // Hot path: probe 2-way slots FIRST without mutex, region scan, or blacklist hash lookup.
    auto& ways = sc.slots[set_idx];
    for (int w = 0; w < 2; ++w) {
        StaticCacheEntry& e = ways[w];
        if (!e.valid || e.p != p || e.size != size || e.padded != padded) continue;
        auto& ea = sc.arenas[e.arena_idx];
        if (e.arena_gen != ea.arena_gen) {
            e.valid = false;
            continue;
        }
        if (eff_align && (e.offset % eff_align) != 0) continue;

        bool clean = false;
        if (e.upload_epoch > inv_ep) {
            if (e.chunk_idx != UINT16_MAX) {
                if (nx::plat::write_watch_chunk_fast_clean(e.chunk_idx, e.upload_epoch, cur_ep)) {
                    clean = true;
                } else if (nx::plat::write_watch_chunk_is_drained(e.chunk_idx, e.upload_epoch, cur_ep)) {
                    clean = ww_range_clean_since_no_cover_check(addr, size, e.upload_epoch);
                }
            } else if (nx::plat::write_watch_range_drained(addr, size, e.upload_epoch, cur_ep)) {
                clean = ww_range_clean_since_no_cover_check(addr, size, e.upload_epoch);
            }
        }
        if (clean) {
            ++sc.hits;
            sc.hit_bytes += padded;
            if (ea.last_used_frame < cur_ser) ea.last_used_frame = cur_ser;
            // ptr = nullptr ensures nobody can accidentally read WC VRAM on CPU.
            out_upload = {ea.buffer, e.offset, nullptr};
            return true;
        }
        e.valid = false;
        ++sc.evictions;
    }

    // Miss / promotion path: verify coverage & blacklist before tracking/promoting.
    if (!nx::plat::write_watch_covers(addr, size)) return false;
    if (nx::plat::write_watch_chunk_blacklisted(addr, size)) return false;

    // 2-submit clean promotion gate: only cache buffers untouched across 2+ submits.
    StaticCacheCandidate& cand = sc.cands[static_cand_hash(p, size)];
    if (cand.p != p || cand.size != size) {
        if (!nx::plat::write_watch_track_range(addr, size, cur_ep)) return false;
        cand = {p, size, cur_ep + 1};
        return false;
    }
    if (!nx::plat::write_watch_range_drained(addr, size, cand.first_seen_epoch, cur_ep) ||
        !ww_range_clean_since_no_cover_check(addr, size, cand.first_seen_epoch)) {
        if (!nx::plat::write_watch_track_range(addr, size, cur_ep)) return false;
        cand.first_seen_epoch = cur_ep + 1;
        return false;
    }
    if (cur_ep + 1 < cand.first_seen_epoch + 2) return false;

    uint32_t cur = sc.active_arena;
    auto* arena = &sc.arenas[cur];
    uint64_t off = (arena->head + eff_align - 1) & ~(eff_align - 1);
    if (off + padded > arena->capacity) {
        const uint32_t next = cur ^ 1u;
        auto& nb = sc.arenas[next];
        const uint64_t comp_ser = sc.completed_serial.load(std::memory_order_relaxed);
        if (cur_ser > 0 && comp_ser >= nb.last_used_frame) {
            ++nb.arena_gen;
            nb.head = 0;
            nb.last_used_frame = 0;
            sc.active_arena = next;
            ++sc.recycles;
            sc.arena_full_logged = false;
            cur = next;
            arena = &nb;
            off = 0;
            log("nvn: write-watch static cache recycled arena %u (recycles=%llu)",
                cur, (unsigned long long)sc.recycles);
        } else {
            if (!sc.arena_full_logged) {
                sc.arena_full_logged = true;
                log("nvn: write-watch static cache arenas busy (next last_used=%llu > completed=%llu): falling back to upload ring",
                    (unsigned long long)nb.last_used_frame, (unsigned long long)comp_ser);
            }
            return false;
        }
    }

    // Write-only copy into persistently mapped GPU buffer (zero CPU readbacks).
    std::memcpy(arena->mapped + off, p, size_t(size));
    if (padded > size) std::memset(arena->mapped + off + size, 0, size_t(padded - size));
    arena->head = off + padded;
    if (arena->last_used_frame < cur_ser) arena->last_used_frame = cur_ser;

    const uint16_t chunk_idx = nx::plat::write_watch_chunk_index_if_single(addr, size);
    StaticCacheEntry& dst = (!ways[0].valid || ways[0].arena_gen != sc.arenas[ways[0].arena_idx].arena_gen) ? ways[0]
                          : (!ways[1].valid || ways[1].arena_gen != sc.arenas[ways[1].arena_idx].arena_gen) ? ways[1]
                          : (ways[0].upload_epoch <= ways[1].upload_epoch ? ways[0] : ways[1]);
    dst = {p, size, padded, off, cur_ep + 1, arena->arena_gen, chunk_idx, uint8_t(cur), true};
    ++sc.promotions;
    cand = {};  // reset candidate slot after promotion

    out_upload = {arena->buffer, off, nullptr};
    return true;
}

}  // namespace nx::nvn
