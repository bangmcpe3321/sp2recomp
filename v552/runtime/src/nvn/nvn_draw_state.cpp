#include "cpu_replay_profile.h"
// The replay's state commands (split from nvn_draw.cpp): binds, viewports, uniform updates, counters; draws and
// dispatches go back to nvn_draw.cpp.
#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "nvn_draw_state.h"
#include "platform.h"
#include "nvn_counter_timestamps.h"
#include "descriptor_input_memo.h"
#include "prepared_buffer_bindings.h"
#include "cpu_upload_revalidation.h"
#include "nvn_alpha_test.h"
#include "nvn_fast6_eds3.h"  // [FAST6-EDS3]

namespace nx::nvn::replay {
extern bool g_dynamic_state_dirty;
}

namespace nx::nvn {

namespace {
uint64_t g_uub_noop_skips = 0;
uint64_t g_uub_noop_bytes = 0;
uint64_t g_uub_changed = 0;

bool uub_noop_skip_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_UUB_NOOP_SKIP");
        return !(e && e[0] == '0' && e[1] == '\0');
    }();
    return on;
}
}  // namespace

void uub_noop_log() {
    if (g_uub_noop_skips || g_uub_changed) {
        log("nvn: uub noop skip: %llu skipped (%.2f MiB), %llu changed",
            (unsigned long long)g_uub_noop_skips,
            double(g_uub_noop_bytes) / double(1024ULL << 10),
            (unsigned long long)g_uub_changed);
        g_uub_noop_skips = g_uub_noop_bytes = g_uub_changed = 0;
    }
}

using namespace replay;

