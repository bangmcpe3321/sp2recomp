// Multi-threaded replay module for candidate-clean-rustendo-fast6:
//   - Component 3A: BatchUploadQueue (NX_BATCH_UPLOAD_COPY=1) — batches <=64 KiB fresh upload
//     copies and fans them out across W persistent worker threads in a single barrier-synchronized burst.
//   - Component 3B: Parallel Secondary Command Buffer Recording (NX_PARALLEL_REPLAY=N) — records
//     dynamic-rendering pass draws into K secondary command buffers in parallel using
//     VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT + vkCmdExecuteCommands.
// Zero-overhead when env toggles are off.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <emmintrin.h>
#endif

#include "nvn_vk.h"
#include "nvn_fast6_eds3.h"  // [FAST6-EDS3]
#include "parallel_upload_prepare.h"

namespace nx::nvn {

VkDevice vk_device();
PFN_vkGetDeviceProcAddr vk_device_proc();
PFN_vkCmdExecuteCommands vk_cmd_execute_commands();
uint32_t frame_slot_index();

inline int parallel_replay_workers() {
    static const int w = [] {
        const char* e = std::getenv("NX_PARALLEL_REPLAY");
        if (!e || !*e) return 0;
        int n = std::atoi(e);
        if (n < 0) return 0;
        if (n > 6) return 6;
        return n;
    }();
    return w;
}

inline bool batch_upload_copy_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_BATCH_UPLOAD_COPY");
        return e && e[0] == '1';
    }();
    return on;
}

struct ParallelReplayStats {
    std::atomic<uint64_t> passes{0};
    std::atomic<uint64_t> parallel_passes{0};
    std::atomic<uint64_t> draws_batched{0};
    std::atomic<uint64_t> batch_uploads{0};
};
inline ParallelReplayStats g_parallel_replay_stats;

struct BatchUploadItem {
    uint8_t* dst = nullptr;
    const uint8_t* src = nullptr;
    size_t size = 0;
    size_t padded = 0;
};

struct RecordedDraw {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    uint32_t set_count = 0;
    VkDescriptorSet sets[4]{};
    uint32_t dyn_count = 0;
    uint32_t dyn_offsets[64]{};
    uint32_t vb_mask = 0;
    VkBuffer vbs[16]{};
    VkDeviceSize vb_offs[16]{};
    bool indexed = false;
    VkBuffer ib = VK_NULL_HANDLE;
    VkDeviceSize ib_off = 0;
    VkIndexType ib_type = VK_INDEX_TYPE_UINT16;
    VkViewport vp{};
    VkRect2D sc{};
    float blend_const[4]{};
    uint32_t raster[10]{};  // stencil refs[2], compare[2], write[2], bias bits[3], slack[1]
    float bias_units = 0.0f;
    float bias_clamp = 0.0f;
    float bias_factor = 0.0f;
    uint32_t pipeline_dynamic[16]{};
    bool has_pipeline_dynamic = false;
    Fast6Eds3Captured eds3{};  // [FAST6-EDS3]
    uint8_t draw_kind = 0;  // 0=Draw, 1=DrawIndexed, 2=DrawIndirect, 3=DrawIndexedIndirect
    uint32_t count = 0;     // vertex_count or index_count
    uint32_t instance_count = 1;
    uint32_t first = 0;     // first_vertex or first_index
    int32_t vertex_offset = 0;
    uint32_t first_instance = 0;
    uint32_t instance_chunk = 0;  // 0 means single call with instance_count
    VkBuffer indirect_buf = VK_NULL_HANDLE;
    VkDeviceSize indirect_off = 0;
    uint32_t indirect_count = 0;
    uint32_t indirect_stride = 0;
};

// Dynamic pipeline state command pointers loaded cleanly once for thread-safe worker recording.
struct ParallelDynamicCmds {
    PFN_vkCmdSetCullMode cull = nullptr;
    PFN_vkCmdSetFrontFace front = nullptr;
    PFN_vkCmdSetDepthBiasEnable depth_bias = nullptr;
    PFN_vkCmdSetDepthTestEnable depth_test = nullptr;
    PFN_vkCmdSetDepthWriteEnable depth_write = nullptr;
    PFN_vkCmdSetDepthCompareOp depth_compare = nullptr;
    PFN_vkCmdSetDepthBoundsTestEnable depth_bounds = nullptr;
    PFN_vkCmdSetStencilTestEnable stencil_test = nullptr;
    PFN_vkCmdSetStencilOp stencil_op = nullptr;
    bool loaded = false;

