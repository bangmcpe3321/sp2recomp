// Submits that are not waited for (the design, and what stays synchronous and why:
// private/wonder/patches/async_submit.md). The synchronous path waits for every submit's fence before returning to
// the game, so the submitting thread stalls for the whole GPU time of each frame. Here a submit or a present takes one
// of a few slots (command buffers, fences, descriptor pool, the stretch of the upload ring its replay filled, the
// compute results to copy back) and returns once queued. A slot is retired (its fences waited, 2 s at most, as the
// synchronous path) when it is reused, when the ring needs its memory back, or when something waits for it.
//
// Replays copy everything the GPU reads from guest memory into the ring at submit time, so the game may change its
// memory while a submit runs. Only compute results flow back (write-backs). Two modes use the slots:
//
// NX_PIPELINED (the default since DEBUG.md #61; docs/nvn/PERF-PLAN.md step 3): "pipelined fences". The
// replay and vkQueueSubmit stay on the submitting thread; the fence of the frame's work is not waited for. A submit
// with dispatches is split after its last DispatchCompute into two command buffers: the first part is queued at the
// split, while the rest is still being replayed, and only its fence is waited for, after the rest is queued. Its
// write-backs are copied before gpu_submit returns, so guest memory holds the compute results exactly when it does
// synchronously, and nothing the game waits on (nvnSyncWait, nvnQueueFinish, pool invalidation and finalization) has
// anything left to wait for: gpu_serial() is 0, as synchronously, and those calls never take the GPU lock. At most
// g_max_replays submits are in flight (the oldest is waited for before another is queued).
// NX_PIPELINED_NO_SPLIT=1: no split (a submit with write-backs is waited for whole).
//
// Chunks (docs/nvn/android-perf/PLAN.md R1): a submit's replay is also queued in parts while it is recorded, at the
// first point with no render pass open after NX_SUBMIT_CHUNK_DRAWS draws (at twice that, a pass is ended for it), so
// the GPU starts on a frame a few milliseconds into its replay instead of at its end (or at the split). At most
// kMaxParts command buffers per submit; each begins with the barrier that orders it after everything queued before.
// Default 150 on Android, 0 (off) elsewhere: MoltenVK encodes Metal inside each vkQueueSubmit.
//
// NX_ASYNC_GPU=<frames in flight> (the older experiment): a submit that has write-backs is retired before the next
// replay begins (it may read them) and before a wait on it returns; the game's waits retire slots under the GPU lock.
//
// Also the images of destroyed textures (freed once the submits that could use them are retired) are handled here, in
// every mode.
#include <algorithm>
#include "image_holder_inventory.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <tuple>
#include <vector>

#include "nvn_vk.h"
#include "platform.h"
#include "resource_stall_profile.h"
#include "retired_staging_pool.h"
#include "nvn_parallel_replay.h"
#include "win_perf_tuning.h"

