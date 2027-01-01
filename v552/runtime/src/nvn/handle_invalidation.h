#pragma once

#include <cstddef>
#include <cstdint>

namespace nx::nvn {

struct HandleInvalidation {
    enum Kind : uint8_t { TexSlot, SamplerSlot, TextureObj, PoolAll };
    Kind kind = PoolAll;
    uint64_t a = 0;      // pool or texture/snapshot/kept key
    uint32_t b = 0;      // descriptor slot id (for TexSlot / SamplerSlot)
    uint64_t epoch = 0;  // incarnation epoch at or after which this invalidation applies
};

// Caller must hold exclusive objects_lock().
void handle_inv_push(HandleInvalidation::Kind kind, uint64_t a, uint32_t b, uint64_t epoch);

// Acquires shared objects_lock(). Drains only entries with epoch <= up_to_mark.
// Returns false on overflow (> max_out or > ring size), advancing last_seq only
// past entries with epoch <= up_to_mark so the caller can fall back to full flush.
bool handle_inv_drain(uint64_t& last_seq, uint64_t up_to_mark, HandleInvalidation* out, size_t max_out, size_t& count);

// Dedicated VB/IB upload hint epoch & 4096-bit 4 KiB page bloom filter (nvn_dedup.cpp).
extern uint64_t g_vb_ib_epoch;
void vb_ib_hint_mark_pages(const uint8_t* p, uint64_t size);
bool vb_ib_pages_may_overlap(uintptr_t begin, uint64_t size);

}  // namespace nx::nvn