    void ensure_loaded() {
        if (loaded) return;
        loaded = true;
        VkDevice dev = vk_device();
        auto gdpa = vk_device_proc();
        if (!dev || !gdpa) return;
        cull = reinterpret_cast<PFN_vkCmdSetCullMode>(gdpa(dev, "vkCmdSetCullMode"));
        front = reinterpret_cast<PFN_vkCmdSetFrontFace>(gdpa(dev, "vkCmdSetFrontFace"));
        depth_bias = reinterpret_cast<PFN_vkCmdSetDepthBiasEnable>(gdpa(dev, "vkCmdSetDepthBiasEnable"));
        depth_test = reinterpret_cast<PFN_vkCmdSetDepthTestEnable>(gdpa(dev, "vkCmdSetDepthTestEnable"));
        depth_write = reinterpret_cast<PFN_vkCmdSetDepthWriteEnable>(gdpa(dev, "vkCmdSetDepthWriteEnable"));
        depth_compare = reinterpret_cast<PFN_vkCmdSetDepthCompareOp>(gdpa(dev, "vkCmdSetDepthCompareOp"));
        depth_bounds = reinterpret_cast<PFN_vkCmdSetDepthBoundsTestEnable>(gdpa(dev, "vkCmdSetDepthBoundsTestEnable"));
        stencil_test = reinterpret_cast<PFN_vkCmdSetStencilTestEnable>(gdpa(dev, "vkCmdSetStencilTestEnable"));
        stencil_op = reinterpret_cast<PFN_vkCmdSetStencilOp>(gdpa(dev, "vkCmdSetStencilOp"));
    }
};

class ParallelReplayPool {
public:
    static constexpr uint32_t kMaxSlots = 8;
    static constexpr uint32_t kMaxWorkers = 6;

    void set_queue_family(uint32_t family) { queue_family_ = family; }

    void ensure_started(uint32_t needed_workers) {
        if (started_.load(std::memory_order_acquire)) return;
        std::lock_guard<std::mutex> lk(start_mu_);
        if (started_.load(std::memory_order_relaxed)) return;
        uint32_t count = std::min(needed_workers, kMaxWorkers);
        if (count < 2) count = 0;
        // Worker 0 runs inline on the calling thread; spawn (count - 1) background workers.
        const uint32_t bg = count > 1 ? count - 1 : 0;
        worker_count_ = count;
        stopping_.store(false, std::memory_order_relaxed);
        threads_.reserve(bg);
        try {
            for (uint32_t i = 0; i < bg; ++i) {
                threads_.emplace_back([this, idx = i + 1] { worker_loop(idx); });
            }
        } catch (...) {
            stop_threads();
            worker_count_ = 0;
        }
        started_.store(true, std::memory_order_release);
    }

    uint32_t active_workers() const { return worker_count_; }

    // Dispatch task(worker_idx) for worker_idx in [0, count).
    // Worker 0 always runs on the calling thread; [1, count) run on persistent worker threads.
    void dispatch(uint32_t count, const std::function<void(uint32_t)>& task) {
        if (count <= 1) {
            if (count == 1) task(0);
            return;
        }
        ensure_started(std::max(count, uint32_t(parallel_replay_workers())));
        if (worker_count_ < 2) {
            for (uint32_t i = 0; i < count; ++i) task(i);
            return;
        }
        const uint32_t k = std::min(count, worker_count_);
        const uint32_t bg = k - 1;
        {
            std::lock_guard<std::mutex> lk(mu_);
            current_task_ = &task;
            dispatch_count_.store(k, std::memory_order_relaxed);
            remaining_.store(int32_t(bg), std::memory_order_release);
            gen_.fetch_add(1, std::memory_order_release);
        }
        cv_work_.notify_all();
        // Calling thread executes slice 0 immediately.
        task(0);
        // Brief low-latency spin before sleeping on CV.
        for (int spin = 0; spin < 200; ++spin) {
            if (remaining_.load(std::memory_order_acquire) == 0) {
                current_task_ = nullptr;
                return;
            }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
            _mm_pause();
#endif
        }
        std::unique_lock<std::mutex> lk(mu_);
        cv_done_.wait(lk, [&] { return remaining_.load(std::memory_order_acquire) == 0; });
        current_task_ = nullptr;
    }