namespace nx::nvn {

using namespace nx::vk;
FrameChunkGate g_frame_chunk_gate;
void counter_queries_discard(VkCommandBuffer cb);
void counter_queries_collect(VkCommandBuffer cb,const std::vector<WriteBack>* pending_write_backs=nullptr);
bool counter_queries_pending(VkCommandBuffer cb);


VkQueue vk_queue();                // nvn_vk.cpp
std::recursive_mutex& gpu_lock();  // nvn_vk.cpp
std::mutex& vk_queue_mutex();      // nvn_vk.cpp (acyclic leaf lock: NEVER acquire gpu_lock() while holding this!)

namespace {

constexpr uint32_t kMaxSlots = 8;
constexpr uint32_t kMaxParts = 8;  // command buffers per submit: chunks, the split, the last part
// a frame's work takes milliseconds on a GPU, minutes on a software rasterizer (fence_timeout_ns, nvn_vk.cpp)

struct Slot {
    VkCommandPool pool = VK_NULL_HANDLE;  // its own (the parts reset together), unless NX_CB_RESET=1
    bool pool_used = false;               // parts were begun since the pool's last reset
    VkCommandBuffer cbs[kMaxParts] = {};  // the parts, queued in order
    VkFence fences[kMaxParts] = {};
    uint32_t part = 0;                    // the part being recorded
    uint32_t queued = 0;                  // bit k: part k was queued (its fence will signal)
    uint32_t waited = 0;                  // parts below this were waited for (the ring may reuse their data)
    int split_part = -1;                  // pipelined: the part that ends with the last dispatch
    bool ok = true;                       // the current part is recording (a failed begin leaves nothing to queue)
    VkSemaphore acquired = VK_NULL_HANDLE;          // a present's swapchain image
    VkDescriptorPool descriptors = VK_NULL_HANDLE;  // made on first use (presents need none)
    bool descriptors_used = false;
    struct DescSlab {
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        VkDescriptorSet sets[16] = {};
        uint8_t avail = 0;
    };
    DescSlab desc_slabs[16]{};
    uint8_t desc_slab_next = 0;
    std::atomic<bool> reset_done{true};  // the janitor reset its pools (nvn_janitor.cpp); frame_begin waits for it
    uint64_t serial = 0;    // in flight until retired; 0: free
    uint64_t ring_end = 0;  // the ring position after this submit's data
    uint64_t wb_ring_end = 0;  // cached write-back ring position after this submit's data
    std::vector<WriteBack> write_backs;
    bool replay = false;  // a submit's replay (not a present)
    uint64_t binds_at_split = 0;  // replay::written_bind_count() at the split
    uint64_t begin_ns = 0;
};

Slot g_slots[kMaxSlots];
uint32_t g_slot_count = 0, g_next = 0;
Slot* g_current = nullptr;               // the slot being recorded
VkSemaphore g_rendered[kMaxSlots] = {};  // per swapchain image: signaled for its present
std::atomic<uint64_t> g_submitted{0}, g_completed{0};
std::atomic<uint64_t> g_barrier{0};  // NX_ASYNC_GPU: the last submit with write-backs, retired before the next replay
FrameTimes g_times;
uint32_t g_max_replays = 2;                       // pipelined: submits in flight
uint32_t g_plan_dispatches = 0, g_seen_dispatches = 0;  // pipelined: the submit's DispatchCompute commands, replayed
// Pipelined, per log period: submits, split ones, write-backs after the first part's fence / after the whole submit,
// waits for the oldest submit (two in flight), and how far into the replay the split came.
struct Stats {
    uint64_t submits = 0, splits = 0, waited_first = 0, waited_whole = 0, throttled = 0, first_ns = 0, replay_ns = 0;
    uint64_t chunks = 0;
} g_stats;
struct SyncChunkStats {uint64_t submits=0,chunked=0,chunks=0,first_ns=0;} g_sync_chunk_stats;
// A command pool per slot, reset whole when the slot is taken again (PHASE3.md C2): resetting each part's command
// buffer was 6-9% of the replay thread on Adreno (it frees the driver's per-pass objects). NX_CB_RESET=1: as before.
bool g_slot_pools = false;
uint64_t g_chunk_draws = 0;           // NX_SUBMIT_CHUNK_DRAWS (frame_init); 0: no chunks
bool g_chunking = false;              // this submit is chunked (frame_plan_split)
uint64_t g_chunk_from = UINT64_MAX;   // the draw count at the last part's start (UINT64_MAX: the next call's)
std::atomic<uint64_t> g_game_waits{0}, g_game_wait_ns{0};
uint64_t g_staging_count = 0, g_staging_bytes = 0;  // staging_alloc's buffers, per log period (PHASE4.md U1)  // the game's waits that blocked (NX_ASYNC_GPU only)

// The upload ring (the synchronous path's upload buffer). Positions only grow; position p is byte p % size. What
// lies before g_tail belongs to retired submits; g_begin is where the submit being recorded started.
VkBuffer g_ring = VK_NULL_HANDLE;
uint8_t* g_ring_ptr = nullptr;
uint64_t g_ring_size = 0, g_head = 0, g_tail = 0, g_begin = 0;

// Dedicated HOST_CACHED ring for GPU->CPU compute write-back buffers when g_ring lives
// in uncached write-combined ReBAR VRAM (avoids PCIe WC read stalls in apply_write_back).
VkBuffer g_wb_ring = VK_NULL_HANDLE;
VkDeviceMemory g_wb_ring_mem = VK_NULL_HANDLE;
uint8_t* g_wb_ring_ptr = nullptr;
uint64_t g_wb_ring_size = 0, g_wb_head = 0, g_wb_tail = 0;
bool g_wb_ring_tried = false;

bool ensure_wb_ring() {
    if (g_wb_ring_ptr) return true;
    if (g_wb_ring_tried) return false;
    g_wb_ring_tried = true;
    VkDevice d = vk_device();
    constexpr uint64_t kWbRingSize = 64ULL << 20;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = kWbRingSize;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
               VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
               VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
               VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buf = VK_NULL_HANDLE;
    if (p_vkCreateBuffer(d, &bi, nullptr, &buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(d, buf, &req);
    constexpr VkMemoryPropertyFlags kWant =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
        VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    VkPhysicalDeviceMemoryProperties mp{};
    p_vkGetPhysicalDeviceMemoryProperties(vk_physical(), &mp);
    uint32_t mtype = UINT32_MAX;
    for (uint32_t k = 0; k < mp.memoryTypeCount; ++k) {
        if (!((req.memoryTypeBits >> k) & 1u)) continue;
        if ((mp.memoryTypes[k].propertyFlags & kWant) == kWant) {
            mtype = k;
            if (!(mp.memoryTypes[k].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) break;
        }
    }
    if (mtype == UINT32_MAX) {
        p_vkDestroyBuffer(d, buf, nullptr);
        return false;
    }
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mtype;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void* p = nullptr;
    if (p_vkAllocateMemory(d, &ai, nullptr, &mem) != VK_SUCCESS ||
        p_vkBindBufferMemory(d, buf, mem, 0) != VK_SUCCESS ||
        p_vkMapMemory(d, mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
        p_vkDestroyBuffer(d, buf, nullptr);
        if (mem) p_vkFreeMemory(d, mem, nullptr);
        return false;
    }
    g_wb_ring = buf;
    g_wb_ring_mem = mem;
    g_wb_ring_ptr = static_cast<uint8_t*>(p);
    g_wb_ring_size = kWbRingSize;
    log("nvn/vk: cached write-back ring %llu MiB ready (mem_type %u, HOST_CACHED)",
        (unsigned long long)(kWbRingSize >> 20), mtype);
    return true;
}

// Images of destroyed textures, with the serial of the last submit that may still use them. One GpuImage can be held
// by several textures (image_of shares one image between NVNtextures over the same storage), so it can sit in the
// graveyard more than once. Freeing must therefore compare the use count with the number of graveyard entries that
// hold it (PATCH-GRAVE-SHARED): with a plain `use_count() > 1` two entries waited for each other forever and a shared
// image was never freed.
std::mutex g_grave_lock;
std::vector<std::pair<uint64_t, std::shared_ptr<GpuImage>>> g_grave;
std::vector<RetiredStagingBuffer> g_staging; // pending buffers, never reused before completion
std::vector<RetiredStagingBuffer> g_readback; // dedicated cached readback staging (never from ReBAR WC ring)
RetiredStagingPool g_staging_pool;
bool staging_reuse_on(){static const bool on=[](){const char* e=std::getenv("NX_STAGING_REUSE");return e&&e[0]=='1';}();return on;}
void destroy_staging(RetiredStagingBuffer r){
    if(r.mapped)p_vkUnmapMemory(vk_device(),r.memory);
    p_vkDestroyBuffer(vk_device(),r.buffer,nullptr);p_vkFreeMemory(vk_device(),r.memory,nullptr);
}
void staging_reuse_log_impl(){
    log("resource reuse: staging %s, %llu hits / %llu misses, %llu retired, %llu evicted, %llu KiB idle in %zu buffers (32 MiB / 16 buffer caps)",staging_reuse_on()?"on":"off",(unsigned long long)g_staging_pool.hits,(unsigned long long)g_staging_pool.misses,(unsigned long long)g_staging_pool.retired,(unsigned long long)g_staging_pool.evicted,(unsigned long long)(g_staging_pool.bytes()>>10),g_staging_pool.count());
}
#ifdef NX_PIPELINE_PREPARATION_FIXTURE
void staging_reuse_fixture_cleanup_impl(){g_staging_pool.drain(destroy_staging);}
#endif

// GPU-written images of destroyed textures, kept a few submits for a new texture over the same memory with the same
// shape. Wonder re-creates ~180 NVNtexture objects per frame over the same render-target memory: each got a new
// image, and its first draw ended the render pass to set it up (most of the ~300 passes per frame, each reloading
// and storing its targets; docs/nvn/DEBUG.md #34).
struct ReuseKey {
    uint64_t memory = 0;
    uint32_t format = 0, width = 0, height = 0, depth = 0, levels = 0, target = 0, samples = 0, swizzle = 0;
    bool operator<(const ReuseKey& o) const {
        return std::tie(memory, format, width, height, depth, levels, target, samples, swizzle) <
               std::tie(o.memory, o.format, o.width, o.height, o.depth, o.levels, o.target, o.samples, o.swizzle);
    }
};
ReuseKey reuse_key(const Texture& t) {
    uint32_t swizzle = uint32_t(t.swizzle[0]) | uint32_t(t.swizzle[1]) << 8 | uint32_t(t.swizzle[2]) << 16 |
                  uint32_t(t.swizzle[3]) << 24;
    static const bool key_swizzle = std::getenv("NX_KEY_SWIZZLE") != nullptr;  // as image_of's key (#46)
    if (!key_swizzle) swizzle = 0;
    return {t.memory, t.format, t.width, t.height, t.depth, t.levels, t.target, t.samples, swizzle};
}
std::map<ReuseKey, std::pair<uint64_t, std::shared_ptr<GpuImage>>> g_reusable;  // key -> (kept at, image)
uint64_t g_reuse_clock = 0, g_reused = 0;
// The parked images are whole render targets, and dynamic resolution makes a new shape every frame: they piled up to
// several GB before their age ran out and the allocation of the next target failed (PATCH-REUSE-BUDGET). The oldest
// are dropped once the pile passes this many MB; reuse only bridges a re-created texture object, so a few hundred is
// plenty. NX_REUSE_MB sets it, 0 keeps every image until its age runs out (the old behaviour).
uint64_t reuse_budget_bytes() {
    static const uint64_t mb = [] {
        const char* e = std::getenv("NX_REUSE_MB");
        return e ? std::strtoull(e, nullptr, 10) : 384ull;
    }();
    return mb << 20;
}

void wait_fences(const VkFence* fences, uint32_t n) {
    if (!n) return;
    uint64_t t0 = plat::monotonic_ns();
    VkResult r = p_vkWaitForFences(vk_device(), n, fences, VK_TRUE, fence_timeout_ns());
    if (r == VK_TIMEOUT) gpu_hung("a submit did not finish in 2 s");
    if (r == VK_ERROR_DEVICE_LOST) gpu_hung("vkWaitForFences");
    if (r != VK_SUCCESS) gpu_hung("vkWaitForFences failed; resources cannot retire");
    g_times.fence_ns += plat::monotonic_ns() - t0;
}

// Compute results to guest memory: after the fence of the part that holds the submit's dispatches.
void apply_write_backs(Slot& s) {
    for (const WriteBack& w : s.write_backs) {
        replay::trace_nan_write_back(w.from, w.to, w.size);
        apply_write_back(w);
    }
    s.write_backs.clear();
}

// Waits for the oldest submit in flight and finishes it: compute results to guest memory (if not there yet), its
// descriptor pool and ring stretch free again, images destroyed before it freed. False when nothing is in flight.
// Fences complete in submission order on the one queue, so retiring oldest first keeps write-backs in order.
// The fences of the queued parts below `upto`.
uint32_t queued_fences(const Slot& s, uint32_t upto, VkFence* out) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < upto && k < kMaxParts; k++)
        if (s.queued >> k & 1) out[n++] = s.fences[k];
    return n;
}

bool retire_oldest() {
    Slot* s = nullptr;
    for (uint32_t k = 0; k < g_slot_count; k++)
        if (g_slots[k].serial && (!s || g_slots[k].serial < s->serial)) s = &g_slots[k];
    if (!s) return false;
    VkFence fences[kMaxParts];
    wait_fences(fences, queued_fences(*s, kMaxParts, fences));
    for (uint32_t part=0;part<=s->part && part<kMaxParts;part++) {
        if (s->queued>>part&1) counter_queries_collect(s->cbs[part],&s->write_backs);
        else counter_queries_discard(s->cbs[part]);
    }
    gpu_busy_retired(uint32_t(s - g_slots), s->queued);  // NX_GPU_PROFILE=3
    apply_write_backs(*s);
    // Its command and descriptor pools: reset on the janitor thread (PHASE4.md C2b), or here (NX_JANITOR=0).
    if (janitor_on()) {
        s->reset_done.store(false, std::memory_order_relaxed);
        janitor_run([s] {
            if (g_slot_pools && s->pool_used) p_vkResetCommandPool(vk_device(), s->pool, 0);
            if (s->descriptors_used) p_vkResetDescriptorPool(vk_device(), s->descriptors, 0);
            s->pool_used = s->descriptors_used = false;
            s->reset_done.store(true, std::memory_order_release);
        });
    } else {
        if (s->descriptors_used) p_vkResetDescriptorPool(vk_device(), s->descriptors, 0);
        s->descriptors_used = false;
    }
    g_tail = std::max(g_tail, s->ring_end);
    g_wb_tail = std::max(g_wb_tail, s->wb_ring_end);
    g_completed = s->serial;
    s->serial = 0;
    // Pipelined: gpu_submit and gpu_present free the images, where the synchronous path does (the reuse clock ticks
    // there, so a destroyed target's image is kept for the same number of submits and presents).
    if (!pipelined() && !synchronous_chunks()) free_retired_images(g_completed); // PATCH-SYNC-CHUNKS
    return true;
}

void retire_through(uint64_t serial) {
    while (g_completed < serial && retire_oldest()) {
    }
}

uint32_t replays_in_flight() {
    uint32_t n = 0;
    for (uint32_t k = 0; k < g_slot_count; k++) n += g_slots[k].serial && g_slots[k].replay;
    return n;
}

bool begin_part(VkCommandBuffer cb) {
    counter_queries_discard(cb);
    if (!g_slot_pools) p_vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (p_vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) {
        log("nvn/vk: vkBeginCommandBuffer failed");
        return false;
    }
    // Earlier submits (and this submit's first part) may still run: their writes come before anything here (image
    // layouts are tracked in submission order, so the images already are where these commands expect them).
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0,
                           nullptr, 0, nullptr);
    return true;
}

// Ends `cb` and queues it (Metal encoding happens inside vkQueueSubmit: MoltenVK's synchronous submits). False:
// nothing was queued, `fence` will not signal.
bool submit_part(VkCommandBuffer cb, VkFence fence, VkSemaphore wait, VkSemaphore signal) {
    batch_upload_flush();
    uint64_t t0 = plat::monotonic_ns();
    // The host reads compute results after the fence.
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0,
                           nullptr);
    if (p_vkEndCommandBuffer(cb) != VK_SUCCESS) return false;
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    if (wait) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &wait;
        si.pWaitDstStageMask = &stage;
    }
    if (signal) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &signal;
    }
    if (p_vkResetFences(vk_device(), 1, &fence) != VK_SUCCESS) return false;
    VkResult r;
    {
        std::lock_guard<std::mutex> ql(vk_queue_mutex());
        r = p_vkQueueSubmit(vk_queue(), 1, &si, fence);
    }
    g_times.encode_ns += plat::monotonic_ns() - t0;
    if (r == VK_ERROR_DEVICE_LOST) gpu_hung("vkQueueSubmit");
    if (r != VK_SUCCESS) log("nvn/vk: vkQueueSubmit failed (%d)", int(r));
    return r == VK_SUCCESS;
}

