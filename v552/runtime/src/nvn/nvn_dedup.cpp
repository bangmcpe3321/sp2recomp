#include "cpu_replay_profile.h"
// Per-submit upload reuse (docs/nvn/DEBUG.md #30). A draw's buffers are copied from guest memory into the upload
// ring when it is replayed; the same camera block, scene constants and vertex buffers were copied again for every
// draw that bound them (~130 KB per draw, 50-70 MB per frame). Within one submit guest memory only changes through
// inline uniform updates (UpdateUniformBuffer, which invalidates what it overlaps) and compute results (ranges a
// dispatch writes are read from their written copy, nvn_written.cpp, and invalidated here): a copy made once can
// serve every later draw of the submit that binds the same bytes.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "nvn_draw_state.h"
#include "upload_range_filter.h"
#include "upload_node_resource.h"
#include "descriptor_input_memo.h"
#include "upload_cache_epoch.h"
#include "parallel_upload_prepare.h"
#include "upload_workload_trace.h"
#include "stream_upload_copy.h"
#include "upload_invalidation_bounds.h"
#include "cpu_upload_revalidation.h"
#include "nvn_parallel_replay.h"
#include "handle_invalidation.h"
#include "nvn_write_watch.h"

namespace nx::nvn {

bool upload_ring_is_uncached_wc();  // defined in nvn_frames.cpp

uint64_t g_vb_ib_epoch = 1;
namespace {
uint64_t g_vb_ib_page_bloom[64] = {};
bool g_vb_ib_bloom_all = false;
inline uint32_t vb_ib_page_bit(uintptr_t page) {
    return uint32_t(((page ^ (page >> 12)) * 0x9E3779B97F4A7C15ull) >> 52) & 4095u;
}
}  // namespace

void vb_ib_hint_mark_pages(const uint8_t* p, uint64_t size) {
    if (!p || !size) return;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(p);
    if (size - 1 > UINTPTR_MAX - begin) { g_vb_ib_bloom_all = true; return; }
    const uintptr_t first = begin >> 12;
    const uintptr_t last = (begin + size - 1) >> 12;
    if (last - first >= 1024) { g_vb_ib_bloom_all = true; return; }
    for (uintptr_t page = first; page <= last; ++page) {
        const uint32_t bit = vb_ib_page_bit(page);
        g_vb_ib_page_bloom[bit >> 6] |= 1ull << (bit & 63);
    }
}

bool vb_ib_pages_may_overlap(uintptr_t begin, uint64_t size) {
    if (g_vb_ib_bloom_all) return true;
    if (!size) return false;
    if (size - 1 > UINTPTR_MAX - begin) return true;
    const uintptr_t first = begin >> 12;
    const uintptr_t last = (begin + size - 1) >> 12;
    if (last - first >= 1024) return true;
    for (uintptr_t page = first; page <= last; ++page) {
        const uint32_t bit = vb_ib_page_bit(page);
        if (g_vb_ib_page_bloom[bit >> 6] & (1ull << (bit & 63))) return true;
    }
    return false;
}

}  // namespace nx::nvn