    VkCommandBuffer acquire_secondary(uint32_t slot_idx, uint32_t worker_idx) {
        if (slot_idx >= kMaxSlots || worker_idx >= kMaxWorkers) return VK_NULL_HANDLE;
        WorkerPool& wp = pools_[slot_idx][worker_idx];
        VkDevice dev = vk_device();
        if (!wp.pool) {
            VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            pci.queueFamilyIndex = queue_family_;
            if (vk::p_vkCreateCommandPool(dev, &pci, nullptr, &wp.pool) != VK_SUCCESS)
                return VK_NULL_HANDLE;
        }
        if (wp.used == wp.cbs.size()) {
            VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            cai.commandPool = wp.pool;
            cai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
            cai.commandBufferCount = 1;
            VkCommandBuffer cb = VK_NULL_HANDLE;
            if (vk::p_vkAllocateCommandBuffers(dev, &cai, &cb) != VK_SUCCESS)
                return VK_NULL_HANDLE;
            wp.cbs.push_back(cb);
        }
        return wp.cbs[wp.used++];
    }

    void reset_slot(uint32_t slot_idx) {
        if (slot_idx >= kMaxSlots) return;
        VkDevice dev = vk_device();
        for (uint32_t w = 0; w < kMaxWorkers; ++w) {
            WorkerPool& wp = pools_[slot_idx][w];
            if (wp.pool && wp.used > 0) {
                vk::p_vkResetCommandPool(dev, wp.pool, 0);
                wp.used = 0;
            }
        }
    }

    void shutdown() {
        stop_threads();
        VkDevice dev = vk_device();
        if (dev) {
            for (uint32_t s = 0; s < kMaxSlots; ++s) {
                for (uint32_t w = 0; w < kMaxWorkers; ++w) {
                    WorkerPool& wp = pools_[s][w];
                    if (wp.pool) {
                        vk::p_vkDestroyCommandPool(dev, wp.pool, nullptr);
                        wp.pool = VK_NULL_HANDLE;
                        wp.cbs.clear();
                        wp.used = 0;
                    }
                }
            }
        }
        worker_count_ = 0;
        started_.store(false, std::memory_order_release);
    }

    ~ParallelReplayPool() { stop_threads(); }

private:
    struct WorkerPool {
        VkCommandPool pool = VK_NULL_HANDLE;
        std::vector<VkCommandBuffer> cbs;
        size_t used = 0;
    };

    void worker_loop(uint32_t worker_idx) {
        uint64_t seen = 0;
        for (;;) {
            // Brief spin for low-latency wakeup.
            bool woken = false;
            for (int spin = 0; spin < 200; ++spin) {
                if (stopping_.load(std::memory_order_acquire)) return;
                if (gen_.load(std::memory_order_acquire) != seen) {
                    woken = true;
                    break;
                }
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
                _mm_pause();
#endif
            }
            if (!woken) {
                std::unique_lock<std::mutex> lk(mu_);
                cv_work_.wait(lk, [&] {
                    return stopping_.load(std::memory_order_acquire) ||
                           gen_.load(std::memory_order_acquire) != seen;
                });
                if (stopping_.load(std::memory_order_acquire)) return;
            }
            seen = gen_.load(std::memory_order_acquire);
            const uint32_t k = dispatch_count_.load(std::memory_order_relaxed);
            if (worker_idx < k && current_task_) {
                (*current_task_)(worker_idx);
                if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                    std::lock_guard<std::mutex> lk(mu_);
                    cv_done_.notify_one();
                }
            }
        }
    }

    void stop_threads() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stopping_.store(true, std::memory_order_release);
        }
        cv_work_.notify_all();
        for (auto& t : threads_) {
            if (t.joinable()) t.join();
        }
        threads_.clear();
    }

    uint32_t queue_family_ = 0;
    uint32_t worker_count_ = 0;
    std::atomic<bool> started_{false};
    std::atomic<bool> stopping_{false};
    std::atomic<uint64_t> gen_{0};
    std::atomic<uint32_t> dispatch_count_{0};
    std::atomic<int32_t> remaining_{0};
    const std::function<void(uint32_t)>* current_task_ = nullptr;
    std::mutex start_mu_;
    std::mutex mu_;
    std::condition_variable cv_work_;
    std::condition_variable cv_done_;
    std::vector<std::thread> threads_;
    WorkerPool pools_[kMaxSlots][kMaxWorkers]{};
};