// As replay_list walks it. A list's own commands are scanned once (a recorded list does not change): the walk over
// every command of the frame took ~4% of the replay thread on the S23.
uint32_t count_dispatches(const CmdList& list, int depth) {
    auto& l = const_cast<CmdList&>(list);
    if (l.scanned_size != l.cmds.size()) {
        l.own_dispatches = 0, l.calls.clear();
        for (const Cmd& c : l.cmds) {
            if (c.op == Cmd::DispatchCompute) l.own_dispatches++;
            if (c.op == Cmd::CallList) l.calls.push_back(c.a[0]);
        }
        l.scanned_size = l.cmds.size();
    }
    uint32_t n = l.own_dispatches;
    if (depth < 8)
        for (uint64_t h : l.calls)
            if (auto called = submit_command_list(h)) n += count_dispatches(*called, depth + 1);
    return n;
}

int env_int(const char* name) {
    const char* e = std::getenv(name);
    return e ? std::atoi(e) : 0;
}

// Ends the part being recorded (and its render pass; pending clears stay pending, as they are not tied to a command
// buffer: the next pass on their targets takes them as load operations), queues it, and begins the next one.
VkCommandBuffer next_part(Slot& s) {
    if(s.replay&&synchronous_chunks()){
        if(!s.part){++g_sync_chunk_stats.chunked;g_sync_chunk_stats.first_ns+=plat::monotonic_ns()-s.begin_ns;}
        ++g_sync_chunk_stats.chunks;
    }
    pass_end_only(s.cbs[s.part], 0);
    gpu_busy_part_end(uint32_t(&s - g_slots), s.part, s.cbs[s.part]);
     const bool queued = s.ok && submit_part(s.cbs[s.part], s.fences[s.part], VK_NULL_HANDLE, VK_NULL_HANDLE);
     if (queued) s.queued |= 1u << s.part;
     s.part++;
     if (!begin_part(s.cbs[s.part])) gpu_hung("cannot record into an unbegun submission part");
     // Keep recording valid commands, but never submit/publish a suffix after a
     // missing part. frame_submit drains and abandons it before fail-stop.
     s.ok = queued;
     gpu_busy_part_begin(uint32_t(&s - g_slots), s.part, s.cbs[s.part]);
    g_chunk_from = UINT64_MAX;
    g_frame_chunk_gate.reset();
    return s.cbs[s.part];
}

}  // namespace

void staging_reuse_log(){staging_reuse_log_impl();}
#ifdef NX_PIPELINE_PREPARATION_FIXTURE
void staging_reuse_fixture_cleanup(){staging_reuse_fixture_cleanup_impl();}
uint64_t sync_chunk_fixture_count(){return g_stats.chunks;}
#endif
// On by default on macOS only (course 1-1 headless: ~50 -> ~59 fps there; DEBUG.md #61): MoltenVK encodes Metal inside
// vkQueueSubmit, which is what the overlap hides. With native drivers (Windows, NVIDIA) the synchronous path played
// at 58 fps against 40 and had none of the exploded meshes the pipelined one shows in course 1-1 (DEBUG-2 #76).
// NX_PIPELINED=0: synchronous; 1..4: pipelined, that many submits in flight (2 at least). NX_ASYNC_GPU wins.
bool pipelined() {
    static const bool on = [] {
        if (env_int("NX_ASYNC_GPU") > 0) return false;
        const char* e = std::getenv("NX_PIPELINED");
#if defined(__APPLE__)
        return !e || std::atoi(e) > 0;
#else
        return e && std::atoi(e) > 0;
#endif
    }();
    return on;
}

bool async_gpu() {
    static const bool on = pipelined() || env_int("NX_ASYNC_GPU") > 0;
    return on;
}

// PATCH-SYNC-CHUNKS: overlap recording/execution, but retire the entire submit before return.
bool synchronous_chunks() {
    static const bool requested = [] {
        const char* e = std::getenv("NX_SYNC_CHUNKS");
        return e && e[0] == '1' && e[1] == 0;
    }();
    return requested && !async_gpu();
}

FrameTimes& frame_times() { return g_times; }
uint64_t frame_completed() { return g_completed; }
static bool g_legacy_recording=false;
bool frame_slot_active() { return g_current != nullptr; }
uint32_t frame_slot_index() { return g_current ? uint32_t(g_current - g_slots) : 0u; }
uint64_t frame_pending_serial() { return g_current||g_legacy_recording?g_submitted+1:0; }
void frame_legacy_begin() {
    if(g_current||g_legacy_recording)gpu_hung("overlapping legacy submission serial");
    g_legacy_recording=true;
}
void frame_legacy_retire(bool completed) {
    if(!g_legacy_recording)gpu_hung("legacy submission serial was not reserved");
    // Advance only after the actual fence, never for reset unqueued commands.
    if(completed)g_completed=++g_submitted;
    g_legacy_recording=false;
}

static std::atomic<bool> g_upload_ring_uncached_wc{false};

bool upload_ring_is_uncached_wc() {
    return g_upload_ring_uncached_wc.load(std::memory_order_relaxed);
}

void set_upload_ring_uncached_wc(bool wc) {
    g_upload_ring_uncached_wc.store(wc, std::memory_order_relaxed);
}

bool rebar_upload_ring_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_REBAR_UPLOAD_RING");
        return !(e && e[0] == '0' && e[1] == '\0');
    }();
    return on;
}