void draw_command(VkCommandBuffer cb, const Cmd& c, const CmdList& list, const Targets& targets) {
    CpuReplayScope cpu_scope(CpuReplayStage::StateCommands);
    State& s = g_state;
    if(c.op==Cmd::DispatchCompute||c.op==Cmd::ReportCounter||c.op==Cmd::ResetCounter)descriptor_input_barrier();
    auto blob = [&](size_t size) -> const uint8_t* {
        return c.blob < list.blobs.size() && list.blobs[c.blob].size() >= size ? list.blobs[c.blob].data() : nullptr;
    };
    switch (c.op) {
        case Cmd::SetViewport:
            if(!s.has_viewport||std::memcmp(s.viewport,c.i,sizeof s.viewport))prepared_buffer_bindings_changed();
            std::memcpy(s.viewport, c.i, sizeof s.viewport), s.has_viewport = true;
            break;
        case Cmd::SetRasterizerDiscard: s.rasterizer_discard = c.n != 0; break;
        case Cmd::BindImage:
            if (c.i[0] >= 0 && c.i[0] < kStages && c.i[1] >= 0 && c.i[1] < 16) s.images[c.i[0]][c.i[1]] = c.a[0];
            break;
        case Cmd::DispatchCompute: dispatch_call(cb, c); break;
        case Cmd::SetRenderEnable: s.render_enable = c.n != 0; break;
        case Cmd::SetScissor:
            std::memcpy(s.scissor, c.i, sizeof s.scissor), s.has_scissor = true;
            break;
        case Cmd::SetDepthRange:
            s.depth_near = c.f[0], s.depth_far = c.f[1];
            break;
        case Cmd::BindProgram:
            if (s.program != c.a[0]) {
                prepared_buffer_bindings_changed();
                g_eds3_dirty_mask |= EDS3_DIRTY_VI;
            }
            s.program = c.a[0];
            break;
        case Cmd::BindUniformBuffer:
            if (c.i[0] >= 0 && c.i[0] < kStages && c.i[1] >= 0 && c.i[1] < 18) prepared_buffer_bind_range(s.uniforms[c.i[0]][c.i[1]],c.a[0],c.a[1]);
            break;
        case Cmd::BindStorageBuffer:
            if (c.i[0] >= 0 && c.i[0] < kStages && c.i[1] >= 0 && c.i[1] < 16) prepared_buffer_bind_range(s.storage[c.i[0]][c.i[1]],c.a[0],c.a[1]);
            break;
        case Cmd::BindDeferred: {
            const DeferredValues* dv = current_deferred();
            auto it = dv ? dv->find(c.a[0]) : DeferredValues::const_iterator{};
            uint32_t words = c.mask >= 2 ? 2 : 1;
            int st = c.i[0];
            if (st < 0 || st >= kStages) break;
            for (uint32_t k = 0; k < c.n; k++) {
                auto value = [&](uint32_t w) {  // the submit's snapshot, else the memory now
                    size_t at = size_t(k) * words + w;
                    return dv && it != dv->end() && at < it->second.size() ? it->second[at]
                                                                            : ld<uint64_t>(c.a[0] + 8 * at);
                };
                int slot = c.i[1] + int(k);
                if (c.mask == 0 && slot >= 0 && slot < 32) s.textures[st][slot] = value(0);
                if (c.mask == 1 && slot >= 0 && slot < 16) s.images[st][slot] = value(0);
                if (c.mask == 2 && slot >= 0 && slot < 18) prepared_buffer_bind_range(s.uniforms[st][slot],value(0),value(1));
                if (c.mask == 3 && slot >= 0 && slot < 16) prepared_buffer_bind_range(s.storage[st][slot],value(0),value(1));
            }
            break;
        }
        case Cmd::BindTexture:
            if (c.i[0] >= 0 && c.i[0] < kStages && c.i[1] >= 0 && c.i[1] < 32) s.textures[c.i[0]][c.i[1]] = c.a[0];
            break;
        case Cmd::BindVertexBuffer:
            if (c.i[0] >= 0 && c.i[0] < 16) s.vertex_buffers[c.i[0]] = {c.a[0], c.a[1]};
            break;
        case Cmd::SetTexturePool: s.texture_pool = c.a[0]; break;
        case Cmd::SetSamplerPool: s.sampler_pool = c.a[0]; break;
        case Cmd::BindVertexAttribs:
            if (auto* p = blob(c.n * sizeof(VertexAttrib))) {
                const size_t bytes = c.n * sizeof(VertexAttrib);
                if (s.attribs.size() != c.n || (bytes && std::memcmp(s.attribs.data(), p, bytes) != 0)) {
                    s.attribs.resize(c.n);
                    if (bytes) std::memcpy(s.attribs.data(), p, bytes);
                    g_eds3_dirty_mask |= EDS3_DIRTY_VI;
                }
            }
            break;
        case Cmd::BindVertexStreams:
            if (auto* p = blob(c.n * sizeof(VertexStream))) {
                const size_t bytes = c.n * sizeof(VertexStream);
                if (s.streams.size() != c.n || (bytes && std::memcmp(s.streams.data(), p, bytes) != 0)) {
                    s.streams.resize(c.n);
                    if (bytes) std::memcpy(s.streams.data(), p, bytes);
                    g_eds3_dirty_mask |= EDS3_DIRTY_VI;
                }
            }
            break;
        case Cmd::BindBlendState:
            if (auto* p = blob(sizeof(BlendTarget))) {
                BlendTarget b;
                std::memcpy(&b, p, sizeof b);
                if (b.target < 8 && std::memcmp(&s.blend[b.target], &b, sizeof b) != 0) {
                    s.blend[b.target] = b;
                    g_eds3_dirty_mask |= EDS3_DIRTY_BLEND;
                }
            }
            break;
        case Cmd::BindColorState:
            if (auto* p = blob(sizeof(ColorStateInfo))) {
                if (std::memcmp(&s.color, p, sizeof s.color) != 0) {
                    std::memcpy(&s.color, p, sizeof s.color);
                    g_eds3_dirty_mask |= EDS3_DIRTY_BLEND;
                }
            }
            break;
        case Cmd::BindChannelMaskState:
            if (auto* p = blob(sizeof(ChannelMaskInfo))) {
                if (std::memcmp(&s.mask, p, sizeof s.mask) != 0) {
                    std::memcpy(&s.mask, p, sizeof s.mask);
                    g_eds3_dirty_mask |= EDS3_DIRTY_BLEND;
                }
            }
            break;
        case Cmd::BindDepthStencilState:
            if (auto* p = blob(sizeof(DepthStencilInfo))) {
                if (std::memcmp(&s.depth, p, sizeof s.depth) != 0) {
                    std::memcpy(&s.depth, p, sizeof s.depth);
                    g_dynamic_state_dirty = true;
                }
            }
            break;
        case Cmd::BindPolygonState:
            if (auto* p = blob(sizeof(PolygonInfo))) {
                if (std::memcmp(&s.polygon, p, sizeof s.polygon) != 0) {
                    std::memcpy(&s.polygon, p, sizeof s.polygon);
                    g_eds3_dirty_mask |= EDS3_DIRTY_POLY;
                }
            }
            break;
        case Cmd::BindMultisampleState: {
            const bool a2c = c.n != 0;
            if (s.alpha_to_coverage != a2c) {
                s.alpha_to_coverage = a2c;
                g_eds3_dirty_mask |= EDS3_DIRTY_A2C;
            }
            break;
        }
        case Cmd::SetBlendColor:
            if (std::memcmp(s.blend_color, c.f, sizeof s.blend_color) != 0) {
                std::memcpy(s.blend_color, c.f, sizeof s.blend_color);
                g_dynamic_state_dirty = true;
            }
            break;
        case Cmd::SetAlphaRef:
            if(std::memcmp(&g_alpha_ref,c.f,4)){
                prepared_buffer_bindings_changed();descriptor_input_barrier();
                std::memcpy(&g_alpha_ref,c.f,4);
            }
            break;
        case Cmd::UpdateUniformBuffer: {  // (buffer address, size, offset, data): written in order, like the GPU
            uint64_t off = c.a[2];
            // NX_TRACE_UUB=<first draw>: logs 40 updates from that draw on.
            static const char* uub = std::getenv("NX_TRACE_UUB");
            static const uint64_t uub_from = uub ? std::strtoull(uub, nullptr, 10) : 0;
            static int uub_n = 0;
            if (uub && g_stats.done >= uub_from && uub_n++ < 1500 && c.blob < list.blobs.size()) {
                const auto& b = list.blobs[c.blob];
                float f[8] = {};
                std::memcpy(f, b.data(), std::min<size_t>(b.size(), sizeof f));
                log("uub before draw %llu: buffer %llx size %llu offset %llu data %zu bytes: %g %g %g %g | %g %g %g %g",
                    (unsigned long long)g_stats.done, (unsigned long long)c.a[0], (unsigned long long)c.a[1],
                    (unsigned long long)off, b.size(), f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
            }
            if (c.blob < list.blobs.size())
                if (uint8_t* p = const_cast<uint8_t*>(guest_bytes(c.a[0] + off))) {
                    const auto& b = list.blobs[c.blob];
                    const size_t sz = b.size();
                    if (uub_noop_skip_on()) {
                        if (sz == 0) break;
                        if (!written_overlaps(p, sz) && std::memcmp(p, b.data(), sz) == 0) {
                            g_uub_noop_skips++;
                            g_uub_noop_bytes += sz;
                            break;
                        }
                        g_uub_changed++;
                        std::memcpy(p, b.data(), sz);
                        dedup_invalidate(p, sz);
                        written_cpu_write(p, sz);
                    } else {
                        std::memcpy(p, b.data(), sz);
                        if (cpu_upload_revalidation_on() && !written_overlaps(p, sz))
                            dedup_cpu_invalidate(p, sz);
                        else
                            dedup_invalidate(p, sz);
                        written_cpu_write(p, sz);
                    }
                }
            break;
        }
        case Cmd::ResetCounter: counter_samples_reset(cb,c.n); break;
        case Cmd::ReportCounter: {  // {value, timestamp}: the work before it is done when the replay gets here
            static uint64_t reports = 0, types_seen = 0;
            if (c.n < 64 && !(types_seen >> c.n & 1)) types_seen |= 1ull << c.n, log("nvn: first counter report of type %u", c.n);
            if (uint8_t* p = const_cast<uint8_t*>(guest_bytes(c.a[0]))) {
                // NX_FAKE_GPU_TIME=1: every report of a submit carries the submit's start (a GPU with no cost):
                // the game picks its present interval from the timings it measures (bisecting its 30 fps mode).
                static const bool fake = std::getenv("NX_FAKE_GPU_TIME") != nullptr;
                if (c.n==1 && counter_samples_report(cb,p)) break;
                const uint64_t serial=++reports;
                if (!fake && counter_timestamp_report(cb,c.n,p,serial)) break;
                uint64_t v[2] = {serial, fake ? submit_start_ns() : plat::monotonic_ns()};
                std::memcpy(p, v, sizeof v);
                dedup_invalidate(p, sizeof v);
                written_cpu_write(p, sizeof v);
            }
            break;
        }
        case Cmd::DrawArrays: draw_call(cb, targets, c.n, false, c); break;
        case Cmd::DrawElements: draw_call(cb, targets, c.n, true, c); break;
        default:
            if (raster_command(c)) {
                g_dynamic_state_dirty = true;
                g_eds3_dirty_mask |= EDS3_DIRTY_POLY;
            }
            break;
    }
}

}  // namespace nx::nvn