inline ParallelReplayPool& parallel_replay_pool() {
    static ParallelReplayPool pool;
    return pool;
}

inline ParallelDynamicCmds& parallel_dynamic_cmds() {
    static ParallelDynamicCmds cmds;
    return cmds;
}

inline void parallel_replay_set_queue_family(uint32_t family) {
    parallel_replay_pool().set_queue_family(family);
}

inline void parallel_replay_reset_slot(uint32_t slot_idx) {
    parallel_replay_pool().reset_slot(slot_idx);
}

inline VkCommandBuffer parallel_replay_acquire_secondary(uint32_t slot_idx, uint32_t worker_idx) {
    return parallel_replay_pool().acquire_secondary(slot_idx, worker_idx);
}

inline void parallel_replay_dispatch(uint32_t count, const std::function<void(uint32_t)>& task) {
    parallel_replay_pool().dispatch(count, task);
}

inline void parallel_replay_shutdown() {
    parallel_replay_pool().shutdown();
}

// Component 3A: BatchUploadQueue for <=64 KiB fresh upload copies.
class BatchUploadQueue {
public:
    static constexpr size_t kMaxItems = 256;
    static constexpr size_t kMaxBytes = 2u << 20;  // 2 MiB

    BatchUploadQueue() { items_.reserve(kMaxItems); }

    void enqueue(uint8_t* dst, const uint8_t* src, size_t size, size_t padded) {
        if (!dst || !padded) return;
        items_.push_back({dst, src, size, padded});
        total_bytes_ += padded;
        if (items_.size() >= kMaxItems || total_bytes_ >= kMaxBytes) {
            flush();
        }
    }

    void flush() {
        const size_t n = items_.size();
        if (!n) return;
        const int workers = std::max(parallel_replay_workers(), batch_upload_copy_enabled() ? 4 : 0);
        if (n < 8 || total_bytes_ < (64u << 10) || workers < 2) {
            for (const auto& it : items_) {
                serial_upload_prepare(it.dst, it.src, it.size, it.padded);
            }
            upload_worker_store_fence();
        } else {
            const uint32_t k = uint32_t(std::min<size_t>(size_t(std::min(workers, 6)), n));
            const auto* data = items_.data();
            parallel_replay_dispatch(k, [data, n, k](uint32_t w) {
                const size_t begin = (n * size_t(w)) / size_t(k);
                const size_t end = (n * size_t(w + 1)) / size_t(k);
                for (size_t i = begin; i < end; ++i) {
                    const auto& it = data[i];
                    serial_upload_prepare(it.dst, it.src, it.size, it.padded);
                }
                upload_worker_store_fence();
            });
        }
        g_parallel_replay_stats.batch_uploads.fetch_add(n, std::memory_order_relaxed);
        items_.clear();
        total_bytes_ = 0;
    }

    bool empty() const { return items_.empty(); }

private:
    std::vector<BatchUploadItem> items_;
    size_t total_bytes_ = 0;
};

inline BatchUploadQueue& batch_upload_queue() {
    static BatchUploadQueue q;
    return q;
}

inline void batch_upload_enqueue(uint8_t* dst, const uint8_t* src, size_t size, size_t padded) {
    batch_upload_queue().enqueue(dst, src, size, padded);
}

inline void batch_upload_flush() {
    if (!batch_upload_queue().empty()) batch_upload_queue().flush();
}

