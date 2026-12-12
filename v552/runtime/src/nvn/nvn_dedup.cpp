#include "cpu_replay_profile.h"
// Per-submit upload reuse (docs/nvn/DEBUG.md #30). A draw's buffers are copied from guest memory into the upload
// ring when it is replayed; the same camera block, scene constants and vertex buffers were copied again for every
// draw that bound them (~130 KB per draw, 50-70 MB per frame). Within one submit guest memory only changes through
// inline uniform updates (UpdateUniformBuffer, which invalidates what it overlaps) and compute results (ranges a
// dispatch writes are read from their written copy, nvn_written.cpp, and invalidated here): a copy made once can
// serve every later draw of the submit that binds the same bytes.
#include <algorithm> // PATCH-UPLOAD-INVALIDATION-RANGE
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory_resource>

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

namespace nx::nvn::replay {

namespace {

struct Entry {
    uint64_t size = 0, padded = 0;
    Upload upload;
};
// By host address; several sizes of one address are rare, so the latest one is kept.
// Recycle same-sized map nodes within this submit instead of sending every
// insertion/erasure to the system heap. Reset the fixed ~520 KiB metadata pool
// after clearing the map; overflow nodes use the original system allocator.
// Upload storage and its submission lifetime are completely independent.
UploadNodeResource g_copy_nodes;
std::pmr::map<const uint8_t*, Entry> g_copies{&g_copy_nodes};
uint64_t g_saved = 0, g_copied = 0;
uint64_t g_largest_copy = 0; // PATCH-UPLOAD-INVALIDATION-RANGE: conservative until submit reset
uint64_t g_invalidate_calls = 0, g_invalidate_visits = 0;
UploadRangeFilter g_range_filter;
UploadInvalidationBounds g_invalidation_bounds;
uint64_t g_invalidation_bounds_tightened=0;
uint64_t g_cpu_revalidation_checks=0,g_cpu_revalidation_retained=0,g_cpu_revalidation_bytes=0;
// Diagnostic only. A later write may erase a retained snapshot before use.
// Track one pending 64 KiB source, counting only its first full canonical hit.
// Interleaved sources can undercount. Never use this to decide cache validity.
const uint8_t* g_pending_uniform_block=nullptr;
uint64_t g_revalidated_block_hits=0;
inline void note_canonical_hit(const uint8_t* p,uint64_t size){
    if(size==65536 && p==g_pending_uniform_block){
        ++g_revalidated_block_hits;
        g_pending_uniform_block=nullptr;
    }
}
uint64_t g_invalidate_rejected=0,g_subrange_hits=0;
uint64_t g_alternate_hits=0,g_canonical_preserved=0;
// Read-only empty bindings may share an immutable zero upload during a submit.
// This borrows ring storage, just like ordinary copied data; every ring reset
// invalidates it through dedup_reset. Writable bindings still allocate privately.
Upload g_zero_upload{};
uint64_t g_zero_capacity=0;
uint64_t g_zero_requests=0,g_zero_reuses=0,g_zero_fill_bytes=0,g_zero_saved_bytes=0;


// In front of the map (a tree walk per bound buffer of every draw, and most are hits): a slot per address hash with a
// canonical snapshot plus the last incompatible padded variant at that address. The map retains the largest
// source payload: alternating smaller zero-padded bindings must not displace a reusable larger copy. Every
// variant reads a subset of the canonical source interval, so its exact invalidation clears both front entries.
struct Front {
    const uint8_t* p = nullptr;
    uint64_t generation = 0;
    Entry entry;
    Entry alternate;
};
Front g_front[1024];
uint64_t g_generation = 1;
Front& front_of(const uint8_t* p) { return g_front[(uintptr_t(p) >> 4 ^ uintptr_t(p) >> 14) & 1023]; }
bool upload_position_hint_on(){
    static const bool on=[](){const char* e=std::getenv("NX_UPLOAD_POSITION_HINT");return e&&e[0]=='1';}();
    return on;
}
uint64_t g_position_hits=0;
// Keep optional positions separate so the hot front entries retain their
// original size/layout. Full key/generation checks precede any iterator use;
// erasure invalidates a matching position before returning its node to the pool.
struct FrontPosition {decltype(g_copies)::iterator at{};const uint8_t* p=nullptr;uint64_t generation=0;};
FrontPosition g_front_positions[1024];
FrontPosition& position_of(const uint8_t* p){return g_front_positions[(uintptr_t(p)>>4^uintptr_t(p)>>14)&1023];}
void position_store(const uint8_t* p,decltype(g_copies)::iterator at){
    if(upload_position_hint_on())position_of(p)={at,p,g_generation};
}

// Bounded exact-address index into the original ordered cache. It owns neither
// snapshots nor nodes; erase invalidates its pointer before releasing the node.
// Admit only after an existing ordered-cache lookup, not on first-use copies.
// Canonical entries only: the original padded-front replacement policy stays.
struct UploadLookup {const uint8_t* p=nullptr;const Entry* entry=nullptr;uint64_t generation=0;};
UploadLookup g_upload_lookup[8192];
uint64_t g_lookup_rescues=0,g_lookup_hinted_inserts=0,g_lookup_reset_fallbacks=0;
uint64_t g_lookup_requests=0;
bool upload_lookup_fastpath_on(){
    static const bool on=[](){const char* e=std::getenv("NX_UPLOAD_LOOKUP_FASTPATH");return e&&e[0]=='1';}();
    return on;
}
bool upload_reuse_disabled(){static const bool off=std::getenv("NX_NO_DEDUP")!=nullptr;return off;}
size_t upload_lookup_bucket(const uint8_t* p){
    const uint64_t a=reinterpret_cast<uintptr_t>(p)>>4;
    return size_t(((a^(a>>17))*0x9e3779b97f4a7c15ull)>>(64-13));
}
const Entry* upload_lookup_find(const uint8_t* p){
    const size_t first=upload_lookup_bucket(p);
    for(size_t n=0;n<8;++n){const auto& slot=g_upload_lookup[(first+n)&8191];
        if(slot.generation!=g_generation)return nullptr;
        if(slot.entry&&slot.p==p)return slot.entry;
    }
    return nullptr; // missing/crowded keys retain the ordered-cache path
}
void upload_lookup_store(const uint8_t* p,const Entry* entry){
    const size_t first=upload_lookup_bucket(p);
    for(size_t n=0;n<8;++n){auto& slot=g_upload_lookup[(first+n)&8191];
        if(slot.generation!=g_generation||!slot.entry||slot.p==p){slot={p,entry,g_generation};return;}
    }
}
void upload_lookup_forget(const uint8_t* p){
    const size_t first=upload_lookup_bucket(p);
    for(size_t n=0;n<8;++n){auto& slot=g_upload_lookup[(first+n)&8191];
        // Preserve the occupied generation as a tombstone: later colliding
        // keys must remain reachable after this node has been erased.
        if(slot.generation==g_generation&&slot.p==p)slot.entry=nullptr;
    }
}

}  // namespace

template<bool fast>
[[gnu::always_inline]] inline Upload dedup_upload_impl(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    CpuReplayScope detail_scope(CpuReplayStage::UploadReuse);
    const bool off = !fast&&upload_reuse_disabled(); // disabled reuse keeps the original fresh-copy path
    if (!p || !size) {
        ++g_zero_requests;
        if (!off && padded && padded <= g_zero_capacity && align && g_zero_upload.offset % align == 0) {
            ++g_zero_reuses;g_zero_saved_bytes+=padded;
            return g_zero_upload;
        }
        Upload u = upload_alloc(padded, align);
        nx::nvn::prepare_dedup_upload_bytes(u.ptr,nullptr,0,padded);
        g_zero_fill_bytes+=padded;
        // upload_alloc may have called dedup_reset while rotating the ring.
        // Publish only after allocation and initialization have completed.
        if (!off && padded) {g_zero_upload=u;g_zero_capacity=padded;}
        return u;
    }
    Front& f = front_of(p);
    const Entry* e = nullptr;
    auto compatible = [&](const Entry& candidate) {
        return candidate.size >= size && candidate.padded >= padded &&
            (padded == size || candidate.size == size) && candidate.upload.offset % align == 0;
    };
    auto lower=g_copies.end();bool searched=false;
    const bool indexed=fast;
    if(indexed&&(f.generation!=g_generation||f.p!=p)){
        if(const Entry* cached=upload_lookup_find(p)){
            f={p,g_generation,*cached,{}};++g_lookup_rescues;
        }
    }
    if (!off && f.generation == g_generation && f.p == p) {
        if (compatible(f.entry)) {note_canonical_hit(p,size);g_saved+=padded;return f.entry.upload;}
        if (compatible(f.alternate)) {g_saved+=padded;++g_alternate_hits;return f.alternate.upload;}
        e = &f.entry;  // canonical source span; both cached variants were incompatible
        if(indexed&&upload_position_hint_on()){
            // Erasure invalidates this front's generation before freeing its
            // node. Other map insertions/erasures cannot move a retained node.
            const auto& position=position_of(p);
            if(position.generation==g_generation&&position.p==p){lower=position.at;searched=true;++g_position_hits;}
        }
    } else if(!off){
        lower=g_copies.lower_bound(p);searched=true;
        if(lower!=g_copies.end()&&lower->first==p){
            f={p,g_generation,lower->second,{}};
            position_store(p,lower);
            if(indexed)upload_lookup_store(p,&lower->second);
            e = &f.entry;
        }
    }
    // PATCH-UPLOAD-PREFIX-REUSE: a smaller draw can read an existing copied prefix.
    // Preserve zero padding: a larger source payload cannot stand in for bytes
    // that this request requires to be zero. No new assumptions about guest writes.
    if (e && compatible(*e)) {
        note_canonical_hit(p,size);
        g_saved += padded;
        return e->upload;
    }
    if(!off){
        // Exact-address requests are handled above. The immediately preceding
        // snapshot may also contain this entire request. Never substitute
        // source data for required zeros or return an unaligned buffer offset.
        if(!searched){lower=g_copies.lower_bound(p);searched=true;}
        auto before=lower;
        if(before!=g_copies.begin()){
            --before;
            const uintptr_t base=reinterpret_cast<uintptr_t>(before->first),address=reinterpret_cast<uintptr_t>(p);
            const auto& containing=before->second;
            const uint64_t offset=address-base;
            if(offset && offset<=containing.size && size<=containing.size-offset &&
               offset<=containing.padded && padded<=containing.padded-offset &&
               (padded==size || size==containing.size-offset) &&
               offset<=UINT64_MAX-containing.upload.offset && (containing.upload.offset+offset)%align==0){
                ++g_subrange_hits;g_saved+=padded;
                // Do not add alias cache entries: retaining the original source
                // interval makes its existing exact invalidation sufficient.
                return {containing.upload.buffer,containing.upload.offset+offset,containing.upload.ptr+offset};
            }
        }
    }
    const uint64_t before_allocation=g_generation;
    const uint64_t before_epoch=nx::nvn::g_descriptor_input_epoch;
    Upload u = upload_alloc(padded, align);
    nx::nvn::prepare_dedup_upload_bytes(u.ptr,p,size,padded);
    const Entry fresh{size,padded,u};
    // Allocation can reset the ring/cache: establish canonical ownership only
    // after upload_alloc returns, guarded by the index generation below.
    // Allocation can reset the ring or retire a write-back that invalidates
    // cached ranges. Require both generation and descriptor epoch to match;
    // never inspect the old iterator after either kind of mutation.
    decltype(g_copies)::iterator at;
    bool inserted;
    if(indexed&&searched&&before_allocation==g_generation&&before_epoch==nx::nvn::g_descriptor_input_epoch){
        inserted=lower==g_copies.end()||lower->first!=p;
        at=inserted?g_copies.emplace_hint(lower,p,fresh):lower;
        ++g_lookup_hinted_inserts;
    }else{
        auto result=g_copies.try_emplace(p,fresh);at=result.first;inserted=result.second;
        if(fast&&(before_allocation!=g_generation||before_epoch!=nx::nvn::g_descriptor_input_epoch))++g_lookup_reset_fallbacks;
    }
    Entry alternate{};
    if (!inserted) {
        const auto& previous=at->second;
        if (previous.size > size || (previous.size == size && previous.padded > padded)) {
            alternate=fresh;++g_canonical_preserved;
        } else {
            if(p==g_pending_uniform_block)g_pending_uniform_block=nullptr;
            at->second=fresh;
        }
    }
    g_range_filter.add(reinterpret_cast<uintptr_t>(p),size);
    if(upload_invalidation_bounds_on())g_invalidation_bounds.add(reinterpret_cast<uintptr_t>(p),size);
    g_largest_copy = std::max(g_largest_copy, size); // PATCH-UPLOAD-INVALIDATION-RANGE
    f={p,g_generation,at->second,alternate};
    // First-use/copy-heavy streams do not need positions for every new node.
    // Learn one only after revisiting its exact address with another variant.
    if(!inserted)position_store(p,at);
    g_copied += padded;
    return u;
}

Upload dedup_upload(const uint8_t* p,uint64_t size,uint64_t padded,uint64_t align){
    UploadWorkloadRequest trace_request(p,size,padded,align);
    if(upload_lookup_fastpath_on()&&!upload_reuse_disabled()){
        ++g_lookup_requests;
        // Keep the original specialization for first-use/copy-heavy requests.
        // Warmed submissions with repeated keys can amortize the exact index.
        if(g_lookup_requests>=64&&g_copies.size()<g_lookup_requests/2)
            return dedup_upload_impl<true>(p,size,padded,align);
    }
    return dedup_upload_impl<false>(p,size,padded,align);
}

void dedup_reset() { g_pending_uniform_block=nullptr;upload_workload_event(2);descriptor_input_barrier();nx::nvn::upload_cache_barrier();g_copies.clear();g_copy_nodes.release();++g_generation;g_largest_copy=0;g_range_filter.reset();if(upload_invalidation_bounds_on())g_invalidation_bounds.reset();g_zero_upload={};g_zero_capacity=0;g_lookup_requests=0; } // PATCH-UPLOAD-INVALIDATION-RANGE

void dedup_invalidate_impl(const uint8_t* p, uint64_t size,bool revalidate) {
    upload_workload_event(3,p,size);
    descriptor_input_barrier(); // conservative even for disjoint/empty invalidations
    nx::nvn::upload_cache_barrier(); // source writes also invalidate borrowed uniform slices
    // PATCH-UPLOAD-INVALIDATION-RANGE: an entry starting more than the largest
    // cached copy before p cannot overlap. The bound only grows during a submit.
    if(!p || !size || g_copies.empty())return;
    ++g_invalidate_calls;
    const uintptr_t begin=reinterpret_cast<uintptr_t>(p);
    if(!g_range_filter.may_overlap(begin,size)){++g_invalidate_rejected;return;}
    uintptr_t first=begin>g_largest_copy ? begin-g_largest_copy : 0;
    if(upload_invalidation_bounds_on()){
        const auto tighter=g_invalidation_bounds.first_possible(begin,size,first);
        if(tighter>first){first=tighter;++g_invalidation_bounds_tightened;}
    }
    const bool overflow=size>UINTPTR_MAX-begin;
    size_t compare_budget=nx::nvn::kCpuUploadRevalidationBudget;
    auto last=overflow ? g_copies.end() : g_copies.lower_bound(reinterpret_cast<const uint8_t*>(begin+size));
    auto it=g_copies.lower_bound(reinterpret_cast<const uint8_t*>(first));
    while(it!=last) {
        ++g_invalidate_visits;
        const uintptr_t address=reinterpret_cast<uintptr_t>(it->first);
        if(address<begin && it->second.size<=begin-address) {++it;continue;}
        // For a completed CPU write only, a byte-identical affected span leaves
        // this immutable snapshot valid. Ordinary/GPU invalidations never enter
        // this path. Compare only payload bytes, with a bounded per-call budget;
        // larger/unknown cases retain the original erase. Epochs advanced above.
        if(revalidate&&!overflow&&it->second.upload.ptr){
            const uintptr_t lo=std::max(begin,address);
            const uint64_t offset=lo-address,source_offset=lo-begin;
            if(offset<it->second.size&&source_offset<size){
                const uint64_t bytes=std::min(it->second.size-offset,size-source_offset);
                if(bytes<=compare_budget){
                    compare_budget-=size_t(bytes);++g_cpu_revalidation_checks;g_cpu_revalidation_bytes+=bytes;
                    if(!std::memcmp(it->second.upload.ptr+offset,p+source_offset,size_t(bytes))){
                        if(it->second.size==65536)g_pending_uniform_block=it->first;
                        ++g_cpu_revalidation_retained;++it;continue;
                    }
                }
            }
        }
        if(it->first==g_pending_uniform_block)g_pending_uniform_block=nullptr;
        Front& f=front_of(it->first);
        if(f.p==it->first)f.generation=0;
        if(upload_position_hint_on()){auto& position=position_of(it->first);if(position.p==it->first)position.generation=0;}
        if(upload_lookup_fastpath_on())upload_lookup_forget(it->first);
        it=g_copies.erase(it);
    }
}

void dedup_invalidate(const uint8_t* p,uint64_t size){dedup_invalidate_impl(p,size,false);}
// Caller must prove that this completed CPU write is disjoint from GPU-written
// ranges. Unknown writes and all GPU writers use dedup_invalidate instead.
void dedup_cpu_invalidate(const uint8_t* p,uint64_t size){
    dedup_invalidate_impl(p,size,nx::nvn::cpu_upload_revalidation_on());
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

void upload_lookup_log(){
    if(nx::nvn::cpu_upload_revalidation_on())log("nvn: CPU upload revalidation: %llu checked spans, %llu byte-identical snapshots retained, %.2f MiB compared, %llu subsequent full 64 KiB hits (single-source tracker); 4 KiB per-write budget; epochs and GPU-written exclusions retained",
        (unsigned long long)g_cpu_revalidation_checks,(unsigned long long)g_cpu_revalidation_retained,double(g_cpu_revalidation_bytes)/(1<<20),(unsigned long long)g_revalidated_block_hits);
    if(upload_invalidation_bounds_on())log("nvn: upload invalidation bounds: %llu tighter source-start scans; %zu bytes fixed; original epochs, exact erasure and unknown-range fallback retained",
        (unsigned long long)g_invalidation_bounds_tightened,sizeof g_invalidation_bounds);
    if(stream_upload_copy_on())log("nvn: streaming upload copy: %llu payload copies, %.2f MiB payload, %zu KiB threshold; exact prefix/tail, padding unchanged, full CPU fence before return",
        (unsigned long long)g_stream_upload_counters.calls,double(g_stream_upload_counters.payload)/(1<<20),stream_upload_minimum()/1024);
    if(upload_position_hint_on())log("nvn: upload position hint: %llu repeated exact-address tree searches avoided; %zu bytes extra fixed metadata; original copies/offsets, predecessor checks and invalidation retained",
        (unsigned long long)g_position_hits,sizeof g_front_positions);
    g_position_hits=0;
    if(upload_lookup_fastpath_on())
        log("nvn: upload lookup fast path: %llu canonical collision hits, %llu reused insertion searches, %llu ring/invalidation fallbacks; %zu bytes fixed; copy/padding/invalidation unchanged",
            (unsigned long long)g_lookup_rescues,(unsigned long long)g_lookup_hinted_inserts,
            (unsigned long long)g_lookup_reset_fallbacks,sizeof g_upload_lookup);
    g_lookup_rescues=g_lookup_hinted_inserts=g_lookup_reset_fallbacks=0;
}

#ifdef NX_PIPELINE_PREPARATION_FIXTURE
uint64_t upload_position_fixture_hits(){return g_position_hits;}
uint64_t upload_invalidation_bounds_fixture_hits(){return g_invalidation_bounds_tightened;}
#endif

void dedup_log() {
    upload_lookup_log();
    if (g_copied + g_saved)
        log("nvn: uploads copied %.1f MB, reused %.1f MB", double(g_copied) / 1e6, double(g_saved) / 1e6);
    if(g_invalidate_calls && std::getenv("NX_RENDER_STATS"))
        log("nvn: upload invalidation: %llu updates, %llu cached ranges examined", (unsigned long long)g_invalidate_calls, (unsigned long long)g_invalidate_visits);
    if(std::getenv("NX_RENDER_STATS"))log("nvn: upload range reuse: %llu contained requests, %llu disjoint invalidations skipped; filter %zu KiB fixed",
        (unsigned long long)g_subrange_hits,(unsigned long long)g_invalidate_rejected,sizeof g_range_filter/1024);
    g_subrange_hits=g_invalidate_rejected=0;
    g_invalidate_calls=g_invalidate_visits=0; // PATCH-UPLOAD-INVALIDATION-RANGE
    if (g_zero_requests && std::getenv("NX_RENDER_STATS"))
        log("nvn: read-only zero uploads: %llu requests, %llu shared, %.2f MiB filled, %.2f MiB avoided",
            (unsigned long long)g_zero_requests,(unsigned long long)g_zero_reuses,
            double(g_zero_fill_bytes)/(1<<20),double(g_zero_saved_bytes)/(1<<20));
    g_zero_requests=g_zero_reuses=g_zero_fill_bytes=g_zero_saved_bytes=0;
    if (std::getenv("NX_RENDER_STATS"))
        log("nvn: upload snapshot variants: %llu padded-front hits, %llu larger payloads preserved; extra fixed metadata %zu KiB",
            (unsigned long long)g_alternate_hits,(unsigned long long)g_canonical_preserved,
            sizeof(Entry)*1024/1024);
    g_alternate_hits=g_canonical_preserved=0;
    g_copied = g_saved = 0;
}

}  // namespace nx::nvn::replay