namespace nx::nvn::replay {

namespace {

struct Entry {
    uint64_t size = 0, padded = 0;
    Upload upload;
};

// Single-page fast-path wrapper for the submit's monotone page filter.
class FastUploadRangeFilter {
    static constexpr unsigned PageShift = 12, BitCount = 1u << 17;
    std::array<uint64_t, BitCount / 64> bits_{};
    bool unknown_ = false;
    static unsigned bit(uintptr_t page) {
        return unsigned((page ^ (page >> 17)) * 0x9e3779b97f4a7c15ull) & (BitCount - 1);
    }
public:
    void reset() { bits_.fill(0); unknown_ = false; }
    inline void add(uintptr_t begin, uint64_t size) {
        if (!size) return;
        if (size - 1 > UINTPTR_MAX - begin) { unknown_ = true; return; }
        const uintptr_t first = begin >> PageShift, last = (begin + size - 1) >> PageShift;
        if (first == last) {
            const unsigned at = bit(first);
            bits_[at >> 6] |= uint64_t(1) << (at & 63);
            return;
        }
        if (last - first >= 16384) { unknown_ = true; return; }
        for (uintptr_t page = first;; ++page) {
            const unsigned at = bit(page);
            bits_[at >> 6] |= uint64_t(1) << (at & 63);
            if (page == last) break;
        }
    }
    bool may_overlap(uintptr_t begin, uint64_t size) const {
        if (!size) return false;
        if (unknown_ || size - 1 > UINTPTR_MAX - begin) return true;
        const uintptr_t first = begin >> PageShift, last = (begin + size - 1) >> PageShift;
        if (first == last) {
            const unsigned at = bit(first);
            return (bits_[at >> 6] & (uint64_t(1) << (at & 63))) != 0;
        }
        if (last - first >= 256) return true;
        for (uintptr_t page = first;; ++page) {
            const unsigned at = bit(page);
            if (bits_[at >> 6] & (uint64_t(1) << (at & 63))) return true;
            if (page == last) break;
        }
        return false;
    }
};

// Direct-mapped front cache in front of the flat exact-address table: retains
// canonical snapshot plus the last incompatible padded variant at that address.
struct Front {
    const uint8_t* p = nullptr;
    uint64_t generation = 0;
    Entry entry;
    Entry alternate;
};
constexpr size_t kFrontSlots = 4096;
constexpr size_t kFrontMask = kFrontSlots - 1;
Front g_front[kFrontSlots];
uint64_t g_generation = 1;
inline Front& front_of(const uint8_t* p) {
    return g_front[(uintptr_t(p) >> 4 ^ uintptr_t(p) >> 14) & kFrontMask];
}

// Flat open-addressed exact-address table (O(1) lookup/insert, zero heap nodes).
constexpr uint32_t kExactSlots = 32768;
constexpr uint32_t kExactMask = kExactSlots - 1;
constexpr uint32_t kExactMaxUsed = (kExactSlots * 3) / 4;  // 24576

struct ExactSlot {
    const uint8_t* p = nullptr;
    uint64_t generation = 0;
    Entry entry;
    bool alive = false;
};

ExactSlot g_exact[kExactSlots];
uint32_t g_exact_used = 0;
uint32_t g_live_count = 0;

inline uint32_t exact_hash(const uint8_t* p) {
    const uint64_t x = reinterpret_cast<uintptr_t>(p) >> 4;
    return uint32_t(((x ^ (x >> 17)) * 0x9e3779b97f4a7c15ull) >> (64 - 15));
}

// 4 KiB page-bucket index for O(1) dedup_invalidate_impl().
constexpr uint32_t kPageBuckets = 16384;
constexpr uint32_t kPageMask = kPageBuckets - 1;

struct PageHead {
    uint32_t head = UINT32_MAX;
    uint64_t generation = 0;
};

PageHead g_page_heads[kPageBuckets];

struct PageNode {
    uint32_t slot;
    uint32_t next;
};

std::vector<PageNode> g_page_nodes;
std::vector<uint32_t> g_large_slots;  // entries spanning >= 16 pages (>= 64 KiB)

inline uint32_t page_hash(uintptr_t page) {
    return uint32_t(((page ^ (page >> 14)) * 0x9e3779b97f4a7c15ull) >> (64 - 14)) & kPageMask;
}

inline void link_slot_pages(uint32_t slot, const uint8_t* p, uint64_t size) {
    if (!size) return;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(p);
    if (size - 1 > UINTPTR_MAX - begin) {
        g_large_slots.push_back(slot);
        return;
    }
    const uintptr_t first_page = begin >> 12;
    const uintptr_t last_page = (begin + size - 1) >> 12;
    if (last_page - first_page < 16) {
        if (g_page_nodes.capacity() < 65536) g_page_nodes.reserve(65536);
        for (uintptr_t pg = first_page;; ++pg) {
            PageHead& h = g_page_heads[page_hash(pg)];
            const uint32_t next = (h.generation == g_generation) ? h.head : UINT32_MAX;
            h.head = uint32_t(g_page_nodes.size());
            h.generation = g_generation;
            g_page_nodes.push_back({slot, next});
            if (pg == last_page) break;
        }
    } else {
        g_large_slots.push_back(slot);
    }
}

inline uint32_t exact_find_live(const uint8_t* p) {
    const uint32_t h = exact_hash(p);
    for (uint32_t n = 0; n < kExactSlots; ++n) {
        const uint32_t idx = (h + n) & kExactMask;
        const ExactSlot& s = g_exact[idx];
        if (s.generation != g_generation) return UINT32_MAX;
        if (s.alive && s.p == p) return idx;
    }
    return UINT32_MAX;
}

FastUploadRangeFilter g_range_filter;
uint64_t g_saved = 0, g_copied = 0;
uint64_t g_invalidate_calls = 0, g_invalidate_visits = 0;
uint64_t g_invalidation_bounds_tightened = 0;
uint64_t g_cpu_revalidation_checks = 0, g_cpu_revalidation_retained = 0, g_cpu_revalidation_bytes = 0;
// Diagnostic only. A later write may erase a retained snapshot before use.
// Track one pending 64 KiB source, counting only its first full canonical hit.
// Interleaved sources can undercount. Never use this to decide cache validity.
const uint8_t* g_pending_uniform_block = nullptr;
uint64_t g_revalidated_block_hits = 0;
inline void note_canonical_hit(const uint8_t* p, uint64_t size) {
    if (size == 65536 && p == g_pending_uniform_block) {
        ++g_revalidated_block_hits;
        g_pending_uniform_block = nullptr;
    }
}
uint64_t g_invalidate_rejected = 0, g_subrange_hits = 0;
uint64_t g_alternate_hits = 0, g_canonical_preserved = 0;
// Read-only empty bindings may share an immutable zero upload during a submit.
// This borrows ring storage, just like ordinary copied data; every ring reset
// invalidates it through dedup_reset. Writable bindings still allocate privately.
Upload g_zero_upload{};
uint64_t g_zero_capacity = 0;
uint64_t g_zero_requests = 0, g_zero_reuses = 0, g_zero_fill_bytes = 0, g_zero_saved_bytes = 0;
uint64_t g_position_hits = 0;
uint64_t g_lookup_rescues = 0, g_lookup_hinted_inserts = 0, g_lookup_reset_fallbacks = 0;
uint64_t g_lookup_requests = 0;

void flush_lookup_tables() {
    if (++g_generation == 0) {
        std::memset(g_exact, 0, sizeof(g_exact));
        std::memset(g_page_heads, 0, sizeof(g_page_heads));
        std::memset(g_front, 0, sizeof(g_front));
        g_generation = 1;
    }
    g_exact_used = 0;
    g_live_count = 0;
    g_page_nodes.clear();
    g_large_slots.clear();
    g_range_filter.reset();
    g_pending_uniform_block = nullptr;
}

bool upload_reuse_disabled() { static const bool off = std::getenv("NX_NO_DEDUP") != nullptr; return off; }

}  // namespace

inline Upload dedup_upload_impl(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    CpuReplayScope detail_scope(CpuReplayStage::UploadReuse);
    const bool off = upload_reuse_disabled();
    if (!p || !size) {
        ++g_zero_requests;
        if (!off && padded && padded <= g_zero_capacity && align && g_zero_upload.offset % align == 0) {
            ++g_zero_reuses; g_zero_saved_bytes += padded;
            return g_zero_upload;
        }
        Upload u = upload_alloc(padded, align);
        nx::nvn::prepare_dedup_upload_bytes(u.ptr, nullptr, 0, padded);
        g_zero_fill_bytes += padded;
        // upload_alloc may have called dedup_reset while rotating the ring.
        // Publish only after allocation and initialization have completed.
        if (!off && padded) { g_zero_upload = u; g_zero_capacity = padded; }
        return u;
    }
    Front& f = front_of(p);
    auto compatible = [&](const Entry& candidate) {
        return candidate.size >= size && candidate.padded >= padded &&
            (padded == size || candidate.size == size) && candidate.upload.offset % align == 0;
    };
    const Entry* e = nullptr;
    if (!off && f.generation == g_generation && f.p == p) {
        if (compatible(f.entry)) { note_canonical_hit(p, size); g_saved += padded; return f.entry.upload; }
        if (compatible(f.alternate)) { g_saved += padded; ++g_alternate_hits; return f.alternate.upload; }
        e = &f.entry;  // canonical source span; both cached variants were incompatible
    } else if (!off) {
        const uint32_t slot = exact_find_live(p);
        if (slot != UINT32_MAX) {
            const Entry& cached = g_exact[slot].entry;
            f = {p, g_generation, cached, {}};
            e = &f.entry;
            ++g_lookup_rescues;
        }
    }
    // PATCH-UPLOAD-PREFIX-REUSE: a smaller draw can read an existing copied prefix.
    // Preserve zero padding: a larger source payload cannot stand in for bytes
    // that this request requires to be zero. No new assumptions about guest writes.
    if (e && compatible(*e)) {
        note_canonical_hit(p, size);
        g_saved += padded;
        return e->upload;
    }
    const uint64_t before_allocation = g_generation;
    const uint64_t before_epoch = nx::nvn::g_descriptor_input_epoch;
    Upload u{};
    const bool from_static_cache = (size >= 256) && nx::nvn::static_upload_cache_lookup_or_promote(
        p, size, padded, align, written_overlaps(p, size), u);
    if (!from_static_cache) {
        u = upload_alloc(padded, align);
        if (nx::nvn::batch_upload_copy_enabled() &&
            padded <= 65536 && nx::nvn::parallel_upload_range_safe(u.ptr, p, size, padded))
            nx::nvn::batch_upload_enqueue(u.ptr, p, size, padded);
        else
            nx::nvn::prepare_dedup_upload_bytes(u.ptr, p, size, padded);
    }
    const Entry fresh{size, padded, u};
    if (before_allocation != g_generation || before_epoch != nx::nvn::g_descriptor_input_epoch)
        ++g_lookup_reset_fallbacks;

    // Allocation can reset the ring/cache via dedup_reset(); always probe after upload_alloc returns.
    uint32_t slot = UINT32_MAX;
    uint32_t first_tombstone = UINT32_MAX;
    const uint32_t h = exact_hash(p);
    for (uint32_t n = 0; n < kExactSlots; ++n) {
        const uint32_t idx = (h + n) & kExactMask;
        ExactSlot& s = g_exact[idx];
        if (s.generation != g_generation) {
            slot = (first_tombstone != UINT32_MAX) ? first_tombstone : idx;
            break;
        }
        if (s.alive) {
            if (s.p == p) { slot = idx; break; }
        } else if (first_tombstone == UINT32_MAX) {
            first_tombstone = idx;
        }
    }
    if (slot == UINT32_MAX) slot = first_tombstone;

    bool inserted = false;
    if (slot == UINT32_MAX || !(g_exact[slot].generation == g_generation && g_exact[slot].alive && g_exact[slot].p == p)) {
        if (slot == UINT32_MAX || (g_exact[slot].generation != g_generation && g_exact_used >= kExactMaxUsed)) {
            // Flush ONLY the lookup tables; do NOT reset the Vulkan upload ring or break prior Upload slices.
            flush_lookup_tables();
            slot = h;
        }
        inserted = true;
    }

    Entry alternate{};
    ExactSlot& dst = g_exact[slot];
    if (inserted) {
        if (dst.generation != g_generation) ++g_exact_used;
        dst.p = p;
        dst.generation = g_generation;
        dst.entry = fresh;
        dst.alive = true;
        ++g_live_count;
        link_slot_pages(slot, p, size);
    } else {
        const Entry& previous = dst.entry;
        if (previous.size > size || (previous.size == size && previous.padded > padded)) {
            alternate = fresh;
            ++g_canonical_preserved;
        } else {
            const uint64_t old_size = previous.size;
            if (p == g_pending_uniform_block) g_pending_uniform_block = nullptr;
            dst.entry = fresh;
            if (size > old_size) link_slot_pages(slot, p, size);
        }
    }
    g_range_filter.add(reinterpret_cast<uintptr_t>(p), size);
    f = {p, g_generation, dst.entry, alternate};
    if (from_static_cache) g_saved += padded;
    else g_copied += padded;
    return u;
}

Upload dedup_upload(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    UploadWorkloadRequest trace_request(p, size, padded, align);
    ++g_lookup_requests;
    return dedup_upload_impl(p, size, padded, align);
}

void dedup_reset() {
    nx::nvn::batch_upload_flush();
    g_pending_uniform_block = nullptr;
    upload_workload_event(2);
    descriptor_input_barrier();
    nx::nvn::upload_cache_barrier();
    ++nx::nvn::g_vb_ib_epoch;
    std::memset(nx::nvn::g_vb_ib_page_bloom, 0, sizeof(nx::nvn::g_vb_ib_page_bloom));
    nx::nvn::g_vb_ib_bloom_all = false;
    flush_lookup_tables();
    g_zero_upload = {};
    g_zero_capacity = 0;
    g_lookup_requests = 0;
}

uint64_t dedup_generation() { return g_generation; }

void dedup_invalidate_impl(const uint8_t* p, uint64_t size, bool revalidate) {
    nx::nvn::batch_upload_flush();
    upload_workload_event(3, p, size);
    descriptor_input_barrier();  // conservative even for disjoint/empty invalidations
    if (p && size) nx::nvn::ww_mark_dirty(p, size);
    if (!p || !size || g_live_count == 0) return;
    ++g_invalidate_calls;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(p);
    if (!g_range_filter.may_overlap(begin, size)) { ++g_invalidate_rejected; return; }
    const bool overflow = size - 1 > UINTPTR_MAX - begin;
    size_t compare_budget = nx::nvn::kCpuUploadRevalidationBudget;
    bool any_erased = false;

    auto check_slot = [&](uint32_t slot) {
        ExactSlot& s = g_exact[slot];
        if (s.generation != g_generation || !s.alive) return;
        ++g_invalidate_visits;
        const uintptr_t addr = reinterpret_cast<uintptr_t>(s.p);
        // Overflow-safe exact overlap test for [addr, addr + s.entry.size) and [begin, begin + size).
        if ((addr >= begin && size <= addr - begin) ||
            (begin >= addr && s.entry.size <= begin - addr)) {
            return;
        }
        // For a completed CPU write only, a byte-identical affected span leaves
        // this immutable snapshot valid. Ordinary/GPU invalidations never enter
        // this path. Compare only payload bytes, with a bounded per-call budget;
        // larger/unknown cases retain the original erase.
        if (revalidate && !overflow && s.entry.upload.ptr && !nx::nvn::upload_ring_is_uncached_wc()) {
            const uintptr_t lo = std::max(begin, addr);
            const uint64_t offset = lo - addr, source_offset = lo - begin;
            if (offset < s.entry.size && source_offset < size) {
                const uint64_t bytes = std::min(s.entry.size - offset, size - source_offset);
                if (bytes <= compare_budget) {
                    compare_budget -= size_t(bytes);
                    ++g_cpu_revalidation_checks;
                    g_cpu_revalidation_bytes += bytes;
                    if (!std::memcmp(s.entry.upload.ptr + offset, p + source_offset, size_t(bytes))) {
                        if (s.entry.size == 65536) g_pending_uniform_block = s.p;
                        ++g_cpu_revalidation_retained;
                        return;
                    }
                }
            }
        }
        if (s.p == g_pending_uniform_block) g_pending_uniform_block = nullptr;
        Front& f = front_of(s.p);
        if (f.generation == g_generation && f.p == s.p) f.generation = 0;
        s.alive = false;
        --g_live_count;
        any_erased = true;
    };

    if (!overflow) {
        const uintptr_t first_page = begin >> 12;
        const uintptr_t last_page = (begin + size - 1) >> 12;
        if (last_page - first_page < 256) {
            for (uintptr_t pg = first_page;; ++pg) {
                const PageHead& h = g_page_heads[page_hash(pg)];
                if (h.generation == g_generation) {
                    for (uint32_t node_idx = h.head; node_idx != UINT32_MAX;) {
                        const PageNode& node = g_page_nodes[node_idx];
                        check_slot(node.slot);
                        node_idx = node.next;
                    }
                }
                if (pg == last_page) break;
            }
            for (uint32_t slot : g_large_slots) check_slot(slot);
        } else {
            for (uint32_t i = 0; i < kExactSlots; ++i) check_slot(i);
        }
    } else {
        for (uint32_t i = 0; i < kExactSlots; ++i) check_slot(i);
    }

    if (any_erased) {
        nx::nvn::upload_cache_barrier();
        if (nx::nvn::vb_ib_pages_may_overlap(begin, size)) ++nx::nvn::g_vb_ib_epoch;
    }
}

void dedup_invalidate(const uint8_t* p, uint64_t size) { dedup_invalidate_impl(p, size, false); }
// Caller must prove that this completed CPU write is disjoint from GPU-written
// ranges. Unknown writes and all GPU writers use dedup_invalidate instead.
void dedup_cpu_invalidate(const uint8_t* p, uint64_t size) {
    dedup_invalidate_impl(p, size, nx::nvn::cpu_upload_revalidation_on());
}

// c[0], the NVN driver's constants, as far as shaders read them (docs/nvn/TRANSLATOR.md): buffer descriptors
// {u64 GPU address; u32 size} of what is bound, which compute shaders search to find the buffer an address falls in
// (they wrote garbage with a zero table), and the maximum point size.
std::array<uint8_t, 0x1000> driver_constants(ShaderStage stage, int st) {
    std::array<uint8_t, 0x1000> c0{};
    auto put = [&](uint32_t at, const Range& r) {
        if (at + 12 > c0.size()) return;
        std::memcpy(c0.data() + at, &r.address, 8);
        uint32_t size = uint32_t(std::min<uint64_t>(r.size, 0xFFFFFFFFu));
        std::memcpy(c0.data() + at + 8, &size, 4);
    };
    if (stage == ShaderStage::Compute) {
        for (int n = 0; n < 16; n++) put(0x210 + 0x10 * n, g_state.uniforms[st][n]);
        for (int n = 0; n < 16; n++) put(0x310 + 0x10 * n, g_state.storage[st][n]);
    } else {
        int hw = stage == ShaderStage::Fragment ? 4 : 0;  // Maxwell stage numbers: vertex 0, fragment 4
        for (int n = 0; n < 16; n++) put(0x110 + 0x100 * hw + 0x10 * n, g_state.storage[st][n]);
        float max_point = 64.0f;
        std::memcpy(c0.data() + 0x610, &max_point, 4);
    }
    return c0;
}

void upload_lookup_log() {
    if (nx::nvn::cpu_upload_revalidation_on())
        log("nvn: CPU upload revalidation: %llu checked spans, %llu byte-identical snapshots retained, %.2f MiB compared, %llu subsequent full 64 KiB hits (single-source tracker); 4 KiB per-write budget; epochs and GPU-written exclusions retained",
            (unsigned long long)g_cpu_revalidation_checks, (unsigned long long)g_cpu_revalidation_retained,
            double(g_cpu_revalidation_bytes) / (1 << 20), (unsigned long long)g_revalidated_block_hits);
    if (std::getenv("NX_RENDER_STATS"))
        log("nvn: upload flat exact table: %llu exact table hits, %llu reset fallbacks, %zu KiB exact + %zu KiB page heads; %u slots used, %u live",
            (unsigned long long)g_lookup_rescues, (unsigned long long)g_lookup_reset_fallbacks,
            sizeof(g_exact) / 1024, sizeof(g_page_heads) / 1024, g_exact_used, g_live_count);
    g_lookup_rescues = g_lookup_hinted_inserts = g_lookup_reset_fallbacks = 0;
}

#ifdef NX_PIPELINE_PREPARATION_FIXTURE
uint64_t upload_position_fixture_hits() { return g_position_hits; }
uint64_t upload_invalidation_bounds_fixture_hits() { return g_invalidation_bounds_tightened; }
#endif

void dedup_log() {
    upload_lookup_log();
    if (g_copied + g_saved)
        log("nvn: uploads copied %.1f MB, reused %.1f MB", double(g_copied) / 1e6, double(g_saved) / 1e6);
    if (g_invalidate_calls && std::getenv("NX_RENDER_STATS"))
        log("nvn: upload invalidation: %llu updates, %llu cached ranges examined",
            (unsigned long long)g_invalidate_calls, (unsigned long long)g_invalidate_visits);
    if (std::getenv("NX_RENDER_STATS"))
        log("nvn: upload range reuse: %llu contained requests, %llu disjoint invalidations skipped; filter %zu KiB fixed",
            (unsigned long long)g_subrange_hits, (unsigned long long)g_invalidate_rejected, sizeof g_range_filter / 1024);
    g_subrange_hits = g_invalidate_rejected = 0;
    g_invalidate_calls = g_invalidate_visits = 0;
    if (g_zero_requests && std::getenv("NX_RENDER_STATS"))
        log("nvn: read-only zero uploads: %llu requests, %llu shared, %.2f MiB filled, %.2f MiB avoided",
            (unsigned long long)g_zero_requests, (unsigned long long)g_zero_reuses,
            double(g_zero_fill_bytes) / (1 << 20), double(g_zero_saved_bytes) / (1 << 20));
    g_zero_requests = g_zero_reuses = g_zero_fill_bytes = g_zero_saved_bytes = 0;
    if (std::getenv("NX_RENDER_STATS"))
        log("nvn: upload snapshot variants: %llu padded-front hits, %llu larger payloads preserved; extra fixed metadata %zu KiB",
            (unsigned long long)g_alternate_hits, (unsigned long long)g_canonical_preserved,
            sizeof(Entry) * kFrontSlots / 1024);
    g_alternate_hits = g_canonical_preserved = 0;
    g_copied = g_saved = 0;
}

}  // namespace nx::nvn::replay