// Records a contiguous slice [begin, end) of RecordedDraw entries into `cb`
// with a stack-local redundant-state cache (ZERO global reads or writes on worker threads!).
inline void record_draw_slice(VkCommandBuffer cb, const RecordedDraw* draws, size_t begin, size_t end,
                              const ParallelDynamicCmds& dcmds) {
    if (begin >= end) return;
    struct LocalBound {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        uint32_t set_count = 0;
        VkDescriptorSet sets[4]{};
        uint32_t dyn_count = 0;
        uint32_t dyn_offsets[64]{};
        uint32_t vb_mask = 0;
        VkBuffer vbs[16]{};
        VkDeviceSize vb_offs[16]{};
        bool has_ib = false;
        VkBuffer ib = VK_NULL_HANDLE;
        VkDeviceSize ib_off = 0;
        VkIndexType ib_type = VK_INDEX_TYPE_UINT16;
        bool has_vp = false;
        VkViewport vp{};
        bool has_sc = false;
        VkRect2D sc{};
        bool has_blend = false;
        float blend[4]{};
        bool has_raster = false;
        uint32_t raster[10]{};
        bool has_pdyn = false;
        uint32_t pdyn[16]{};
        Fast6Eds3Bound eds3{};  // [FAST6-EDS3]
    } lb;

    for (size_t i = begin; i < end; ++i) {
        const RecordedDraw& d = draws[i];
        if (d.pipeline != lb.pipeline) {
            vk::p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d.pipeline);
            lb.pipeline = d.pipeline;
        }
        if (d.has_pipeline_dynamic && dcmds.cull) {
            auto pchanged = [&](unsigned first, unsigned count = 1) {
                return !lb.has_pdyn ||
                       std::memcmp(lb.pdyn + first, d.pipeline_dynamic + first, count * sizeof(uint32_t)) != 0;
            };
            const uint32_t* v = d.pipeline_dynamic;
            if (pchanged(0)) dcmds.cull(cb, v[0]);
            if (pchanged(1)) dcmds.front(cb, VkFrontFace(v[1]));
            if (pchanged(2)) dcmds.depth_bias(cb, v[2]);
            if (pchanged(3)) dcmds.depth_test(cb, v[3]);
            if (pchanged(4)) dcmds.depth_write(cb, v[4]);
            if (pchanged(5)) dcmds.depth_compare(cb, VkCompareOp(v[5]));
            if (pchanged(6)) dcmds.depth_bounds(cb, v[6]);
            if (pchanged(7)) dcmds.stencil_test(cb, v[7]);
            if (pchanged(8, 4))
                dcmds.stencil_op(cb, VK_STENCIL_FACE_FRONT_BIT, VkStencilOp(v[8]), VkStencilOp(v[9]),
                                 VkStencilOp(v[10]), VkCompareOp(v[11]));
            if (pchanged(12, 4))
                dcmds.stencil_op(cb, VK_STENCIL_FACE_BACK_BIT, VkStencilOp(v[12]), VkStencilOp(v[13]),
                                 VkStencilOp(v[14]), VkCompareOp(v[15]));
            std::memcpy(lb.pdyn, v, sizeof(lb.pdyn));
            lb.has_pdyn = true;
        }
        if (d.eds3.bits) {  // [FAST6-EDS3]
            fast6_eds3_emit(cb, fast6_eds3(), d.eds3, lb.eds3);
        }
        if (d.set_count > 0) {
            bool same_sets = (d.layout == lb.layout && d.set_count == lb.set_count && d.dyn_count == lb.dyn_count &&
                              std::memcmp(d.sets, lb.sets, d.set_count * sizeof(VkDescriptorSet)) == 0 &&
                              (d.dyn_count == 0 ||
                               std::memcmp(d.dyn_offsets, lb.dyn_offsets, d.dyn_count * sizeof(uint32_t)) == 0));
            if (!same_sets) {
                for (uint32_t k = 0; k < d.set_count;) {
                    if (!d.sets[k]) { ++k; continue; }
                    uint32_t run = 1;
                    while (k + run < d.set_count && d.sets[k + run]) ++run;
                    const uint32_t dc = (k == 0) ? d.dyn_count : 0;
                    vk::p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, d.layout, k, run,
                                                  d.sets + k, dc, dc ? d.dyn_offsets : nullptr);
                    k += run;
                }
                lb.layout = d.layout;
                lb.set_count = d.set_count;
                std::memcpy(lb.sets, d.sets, d.set_count * sizeof(VkDescriptorSet));
                lb.dyn_count = d.dyn_count;
                if (d.dyn_count) std::memcpy(lb.dyn_offsets, d.dyn_offsets, d.dyn_count * sizeof(uint32_t));
            }
        }
        uint32_t m = d.vb_mask;
        while (m) {
            uint32_t s = uint32_t(__builtin_ctz(m));
            m &= m - 1;
            if (!(lb.vb_mask & (1u << s)) || lb.vbs[s] != d.vbs[s] || lb.vb_offs[s] != d.vb_offs[s]) {
                vk::p_vkCmdBindVertexBuffers(cb, s, 1, &d.vbs[s], &d.vb_offs[s]);
                lb.vbs[s] = d.vbs[s];
                lb.vb_offs[s] = d.vb_offs[s];
                lb.vb_mask |= (1u << s);
            }
        }
        if (!lb.has_vp || std::memcmp(&lb.vp, &d.vp, sizeof(VkViewport)) != 0) {
            vk::p_vkCmdSetViewport(cb, 0, 1, &d.vp);
            lb.vp = d.vp;
            lb.has_vp = true;
        }
        if (!lb.has_sc || std::memcmp(&lb.sc, &d.sc, sizeof(VkRect2D)) != 0) {
            vk::p_vkCmdSetScissor(cb, 0, 1, &d.sc);
            lb.sc = d.sc;
            lb.has_sc = true;
        }
        if (!lb.has_blend || std::memcmp(lb.blend, d.blend_const, sizeof(lb.blend)) != 0) {
            vk::p_vkCmdSetBlendConstants(cb, d.blend_const);
            std::memcpy(lb.blend, d.blend_const, sizeof(lb.blend));
            lb.has_blend = true;
        }
        if (!lb.has_raster || std::memcmp(lb.raster, d.raster, sizeof(lb.raster)) != 0) {
            auto set_st = [&](PFN_vkCmdSetStencilReference fn, uint32_t f, uint32_t b) {
                if (f == b) {
                    fn(cb, VK_STENCIL_FACE_FRONT_AND_BACK, f);
                } else {
                    fn(cb, VK_STENCIL_FACE_FRONT_BIT, f);
                    fn(cb, VK_STENCIL_FACE_BACK_BIT, b);
                }
            };
            set_st(vk::p_vkCmdSetStencilReference, d.raster[0], d.raster[1]);
            set_st(vk::p_vkCmdSetStencilCompareMask, d.raster[2], d.raster[3]);
            set_st(vk::p_vkCmdSetStencilWriteMask, d.raster[4], d.raster[5]);
            vk::p_vkCmdSetDepthBias(cb, d.bias_units, d.bias_clamp, d.bias_factor);
            std::memcpy(lb.raster, d.raster, sizeof(lb.raster));
            lb.has_raster = true;
        }
        if (d.indexed && (!lb.has_ib || lb.ib != d.ib || lb.ib_off != d.ib_off || lb.ib_type != d.ib_type)) {
            vk::p_vkCmdBindIndexBuffer(cb, d.ib, d.ib_off, d.ib_type);
            lb.ib = d.ib;
            lb.ib_off = d.ib_off;
            lb.ib_type = d.ib_type;
            lb.has_ib = true;
        }
        const uint32_t chunk = d.instance_chunk ? d.instance_chunk : d.instance_count;
        switch (d.draw_kind) {
            case 0:
                for (uint32_t at = 0; at < d.instance_count; at += chunk)
                    vk::p_vkCmdDraw(cb, d.count, std::min(chunk, d.instance_count - at), d.first, d.first_instance + at);
                break;
            case 1:
                for (uint32_t at = 0; at < d.instance_count; at += chunk)
                    vk::p_vkCmdDrawIndexed(cb, d.count, std::min(chunk, d.instance_count - at), d.first,
                                       d.vertex_offset, d.first_instance + at);
                break;
            case 2:
                vk::p_vkCmdDrawIndirect(cb, d.indirect_buf, d.indirect_off, d.indirect_count, d.indirect_stride);
                break;
            case 3:
                vk::p_vkCmdDrawIndexedIndirect(cb, d.indirect_buf, d.indirect_off, d.indirect_count, d.indirect_stride);
                break;
            default:
                break;
        }
    }
}

inline void parallel_replay_log() {
    const auto& s = g_parallel_replay_stats;
    log("nvn/parallel: passes=%llu parallel_passes=%llu draws_batched=%llu batch_uploads=%llu (workers=%d)",
        (unsigned long long)s.passes.load(std::memory_order_relaxed),
        (unsigned long long)s.parallel_passes.load(std::memory_order_relaxed),
        (unsigned long long)s.draws_batched.load(std::memory_order_relaxed),
        (unsigned long long)s.batch_uploads.load(std::memory_order_relaxed),
        parallel_replay_workers());
}

}  // namespace nx::nvn