// Returns a ReBAR memory type index only when its heap is DEVICE_LOCAL and >= 1 GiB
// (skips the 256 MiB BAR aperture). Prefers HOST_CACHED first, and otherwise falls back
// to write-only uncached DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT (real ReBAR).
// Updates upload_ring_is_uncached_wc() so callers avoid CPU reads from WC memory.
// Set NX_REBAR_UPLOAD_RING=0 to disable. Returns UINT32_MAX when disabled or unavailable.
uint32_t rebar_memory_type(uint32_t bits, uint64_t* out_heap_bytes) {
    if (out_heap_bytes) *out_heap_bytes = 0;
    if (!rebar_upload_ring_enabled()) {
        set_upload_ring_uncached_wc(false);
        return UINT32_MAX;
    }
    VkPhysicalDeviceMemoryProperties mp{};
    p_vkGetPhysicalDeviceMemoryProperties(vk_physical(), &mp);
    constexpr VkMemoryPropertyFlags kBase =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr VkMemoryPropertyFlags kCached = kBase | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    constexpr uint64_t kMinRebarHeap = 1024ULL << 20;  // 1 GiB

    auto find_best = [&](VkMemoryPropertyFlags want, uint64_t* best_sz) -> uint32_t {
        uint32_t best = UINT32_MAX;
        uint64_t best_size = 0;
        for (uint32_t k = 0; k < mp.memoryTypeCount; ++k) {
            if (!((bits >> k) & 1u)) continue;
            const auto& mt = mp.memoryTypes[k];
            if ((mt.propertyFlags & want) != want) continue;
            if (mt.heapIndex >= mp.memoryHeapCount) continue;
            const auto& heap = mp.memoryHeaps[mt.heapIndex];
            if (!(heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
            if (heap.size < kMinRebarHeap) continue;
            if (best == UINT32_MAX || heap.size > best_size) {
                best = k;
                best_size = heap.size;
            }
        }
        if (best_sz) *best_sz = best_size;
        return best;
    };

    uint64_t best_size = 0;
    uint32_t best = find_best(kCached, &best_size);
    bool uncached_wc = false;
    if (best == UINT32_MAX) {
        best = find_best(kBase, &best_size);
        uncached_wc = (best != UINT32_MAX);
    }
    set_upload_ring_uncached_wc(uncached_wc);
    if (out_heap_bytes) *out_heap_bytes = best_size;
    return best;
}

void frame_init(VkCommandPool pool, uint32_t family, VkBuffer ring, uint8_t* ring_ptr, uint64_t ring_size) {
    nx::perf::init_process_qos(&log);
    nx::perf::pin_current_thread_pcores("nvn-replay", &log);
    // NX_ASYNC_GPU=1 (or 2): two frames in flight; 3 or 4: that many. A frame is a submit and a present, a slot each.
    // NX_PIPELINED likewise (at most that many submits in flight, whatever the slots).
    uint32_t frames = uint32_t(std::clamp(env_int(pipelined() ? "NX_PIPELINED" : "NX_ASYNC_GPU"), 2, 4));
    g_max_replays = frames;
    g_slot_count = std::min(kMaxSlots, frames * 2);
    VkDevice d = vk_device();
    parallel_replay_set_queue_family(family);
    g_slot_pools = std::getenv("NX_CB_RESET") == nullptr;
    for (uint32_t k = 0; k < g_slot_count; k++) {
        if (g_slot_pools) {
            VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pci.queueFamilyIndex = family;
            g_slot_pools = p_vkCreateCommandPool(d, &pci, nullptr, &g_slots[k].pool) == VK_SUCCESS;
        }
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.commandPool = g_slot_pools ? g_slots[k].pool : pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = kMaxParts;
        p_vkAllocateCommandBuffers(d, &cai, g_slots[k].cbs);
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        for (VkFence& f : g_slots[k].fences) p_vkCreateFence(d, &fci, nullptr, &f);
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        p_vkCreateSemaphore(d, &sci, nullptr, &g_slots[k].acquired);
    }
    g_ring = ring, g_ring_ptr = ring_ptr, g_ring_size = ring_size;
#if defined(__ANDROID__)
    g_chunk_draws = std::getenv("NX_SUBMIT_CHUNK_DRAWS") ? uint64_t(env_int("NX_SUBMIT_CHUNK_DRAWS")) : 150;
#else
    g_chunk_draws = uint64_t(env_int("NX_SUBMIT_CHUNK_DRAWS"));
#endif
    if (g_chunk_draws) log("nvn/vk: submits queued in parts every %llu draws (NX_SUBMIT_CHUNK_DRAWS)",
                           (unsigned long long)g_chunk_draws);
    if (pipelined())
        log("nvn/vk: pipelined fences (NX_PIPELINED): %u submits in flight, %u slots", frames, g_slot_count);
    else if (synchronous_chunks())
        log("nvn/vk: synchronous command chunks: complete submit waited before returning");
    else
        log("nvn/vk: asynchronous submits (NX_ASYNC_GPU): %u frames in flight, %u slots", frames, g_slot_count);
}

VkCommandBuffer frame_begin(bool replay) {
    // NX_ASYNC_GPU: this replay may read the results of the last submit that had write-backs. Pipelined: they are
    // in guest memory since that submit returned.
    if (!pipelined() && replay && g_barrier > g_completed) retire_through(g_barrier);
    Slot& s = g_slots[g_next];
    if (s.serial) retire_through(s.serial);
    janitor_wait(s.reset_done);
    if (g_slot_pools && s.pool_used) p_vkResetCommandPool(vk_device(), s.pool, 0);  // none of its parts is in flight
    parallel_replay_reset_slot(uint32_t(&s - g_slots));
    s.pool_used = true;
    g_next = (g_next + 1) % g_slot_count;
    g_begin = g_head;
    s.replay = replay, s.part = s.queued = s.waited = 0, s.split_part = -1, s.ok = true;
    for (auto& sl : s.desc_slabs) sl.avail = 0, sl.layout = VK_NULL_HANDLE;
    s.desc_slab_next = 0;
    s.begin_ns = plat::monotonic_ns();
    g_plan_dispatches = g_seen_dispatches = 0;
    g_chunking = false;
    g_frame_chunk_gate.reset();
    if (!begin_part(s.cbs[0])) {
        g_current = nullptr;
        return VK_NULL_HANDLE;
    }
    g_current = &s;
    gpu_busy_part_begin(uint32_t(&s - g_slots), 0, s.cbs[0]);  // NX_GPU_PROFILE=3
    return s.cbs[0];
}

// ---- pipelined: the split after the last dispatch ----------------------------------------------------------------

size_t frame_plan_split(const std::vector<std::shared_ptr<CmdList>>& lists) {
    static const bool off = std::getenv("NX_PIPELINED_NO_SPLIT") != nullptr;
    g_plan_dispatches = g_seen_dispatches = 0;
    g_chunking = g_chunk_draws && g_current, g_chunk_from = UINT64_MAX;  // not with the profile (not called then)
    g_frame_chunk_gate.reset();
    // NX_COMPUTE_SEPARATE's write-backs are not counted by written_bind_count(): such a submit is waited for whole.
    if (!pipelined() || off || !g_current || replay::written_separate()) return SIZE_MAX;
    size_t last = SIZE_MAX;
    for (size_t k = 0; k < lists.size(); k++)
        if (uint32_t n = count_dispatches(*lists[k], 0)) g_plan_dispatches += n, last = k;
    return last;
}

VkCommandBuffer frame_cb(VkCommandBuffer cb) { return g_current ? g_current->cbs[g_current->part] : cb; }

VkCommandBuffer frame_split(VkCommandBuffer cb) {
    Slot* s = g_current;
    if (!pipelined() || !s || s->split_part >= 0 || cb != s->cbs[s->part] || s->part + 1 >= kMaxParts)
        return frame_cb(cb);
    s->split_part = int(s->part);
    s->binds_at_split = replay::written_bind_count();
    g_stats.splits++, g_stats.first_ns += plat::monotonic_ns() - s->begin_ns;
    VkCommandBuffer next = next_part(*s);
    if (!(s->queued >> s->split_part & 1))
        log("nvn/vk: the part with a split submit's dispatches was not queued: its compute results are lost");
    return next;
}

VkCommandBuffer frame_chunk(VkCommandBuffer cb, uint64_t draws, bool pass_open) {
    Slot* s = g_current;
    // Two parts are kept for the split and the last one.
    if (!g_chunking || !s || s->part + 2 >= kMaxParts) {
        g_frame_chunk_gate.stop(); // cannot become eligible before a reset/split plan
        return cb;
    }
    if (cb != s->cbs[s->part]) return cb;
    if (g_chunk_from == UINT64_MAX) g_chunk_from = draws;
    g_frame_chunk_gate.arm(g_chunk_from, g_chunk_draws);
    uint64_t since = draws - g_chunk_from;
    if (since < g_chunk_draws || (pass_open && since < 2 * g_chunk_draws)) return cb;
    g_stats.chunks++;
    return next_part(*s);
}

VkCommandBuffer frame_after_dispatch(VkCommandBuffer cb) {
    if (!g_plan_dispatches || ++g_seen_dispatches != g_plan_dispatches) return frame_cb(cb);
    return frame_split(cb);
}

VkSemaphore frame_acquire_semaphore() {  // the next slot's (frame_begin takes that slot)
    Slot& s = g_slots[g_next];
    if (s.serial) retire_through(s.serial);  // its last present waited on it
    return s.acquired;
}

VkSemaphore frame_rendered_semaphore(uint32_t image) {
    if (image >= kMaxSlots) image = kMaxSlots - 1;
    if (!g_rendered[image]) {
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        p_vkCreateSemaphore(vk_device(), &sci, nullptr, &g_rendered[image]);
    }
    return g_rendered[image];
}

bool frame_submit(VkSemaphore wait, VkSemaphore signal, std::vector<WriteBack> write_backs, bool wait_done) {
    if (!g_current) return false;
    Slot& s = *g_current;
    if(s.replay&&synchronous_chunks())++g_sync_chunk_stats.submits;
    g_current = nullptr;
    if (pipelined() && s.replay) {
        g_stats.submits++;
        if (s.split_part >= 0) g_stats.replay_ns += plat::monotonic_ns() - s.begin_ns;
    }
    if (s.ok) gpu_busy_part_end(uint32_t(&s - g_slots), s.part, s.cbs[s.part]);
    const bool has_last = s.ok && submit_part(s.cbs[s.part], s.fences[s.part], wait, signal);
    if (has_last) s.queued |= 1u << s.part;
    const bool complete = s.ok && s.queued == ((1u << (s.part + 1)) - 1);
    if (!complete) {
        // No guest results or diagnostic receipts from a partial command sequence.
        // Drain even early chunks before destroying any captured resource, then
        // reset every part so abandoned commands can never be submitted later.
        VkFence fences[kMaxParts];
        wait_fences(fences, queued_fences(s, kMaxParts, fences));
        for (uint32_t part=0;part<=s.part;++part)
            counter_queries_discard(s.cbs[part]);
        // VUID-vkResetCommandBuffer-commandBuffer-00046: command buffers from pools
        // created without VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT cannot be
         // individually reset. Reset the whole slot pool only after the drain.
        if (g_slot_pools) {
            if (s.pool && p_vkResetCommandPool(vk_device(), s.pool, 0) != VK_SUCCESS)
                gpu_hung("failed to reset incomplete submission command pool");
            s.pool_used = false;
        } else {
            for (uint32_t part=0;part<=s.part;++part)
                if (p_vkResetCommandBuffer(s.cbs[part],0)!=VK_SUCCESS)
                    gpu_hung("failed to abandon incomplete submission");
        }
         if (s.descriptors_used && p_vkResetDescriptorPool(vk_device(), s.descriptors, 0) != VK_SUCCESS)
             gpu_hung("failed to reset incomplete submission descriptors");
         s.descriptors_used = false;
        return false;
    }
    if (!s.queued) {
        for (uint32_t part=0;part<=s.part && part<kMaxParts;part++) counter_queries_discard(s.cbs[part]);
        return false; // nothing ran: no counter or compute results may be published
    }
    // Timestamp & occlusion counter reports are guest-visible results. Splatoon 2 reads
    // ink-coverage occlusion queries (ReportCounter type 1) on the CPU right after submit
    // to decide ink swimming/coverage, so retire submits with pending counters synchronously
    // by default (opt-in diagnostic only: NX_ASYNC_COUNTERS=1).
    static const bool async_counters = [] {
        const char* e = std::getenv("NX_ASYNC_COUNTERS");
        return e && e[0] == '1' && e[1] == '\0';
    }();
    bool has_counters = false;
    for (uint32_t part=0;part<=s.part && part<kMaxParts;part++)
        if ((s.queued>>part&1) && counter_queries_pending(s.cbs[part])) has_counters=true;
    if (has_counters && !async_counters) wait_done=true;
    s.serial = ++g_submitted;
    s.ring_end = g_head;
    s.wb_ring_end = g_wb_head;
    s.write_backs = std::move(write_backs);
    // The dispatches were in a part that never ran: the buffers hold no results, and copying them back would put the
    // inputs (or older data) over guest memory.
    const bool has_first = s.split_part >= 0 && (s.queued >> s.split_part & 1);
    if (s.split_part >= 0 && !has_first) s.write_backs.clear();
    // A graphics texture copy can follow the last compute dispatch. Its mapped
    // bytes become CPU-readable only after the entire submission completes.
    // With NX_ASYNC_LINEAR_READBACK=1 (default; =0 restores synchronous stall),
    // keep linear texture readbacks pipelined with the slot and expose g_barrier
    // through gpu_write_back_serial() so MemoryPoolInvalidateMappedRange /
    // MemoryPoolFinalize wait if needed, avoiding a full GPU fence stall every frame.
    static const bool async_linear_rb = [] {
        const char* e = std::getenv("NX_ASYNC_LINEAR_READBACK");
        return !(e && e[0] == '0' && e[1] == '\0');
    }();
    bool has_linear_wb = false, has_compute_wb = false;
    for (const WriteBack& w : s.write_backs) {
        if (w.wait_for_submit) has_linear_wb = true;
        else has_compute_wb = true;
    }
    if (has_linear_wb && !async_linear_rb) wait_done = true;
    if (pipelined()) {
        // At most g_max_replays submits in flight, this one included: the oldest are waited for once this one is
        // queued (before, the rest waited behind them and the GPU idled between the two parts).
        struct Throttle {
            Slot& s;
            ~Throttle() {
                if (!s.replay) return;
                bool waited = false;
                while (replays_in_flight() > g_max_replays && retire_oldest()) waited = true;
                g_stats.throttled += waited;
            }
        } throttle{s};
        // Debug features read this submit's results right after it: all of it is waited for. Otherwise only compute
        // results are: they are in the first part when the split came after the last dispatch that wrote storage.
        if (wait_done) {
            retire_through(s.serial);
        } else if (has_compute_wb) {
            if (has_first && has_last && replay::written_bind_count() == s.binds_at_split) {
                VkFence fences[kMaxParts];
                wait_fences(fences, queued_fences(s, uint32_t(s.split_part) + 1, fences));
                if (!has_linear_wb && !has_counters) {
                    apply_write_backs(s);
                } else {
                    std::vector<WriteBack> deferred;
                    deferred.reserve(s.write_backs.size());
                    for (const WriteBack& w : s.write_backs) {
                        if (w.wait_for_submit) {
                            deferred.push_back(w);
                        } else {
                            replay::trace_nan_write_back(w.from, w.to, w.size);
                            apply_write_back(w);
                        }
                    }
                    s.write_backs = std::move(deferred);
                    g_barrier.store(s.serial, std::memory_order_release);
                }
                g_stats.waited_first++;
            } else {
                retire_through(s.serial);
                g_stats.waited_whole++;
            }
        } else if (has_linear_wb || has_counters) {
            g_barrier.store(s.serial, std::memory_order_release);
        }
        return true;
    }
    if (!s.write_backs.empty()) g_barrier = s.serial;
    // NX_ASYNC_COMPUTE_WAIT=1: submits with compute results are waited for at once, as synchronously (the game then
    // finds them in its memory right after nvnQueueSubmitCommands, without waiting on a sync).
    static const bool compute_wait = std::getenv("NX_ASYNC_COMPUTE_WAIT") != nullptr;
    if (wait_done || (compute_wait && !s.write_backs.empty())) retire_through(s.serial);
    return true;
}

void frame_wait_all() {
    retire_through(g_submitted);
    for (uint32_t k = 0; k < g_slot_count; k++) janitor_wait(g_slots[k].reset_done);
}

void synchronous_chunks_log(){
    if(!synchronous_chunks())return;
    const auto& s=g_sync_chunk_stats;
    log("nvn/vk: synchronous chunks: %llu replay submits, %llu chunked, %llu parts queued early; first chunk %.3f ms into chunked replay on average; complete submit waited before return",
        (unsigned long long)s.submits,(unsigned long long)s.chunked,(unsigned long long)s.chunks,s.chunked?double(s.first_ns)/double(s.chunked)/1e6:0.0);
}

uint64_t frame_upload_used() { return g_head - g_begin; }
uint64_t frame_ring_size() { return async_gpu() ? g_ring_size : 0; }

void frame_log(uint64_t frames) {
    gpu_busy_log(frames);
    if (uint64_t waits = g_game_waits.exchange(0))
        log("nvn/vk: the game's waits (syncs, finish, pool invalidate/finalize): %llu blocked, %.2f ms per frame",
            (unsigned long long)waits, double(g_game_wait_ns.exchange(0)) / 1e6 / double(frames));
    if (g_staging_count)
        log("nvn/vk: staging: %llu buffers, %.1f MB over %llu frames", (unsigned long long)g_staging_count,
            double(g_staging_bytes) / 1e6, (unsigned long long)frames);
    g_staging_count = g_staging_bytes = 0;
    if (!pipelined() || !g_stats.submits) return;
    const Stats& t = g_stats;
    log("nvn/vk: pipelined: %llu submits, %llu split (first part: %.0f%% of the replay), write-backs after the first "
        "part %llu, after the whole submit %llu, %llu waited for the oldest in flight, %llu chunks queued early",
        (unsigned long long)t.submits, (unsigned long long)t.splits,
        t.replay_ns ? 100.0 * double(t.first_ns) / double(t.replay_ns) : 0.0, (unsigned long long)t.waited_first,
        (unsigned long long)t.waited_whole, (unsigned long long)t.throttled, (unsigned long long)t.chunks);
    g_stats = {};
}

Upload frame_upload_alloc(uint64_t size, uint64_t align) {
    uint64_t at = (g_head + align - 1) & ~(align - 1);
    if (at % g_ring_size + size > g_ring_size) at += g_ring_size - at % g_ring_size;  // never split: the next lap
    while (at + size > g_tail + g_ring_size)  // the oldest submits' data is still read: wait for them
        if (!retire_oldest()) {
            // The submit's parts queued so far may still read its data: wait for them first.
            if (g_current && g_current->waited < g_current->part) {
                VkFence fences[kMaxParts];
                wait_fences(fences, queued_fences(*g_current, g_current->part, fences));
                g_current->waited = g_current->part;
            }
            log("nvn/vk: upload buffer full (%llu bytes in this submit)", (unsigned long long)(at + size - g_begin));
            g_tail = at + size - g_ring_size;  // this submit wraps over its own first data, as the synchronous path
            upload_note_overwrite();
            replay::dedup_reset();
            break;
        }
    g_head = at + size;
    uint64_t off = at % g_ring_size;
    return {g_ring, off, g_ring_ptr + off};
}

Upload writeback_upload_alloc(uint64_t size, uint64_t align) {
    if (!upload_ring_is_uncached_wc() || !async_gpu() || !ensure_wb_ring() || size > g_wb_ring_size / 2)
        return upload_alloc(size, align);
    uint64_t at = (g_wb_head + align - 1) & ~(align - 1);
    if (at % g_wb_ring_size + size > g_wb_ring_size) at += g_wb_ring_size - at % g_wb_ring_size;
    while (at + size > g_wb_tail + g_wb_ring_size) {
        if (!retire_oldest()) return upload_alloc(size, align);
    }
    g_wb_head = at + size;
    uint64_t off = at % g_wb_ring_size;
    return {g_wb_ring, off, g_wb_ring_ptr + off};
}

VkDescriptorSet frame_descriptor_set(VkDescriptorSetLayout layout) {
    if (!g_current) return VK_NULL_HANDLE;
    Slot& s = *g_current;
    if (!s.descriptors) s.descriptors = make_descriptor_pool();
    s.descriptors_used = true;
    for (auto& sl : s.desc_slabs) {
        if (sl.avail && sl.layout == layout) return sl.sets[--sl.avail];
    }
    VkDescriptorSetLayout batch_layouts[16];
    for (int k = 0; k < 16; ++k) batch_layouts[k] = layout;
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = s.descriptors;
    ai.descriptorSetCount = 16;
    ai.pSetLayouts = batch_layouts;
    auto& dst = s.desc_slabs[s.desc_slab_next++ & 15u];
    if (p_vkAllocateDescriptorSets(vk_device(), &ai, dst.sets) == VK_SUCCESS) {
        dst.layout = layout;
        dst.avail = 15;
        return dst.sets[15];
    }
    dst.avail = 0;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (p_vkAllocateDescriptorSets(vk_device(), &ai, &set) != VK_SUCCESS) log("nvn/vk: descriptor pool exhausted");
    return set;
}

// nvn.h: what nvnQueueFenceSync records and nvnSyncWait / nvnQueueFinish wait for. The synchronous path has nothing
// in flight when the game gets control back: 0, and no wait. Pipelined submits are in flight, but nothing the game
// can observe depends on them: compute results are in guest memory when gpu_submit returns, the GPU reads its inputs
// from the ring (never from guest memory), and images, descriptor pools and ring stretches are kept until their
// submit is retired. So it is 0 there too, and those calls neither wait nor take the GPU lock.
uint64_t gpu_write_back_serial() {
    if (!async_gpu()) return 0;
    const uint64_t b = g_barrier.load(std::memory_order_acquire);
    return b > g_completed.load(std::memory_order_acquire) ? b : 0;
}
uint64_t gpu_serial() {
    if (!async_gpu()) return 0;
    if (!pipelined()) return g_submitted.load();
    return gpu_write_back_serial();
}

// Retire only submissions whose fences are already signaled. A zero-timeout
// NVN sync query must never wait on an unfinished GPU fence or GPU-lock owner.
bool gpu_poll(uint64_t serial) {
    if (!serial || g_completed >= serial) return true;
    std::unique_lock lock(gpu_lock(),std::try_to_lock);
    if (!lock.owns_lock()) return false;
    while (g_completed < serial) {
        Slot* oldest=nullptr;
        for (uint32_t k=0;k<g_slot_count;k++)
            if (g_slots[k].serial && (!oldest || g_slots[k].serial<oldest->serial)) oldest=&g_slots[k];
        if (!oldest) return false;
        VkFence fences[kMaxParts];
        const uint32_t count=queued_fences(*oldest,kMaxParts,fences);
        for (uint32_t k=0;k<count;k++)
            if (p_vkGetFenceStatus(vk_device(),fences[k])!=VK_SUCCESS) return false;
        if (!retire_oldest()) return false;
    }
    return true;
}

bool gpu_wait(uint64_t serial) {
    if (!serial || g_completed >= serial) return false;
    uint64_t t0 = plat::monotonic_ns();
    std::lock_guard lk(gpu_lock());
    if (g_completed < serial) retire_through(serial);
    g_game_waits++, g_game_wait_ns += plat::monotonic_ns() - t0;
    return true;
}

void release_bulk_image_memory(VkDeviceMemory);
size_t flush_pending_image_memory_frees(size_t max_count);
size_t retirement_idle_count();
uint64_t retirement_idle_bytes();
void trim_idle_image_memory();
void command_memory_report();
void shader_memory_report();
void image_memory_report();
void image_paging_memory_report();
static void renderer_memory_report() {
    static const bool enabled=[]{const char* e=std::getenv("NX_MEMORY_REPORT");return e&&e[0]=='1';}();
    if(!enabled)return;
    static uint64_t last=0;
    const uint64_t now=plat::monotonic_ns();
    if(last&&now-last<30'000'000'000ull)return;
    last=now;
    command_memory_report();shader_memory_report();image_memory_report();image_paging_memory_report();
    log("memory owners: upload ring %llu KiB; sample took %.3f ms; categories are partial and must not be summed with process RAM",
        (unsigned long long)(upload_capacity()>>10),double(plat::monotonic_ns()-now)/1e6);
}
void free_retired_images(uint64_t completed) {
    static const bool detailed=[](){const char* p=std::getenv("NX_RETIRE_DETAIL");return p&&p[0]=='1';}();
    const uint64_t started=detailed?plat::monotonic_ns():0;
    uint64_t mark=started, times[9]{}, count=0, bytes=0;
    auto lap=[&](int i){if(detailed){auto now=plat::monotonic_ns();times[i]+=now-mark;mark=now;}};
    renderer_memory_report();
    trim_idle_image_memory();
    lap(0);
    std::vector<std::shared_ptr<GpuImage>> dead;
    {
        std::lock_guard lk(g_grave_lock);
        g_reuse_clock++;  // once per submit and present
        for (auto it = g_reusable.begin(); it != g_reusable.end();)
            if (it->second.first + 8 < g_reuse_clock) {
                g_grave.push_back({g_submitted + 1, std::move(it->second.second)});
                it = g_reusable.erase(it);
            } else {
                ++it;
            }
        // PATCH-REUSE-BUDGET: over the budget, the oldest parked images go first (age alone let the pile reach GBs).
        const uint64_t budget = reuse_budget_bytes();
        uint64_t held_bytes = 0;
        for (const auto& e : g_reusable) held_bytes += e.second.second ? e.second.second->bytes : 0;
        if (held_bytes > budget) {
            std::vector<std::pair<uint64_t, std::map<ReuseKey, std::pair<uint64_t, std::shared_ptr<GpuImage>>>::iterator>>
                by_age;
            by_age.reserve(g_reusable.size());
            for (auto it = g_reusable.begin(); it != g_reusable.end(); ++it) by_age.push_back({it->second.first, it});
            std::sort(by_age.begin(), by_age.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
            for (auto& [at, it] : by_age) {
                if (held_bytes <= budget) break;
                held_bytes -= it->second.second ? it->second.second->bytes : 0;
                g_grave.push_back({g_submitted + 1, std::move(it->second.second)});
                g_reusable.erase(it);
            }
        }
        if (g_reuse_clock % 3600 == 0 && g_reused) log("nvn/vk: %llu images reused", (unsigned long long)g_reused);
        auto done = std::stable_partition(g_grave.begin(), g_grave.end(),
                                          [&](const auto& e) { return e.first > completed; });
        const size_t total_done = size_t(g_grave.end() - done);
        constexpr size_t kMaxRetirePerCall = 12;
        const size_t take = total_done > kMaxRetirePerCall ? kMaxRetirePerCall : total_done;
        for (size_t i = 0; i < take; ++i) dead.push_back(std::move(done[i].second));
        // Re-park remaining completed entries with serial 0 so they drain smoothly over subsequent frames.
        for (size_t i = take; i < total_done; ++i) done[i].first = 0;
        g_grave.erase(done, done + take);
    lap(1);
    }
    std::vector<RetiredStagingBuffer> staging;
    std::vector<RetiredStagingBuffer> readbacks;
    {
        std::lock_guard lk(g_grave_lock);
        auto done = std::stable_partition(g_staging.begin(), g_staging.end(),
                                          [&](const auto& e) { return e.serial > completed; });
        for (auto it = done; it != g_staging.end(); ++it) staging.push_back(*it);
        g_staging.erase(done, g_staging.end());
        auto rdone = std::stable_partition(g_readback.begin(), g_readback.end(),
                                           [&](const auto& e) { return e.serial > completed; });
        for (auto it = rdone; it != g_readback.end(); ++it) readbacks.push_back(*it);
        g_readback.erase(rdone, g_readback.end());
    }
    for (auto r : readbacks) destroy_staging(r);
    const uint64_t staging_now=plat::monotonic_ns();
    g_staging_pool.trim(staging_now,10'000'000'000ull,destroy_staging);
    for(auto r:staging)if(!staging_reuse_on()||!g_staging_pool.retire(r,completed,staging_now,destroy_staging))destroy_staging(r);
    lap(2);
    // A shared image can be in `dead` once per texture that held it: it is free only when every remaining reference is
    // one of these entries (PATCH-GRAVE-SHARED).
    std::map<GpuImage*, uint32_t> held;
    for (auto& img : dead)
        if (img) held[img.get()]++;
    lap(3);
    for (auto& img : dead) {
        if (!img) continue;
        auto h = held.find(img.get());
        if (h == held.end()) continue;
        if (img.use_count() > long(h->second)) continue;  // a live texture still shares it: freed with the last one
        held.erase(h);
        forget_image_backing(*img);
        lap(4);
        if (!img->image) { img->disk_backing.reset(); continue; }
        forget_image_views(*img);
        lap(5);
        if (img->view) p_vkDestroyImageView(vk_device(), img->view, nullptr);
        lap(6);
        p_vkDestroyImage(vk_device(), img->image, nullptr);
        lap(7);
        if (img->memory) {
            if (dead.size() >= 64) release_bulk_image_memory(img->memory);
            else release_image_memory(img->memory);
        }
        lap(8); if(detailed){++count;bytes+=img->bytes;} // PATCH-IMAGE-MEMORY-CACHE
        // PATCH-MEMORY-ACCOUNTING
        g_image_live_bytes -= img->bytes, g_image_live_count--;
        image_stats_sub(img->nvn_format, img->bytes);  // PATCH-IMGSTATS
        img->image = VK_NULL_HANDLE, img->memory = VK_NULL_HANDLE, img->view = VK_NULL_HANDLE;
    }
    flush_pending_image_memory_frees(4);
    lap(8);
    if(detailed) {
        const auto entries=dead.size();
        held.clear();dead.clear();
        const auto elapsed=plat::monotonic_ns()-started;
        if(elapsed>=2000000ull||count>=64)
            log("retirement f=%llu entries=%zu destroyed=%llu KiB=%llu idle=%zu idleKiB=%llu total=%.3f trim=%.3f collect=%.3f staging=%.3f index=%.3f bookkeeping=%.3f views=%.3f mainView=%.3f image=%.3f memory=%.3f finish=%.3f ms",
                (unsigned long long)nx::g_frame.load(),entries,(unsigned long long)count,(unsigned long long)(bytes>>10),retirement_idle_count(),(unsigned long long)(retirement_idle_bytes()>>10),elapsed/1e6,
                times[0]/1e6,times[1]/1e6,times[2]/1e6,times[3]/1e6,times[4]/1e6,times[5]/1e6,times[6]/1e6,times[7]/1e6,times[8]/1e6,(elapsed-(mark-started))/1e6);
    }
}

// Images of destroyed textures are freed once no submit can use them: the one being recorded now included (a replay
// on another thread may hold it), hence the serial after the last submitted. Before the graveyard no image was ever
// freed: the opening creates textures continuously and the process reached 85 GB (the machine froze).
Texture::~Texture() {
    if (watched) plat::write_watch_remove(memory);
    if (!image) return;
    // A deferred Texture destructor can run after its pool was finalized and
    // even after a new pool reused the host address. Its old GPU range must not
    // repopulate the reuse cache with contents from the previous allocation.
    const bool live_storage = !image->backing_released && pool_storage_live(memory);
    std::lock_guard lk(g_grave_lock);
    if (image->rendered && image->image && memory && live_storage) {
        auto& slot = g_reusable[reuse_key(*this)];
        if (slot.second) g_grave.push_back({g_submitted + 1, std::move(slot.second)});
        slot = {g_reuse_clock, std::move(image)};
        return;
    }
    g_grave.push_back({g_submitted + 1, std::move(image)});
}

void retire_image(std::shared_ptr<GpuImage> image) {
    if (!image) return;
    std::lock_guard lk(g_grave_lock);
    g_grave.push_back({g_submitted + 1, std::move(image)});
}

void release_reusable_images(uint64_t memory, uint64_t size) {
    if (!memory || !size) return;
    std::lock_guard lk(g_grave_lock);
    for (auto it = g_reusable.lower_bound(ReuseKey{memory});
         it != g_reusable.end() && it->first.memory - memory < size;) {
        const uint64_t address = it->first.memory;
        if (address >= memory && address - memory < size && !pool_storage_live(address)) {
            if (it->second.second) it->second.second->backing_released = true;
            g_grave.push_back({g_submitted + 1, std::move(it->second.second)});
            it = g_reusable.erase(it);
        } else ++it;
    }
}

// A host-visible buffer of its own for one big texture upload: the ring is 256 MB, and a scene load with ASTC decoded
// to RGBA8 staged 312 MB in one submit, wrapping over its own data before the GPU had copied it (DEBUG-2 #72). Freed
// once the submit being recorded is retired (as images in the grave). Falls back to the ring if allocation fails.
Upload staging_alloc(uint64_t size) {
    ResourceWorkScope staging_work(ResourceWorkKind::StagingAllocate,0,0,0,0,size,true);
    g_staging_count++, g_staging_bytes += size;
    if(staging_reuse_on())if(auto reused=g_staging_pool.take(size)){
        reused->serial=g_submitted+1;
        std::lock_guard lk(g_grave_lock);g_staging.push_back(*reused);
        return {reused->buffer,0,reused->mapped};
    }
    VkDevice d = vk_device();
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    if (p_vkCreateBuffer(d, &bi, nullptr, &buffer) != VK_SUCCESS) return upload_alloc(size, 16);
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(d, buffer, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* p = nullptr;
    VkResult allocation=p_vkAllocateMemory(d,&ai,nullptr,&memory);
    if(allocation!=VK_SUCCESS&&allocation!=VK_ERROR_DEVICE_LOST&&g_staging_pool.count()){
        g_staging_pool.drain(destroy_staging);memory=VK_NULL_HANDLE;allocation=p_vkAllocateMemory(d,&ai,nullptr,&memory);
    }
    if(allocation!=VK_SUCCESS)memory=VK_NULL_HANDLE;
    if (allocation != VK_SUCCESS || p_vkBindBufferMemory(d, buffer, memory, 0) ||
        p_vkMapMemory(d, memory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
        p_vkDestroyBuffer(d, buffer, nullptr);
        if (memory) p_vkFreeMemory(d, memory, nullptr);
        return upload_alloc(size, 16);
    }
    std::lock_guard lk(g_grave_lock);
    g_staging.push_back({g_submitted+1,size,req.size,0,buffer,memory,static_cast<uint8_t*>(p)});
    return {buffer, 0, static_cast<uint8_t*>(p)};
}

// Dedicated host-cached staging buffer for GPU->CPU linear texture readback.
// Uses the persistent 64 MiB HOST_CACHED write-back ring (avoiding per-call
// vkCreateBuffer + vkAllocateMemory kernel allocations 13x/frame) and falls back
// to a standalone allocation only for oversized (>32 MiB) readbacks.
Upload readback_alloc(uint64_t size) {
    if (size && size <= (32ull << 20)) return writeback_upload_alloc(size, 16);
    VkDevice d = vk_device();
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    if (p_vkCreateBuffer(d, &bi, nullptr, &buffer) != VK_SUCCESS) return upload_alloc(size, 16);
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(d, buffer, &req);
    constexpr VkMemoryPropertyFlags kPlain =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr VkMemoryPropertyFlags kCached = kPlain | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    VkPhysicalDeviceMemoryProperties mp{};
    p_vkGetPhysicalDeviceMemoryProperties(vk_physical(), &mp);
    uint32_t mtype = UINT32_MAX;
    for (uint32_t k = 0; k < mp.memoryTypeCount; ++k) {
        if (((req.memoryTypeBits >> k) & 1u) && (mp.memoryTypes[k].propertyFlags & kCached) == kCached) {
            mtype = k;
            break;
        }
    }
    if (mtype == UINT32_MAX) mtype = memory_type(req.memoryTypeBits, kPlain);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mtype;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* p = nullptr;
    if (p_vkAllocateMemory(d, &ai, nullptr, &memory) != VK_SUCCESS ||
        p_vkBindBufferMemory(d, buffer, memory, 0) != VK_SUCCESS ||
        p_vkMapMemory(d, memory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
        if (buffer) p_vkDestroyBuffer(d, buffer, nullptr);
        if (memory) p_vkFreeMemory(d, memory, nullptr);
        return upload_alloc(size, 16);
    }
    std::lock_guard lk(g_grave_lock);
    g_readback.push_back({g_submitted + 1, size, req.size, 0, buffer, memory, static_cast<uint8_t*>(p)});
    return {buffer, 0, static_cast<uint8_t*>(p)};
}

std::shared_ptr<GpuImage> reuse_image(const Texture& t) {
    // Off unless NX_IMAGE_REUSE=1: a CPU-written texture placed over a freed render target's memory would sample the
    // old render, and swizzle/alpha_from_r come from the old texture (review of #34). The pass breaks it avoided came
    // mostly from destroyed pool textures (fixed separately).
    // On by default (NX_IMAGE_REUSE=0 turns it off): the course's player samples AO/ambient targets of a destroyed
    // texture object two frames later (DEBUG.md #39); without the reused image they were black (a dark Mario).
    static const bool off = [] {
        const char* e = std::getenv("NX_IMAGE_REUSE");
        return e && e[0] == '0';
    }();
    if (!t.memory || off) return nullptr;
    std::lock_guard lk(g_grave_lock);
    auto it = g_reusable.find(reuse_key(t));
    if (it == g_reusable.end()) return nullptr;
    std::shared_ptr<GpuImage> img = std::move(it->second.second);
    g_reusable.erase(it);
    g_reused++;
    return img;
}

// PATCH-HOLDER-STATS: the live image bytes by holder. A byte count alone could not say whether the boot spike sat in
// textures the game still references, in the reuse cache, or in the graveyard awaiting a serial; the three want
// different bounds, and only the last two are the port's own policy (any resize of a live target needs its image).
// Under the grave lock (the grave and reuse are) and objects_lock (the live textures are), taken in that order: every
// path that frees takes the GPU lock first, so nothing here can invert them.
void image_holder_log() {
    static const bool on = std::getenv("NX_HOLDER_STATS") != nullptr;
    if (!on) return;
    ImageHolderInventory inventory;
    uint64_t reuse_bytes = 0, reuse_count = 0, grave_bytes = 0, grave_count = 0;
    {
        std::lock_guard lk(g_grave_lock);
        std::map<GpuImage*, uint64_t> seen;  // a shared image once, as free_retired_images accounts it
        for (auto& e : g_reusable) {
            if (e.second.second) inventory.add(ImageHolder::Reuse, e.second.second.get(), e.second.second->bytes);
            if (e.second.second && seen.emplace(e.second.second.get(), e.second.second->bytes).second)
                reuse_bytes += e.second.second->bytes, reuse_count++;
        }
        for (auto& e : g_grave) {
            if (e.second) inventory.add(ImageHolder::Graveyard, e.second.get(), e.second->bytes);
            if (e.second && seen.emplace(e.second.get(), e.second->bytes).second)
                grave_bytes += e.second->bytes, grave_count++;
        }
    }
    uint64_t live_bytes = 0, live_count = 0, retired_bytes = 0, retired_count = 0;
    // PATCH-HOLDER-STATS: the live images by guest storage. Two very different situations produce the same total: many
    // storages each with one image (the game's own working set), or a few storages with one image per size (a dynamic
    // resolution target keeping every step, which is the port's own doing). The fix differs, so say which.
    // Counted per image, not per texture: the game keeps several NVNtextures over one storage and they share the
    // GpuImage (nvn_image.cpp), so summing each texture's image counted the same allocation dozens of times.
    struct MemUse {
        uint32_t images = 0;
        uint64_t bytes = 0;
        std::vector<std::pair<uint32_t, uint32_t>> sizes;
        std::vector<uint64_t> offsets;  // distinct texture offsets (capped): 1 means one storage re-made at many sizes
        std::vector<uint64_t> pools;
        // Who holds them: a pool's descriptor copy (guest >= kSnapshot) or a live texture, and a sample of the handles
        // with their image size, which says whether one storage is re-made per size or per slot.
        uint32_t snapshots = 0;
        std::vector<std::string> who;
    };
    std::map<uint64_t, MemUse> by_mem;
    std::map<GpuImage*, uint64_t> seen_live;
    // PATCH-SNAPSHOT-ORPHANS: a pool makes a descriptor copy of every texture it registers and drops it when the slot
    // is re-registered, but nothing drops them when the pool itself is finalized or re-initialized. Each copy can hold
    // an image, so the question is whether the copies still alive are named by a pool or merely left behind. Counted
    // under the same lock as the image walk so the two figures describe the same instant.
    uint64_t orphan_snapshots = 0, orphan_bytes = 0, listed_snapshots = 0;
    {
        std::lock_guard lk(objects_lock());
        std::set<uint64_t> named;
        for (auto& [pool_guest, pool_o] : objects())
            if (auto* d = dynamic_cast<DescriptorPool*>(pool_o.get()); d)
                for (auto& entry : d->snapshots) named.insert(entry.second);
        for (auto& [guest, o] : objects())
            if (guest >= kSnapshot && !named.count(guest))
                if (auto* t = dynamic_cast<Texture*>(o.get()); t && t->image && t->image->image)
                    orphan_snapshots++, orphan_bytes += t->image->bytes;
        listed_snapshots = named.size();
    }
    {
        std::lock_guard lk(objects_lock());
        for (auto& [guest, o] : objects())
            if (auto* t = dynamic_cast<Texture*>(o.get()); t && t->image && t->image->image) {
                inventory.add(ImageHolder::Texture, t->image.get(), t->image->bytes);
                if (!seen_live.emplace(t->image.get(), t->image->bytes).second) continue;
                live_bytes += t->image->bytes, live_count++;
                MemUse& m = by_mem[t->memory];
                m.images++, m.bytes += t->image->bytes;
                if (m.sizes.size() < 64) m.sizes.push_back({t->image->width, t->image->height});
                auto add = [](std::vector<uint64_t>& v, uint64_t x) {
                    if (std::find(v.begin(), v.end(), x) == v.end() && v.size() < 16) v.push_back(x);
                };
                add(m.offsets, t->offset), add(m.pools, t->pool);
                if (guest >= kSnapshot) m.snapshots++;
                if (m.who.size() < 6) {
                    char b[128];
                    std::snprintf(b, sizeof b, "%s:%llx t%u f%x %ux%u", guest >= kSnapshot ? "snap" : "tex",
                                  (unsigned long long)(guest >= kSnapshot ? guest - kSnapshot : guest), t->target,
                                  t->format, t->image->width, t->image->height);
                    m.who.push_back(b);
                }
            }
    }
    // Textures the game re-created or finalized that no replay has drained yet: still alive, still holding their
    // images, and (unless this says so) invisible in every bucket above. The accessor takes objects_lock itself.
    for_each_deferred_object([&](Object& o) {
        auto* t = dynamic_cast<Texture*>(&o);
        if (!t || !t->image || !t->image->image) return;
        inventory.add(ImageHolder::Deferred, t->image.get(), t->image->bytes);
        if (!seen_live.emplace(t->image.get(), t->image->bytes).second) return;
        retired_bytes += t->image->bytes, retired_count++;
    });
    image_paging_log();
    uint64_t descriptor_idle = 0, descriptor_unknown_write = 0;
    std::set<const GpuImage*> idle_seen;
    const auto frame = g_frame.load();
    for (const auto& owner : cached_image_owners()) {
        const auto* image = owner.image;
        inventory.add(owner.descriptor ? ImageHolder::Descriptor : ImageHolder::Synthetic, image, image->bytes);
        if (owner.descriptor && frame > owner.last_used_frame && frame - owner.last_used_frame > 2 && idle_seen.insert(image).second) {
            descriptor_idle += image->bytes;
            if (image->rendered && !image->rendered_at) descriptor_unknown_write += image->bytes;
        }
        if (!seen_live.emplace(const_cast<GpuImage*>(image), image->bytes).second) continue;
        auto& m = by_mem[owner.memory];
        ++m.images; m.bytes += image->bytes;
        if (m.sizes.size() < 64) m.sizes.push_back({image->width, image->height});
        if (m.who.size() < 6) m.who.push_back(owner.descriptor ? "descriptor-cache" : "synthetic-target");
    }
    const auto descriptor = inventory.buckets[unsigned(ImageHolder::Descriptor)];
    const auto synthetic = inventory.buckets[unsigned(ImageHolder::Synthetic)];
    const auto allocated = g_image_live_bytes.load();
    log("nvn/vk: image ownership: descriptor cache %llu (%llu MiB), synthetic targets %llu (%llu MiB), "
        "unique covered %llu (%llu MiB), global %llu (%llu MiB), unaccounted %llu MiB; "
        "descriptor idle %llu MiB, idle unknown-write %llu MiB (buckets overlap; GPU allocations, not process RAM)",
        (unsigned long long)descriptor.images, (unsigned long long)(descriptor.bytes >> 20),
        (unsigned long long)synthetic.images, (unsigned long long)(synthetic.bytes >> 20),
        (unsigned long long)inventory.unique.images, (unsigned long long)(inventory.unique.bytes >> 20),
        (unsigned long long)g_image_live_count.load(), (unsigned long long)(allocated >> 20),
        (unsigned long long)((allocated > inventory.unique.bytes ? allocated - inventory.unique.bytes : 0) >> 20),
        (unsigned long long)(descriptor_idle >> 20), (unsigned long long)(descriptor_unknown_write >> 20));
    log("nvn/vk: image holders: live textures %llu (%llu MB), retired not drained %llu (%llu MB), parked for reuse %llu "
        "(%llu MB), graveyard %llu (%llu MB), pool snapshots named %llu, orphaned %llu (%llu MB)",
        (unsigned long long)live_count, (unsigned long long)(live_bytes >> 20), (unsigned long long)retired_count,
        (unsigned long long)(retired_bytes >> 20), (unsigned long long)reuse_count,
        (unsigned long long)(reuse_bytes >> 20), (unsigned long long)grave_count,
        (unsigned long long)(grave_bytes >> 20), (unsigned long long)listed_snapshots,
        (unsigned long long)orphan_snapshots, (unsigned long long)(orphan_bytes >> 20));
    // The ten storages holding the most images: several images on one storage means the same guest memory was
    // materialized at more than one size, which no guest allocation change justifies.
    std::vector<std::pair<uint64_t, MemUse*>> top;
    top.reserve(by_mem.size());
    for (auto& e : by_mem) top.push_back({e.first, &e.second});
    std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.second->images > b.second->images; });
    if (top.size() > 10) top.resize(10);
    for (auto& [mem, m] : top) {
        if (m->images < 2) break;
        std::string sizes;
        for (std::size_t k = 0; k < m->sizes.size() && k < 8; k++) {
            if (k) sizes += ' ';
            sizes += std::to_string(m->sizes[k].first) + "x" + std::to_string(m->sizes[k].second);
        }
        std::string who;
        for (std::size_t k = 0; k < m->who.size(); k++) who += (k ? " " : "") + m->who[k];
        log("nvn/vk: image holders: mem %llx holds %u images (%llu MB) offsets %zu pools %zu snapshots %u :: %s | %s",
            (unsigned long long)mem, m->images, (unsigned long long)(m->bytes >> 20), m->offsets.size(), m->pools.size(),
            m->snapshots, sizes.c_str(), who.c_str());
    }
}

}  // namespace nx::nvn
