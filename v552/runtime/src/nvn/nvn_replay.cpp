#include "cpu_replay_profile.h"
// The replay of recorded NVN command lists into a Vulkan command buffer (split from nvn_vk.cpp): render targets,
// clears, calls into other lists, copies; draws and state go to nvn_draw.cpp.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "nvn_draw_state.h"
#include "nvn_vk.h"
#include "descriptor_input_memo.h"
#include "command_snapshot_cache.h"

namespace nx::nvn::replay {
void desc_bind_cache_invalidate();
}  // namespace nx::nvn::replay

namespace nx::nvn {
extern bool g_fg_curr_pending;
bool frame_slot_active();
void fg_maybe_present_curr();
}  // namespace nx::nvn

namespace nx::nvn {

using namespace nx::vk;

namespace {
// The lists called during one submit, by handle (PHASE4.md C5): command_list() takes a mutex and walks a map, and a
// course frame calls hundreds of lists, each looked up twice (the dispatch count, then the replay). The first lookup
// of a handle in a submit is kept for the rest of it: a list re-recorded meanwhile on the game's recording thread
// is not mixed into a submit already being replayed. NX_CALL_TABLE=0: every call looks up.
std::unordered_map<uint64_t, std::shared_ptr<CmdList>> g_called;
CommandSnapshotCache<CmdList> g_call_snapshots;
uint64_t g_call_snapshot_hits=0,g_call_snapshot_stores=0,g_call_snapshot_overflow=0;
}  // namespace

void submit_lists_reset() { g_called.clear();g_call_snapshots.reset(); }

std::shared_ptr<CmdList> submit_command_list(uint64_t handle) {
    CpuReplayScope cpu_scope(CpuReplayStage::Traversal);
    static const bool off = [] {
        const char* e = std::getenv("NX_CALL_TABLE");
        return e && e[0] == '0';
    }();
    if (off) return command_list(handle);
    const bool fixed=command_snapshot_cache_on();
    if(fixed)if(const auto* list=g_call_snapshots.find(handle)){++g_call_snapshot_hits;return *list;}
    auto it = g_called.find(handle);
    if (it != g_called.end()) return it->second;
    auto l = command_list(handle);
    if(l){
        if(fixed&&g_call_snapshots.add(handle,l))++g_call_snapshot_stores;
        else{g_called.emplace(handle,l);if(fixed)++g_call_snapshot_overflow;}
    }
    static const bool life = std::getenv("NX_TRACE_CMDLIFE") != nullptr;
    static int life_n = 0;
    if (life && life_n++ < 4000)
        log("life: call %llx -> %s (%zu cmds)", (unsigned long long)handle, l ? "found" : "MISS",
            l ? l->cmds.size() : 0);
    return l;
}

const CmdList* submit_command_list_ptr(uint64_t handle) {
    CpuReplayScope cpu_scope(CpuReplayStage::Traversal);
    const bool fixed = command_snapshot_cache_on();
    if (fixed) if (const auto* list = g_call_snapshots.find(handle)) { ++g_call_snapshot_hits; return list->get(); }
    auto it = g_called.find(handle);
    if (it != g_called.end()) return it->second.get();
    auto l = command_list(handle);
    const CmdList* raw = l.get();
    if (l) {
        if (fixed && g_call_snapshots.add(handle, l)) ++g_call_snapshot_stores;
        else { g_called.emplace(handle, l); if (fixed) ++g_call_snapshot_overflow; }
    }
    static const bool life = std::getenv("NX_TRACE_CMDLIFE") != nullptr;
    static int life_n = 0;
    if (life && life_n++ < 4000)
        log("life: call %llx -> %s (%zu cmds)", (unsigned long long)handle, raw ? "found" : "MISS",
            raw ? raw->cmds.size() : 0);
    return raw;
}

void command_snapshot_cache_log(){
    if(command_snapshot_cache_on())log("nvn: command snapshot cache: %llu direct hits, %llu fixed stores, %llu overflow-map stores; %zu bytes fixed; first positive snapshot and missing-handle retry retained",
        (unsigned long long)g_call_snapshot_hits,(unsigned long long)g_call_snapshot_stores,(unsigned long long)g_call_snapshot_overflow,sizeof g_call_snapshots);
}

void replay_list(VkCommandBuffer cb, Targets& st, const CmdList& list, int depth) {
    struct DescriptorListBoundary {DescriptorListBoundary(){descriptor_input_barrier();}~DescriptorListBoundary(){descriptor_input_barrier();}} descriptor_boundary;
    CpuReplayScope cpu_scope(CpuReplayStage::Traversal);
    static uint64_t g_cb_split_epoch = 0;
    static const bool call_table_off = [] {
        const char* e = std::getenv("NX_CALL_TABLE");
        return e && e[0] == '0';
    }();
    static const char* tc = std::getenv("NX_TRACE_CMDS");
    static const uint64_t tc_from = tc ? std::strtoull(tc, nullptr, 10) : 0;
    static const bool always = std::getenv("NX_TARGETS_BREAK") != nullptr;  // bisecting: the old way
    if (skin_lists_on()) skin_list_replayed(list, depth);
    if (g_fg_curr_pending && !frame_slot_active()) fg_maybe_present_curr();
    for (const Cmd& c : list.cmds) {
        // NX_TRACE_CMDS=<first draw>: the ops replayed from that draw on (20000), with n, mask and a[0].
        static int tc_n = 0;
        if (tc && replay::g_stats.done >= tc_from && tc_n++ < 20000)
            log("cmd after draw %llu: op %u n %u mask %x a0 %llx a1 %llx i %d %d %d %d f %g %g %g %g depth %d",
                (unsigned long long)replay::g_stats.done, unsigned(c.op), c.n, c.mask, (unsigned long long)c.a[0],
                (unsigned long long)c.a[1], c.i[0], c.i[1], c.i[2], c.i[3], c.f[0], c.f[1], c.f[2], c.f[3], depth);
        switch (c.op) {
            case Cmd::SetRenderTargets: {  // the pass ends only when a draw or clear needs other targets
                if (always) draw_end_rendering(cb, 7);
                st.color_count = c.n;
                for (uint32_t k = 0; k < 8; k++) st.colors[k] = k < c.n ? c.a[k] : 0;
                st.depth = c.a[8];
                st.views = {};
                if (c.blob < list.blobs.size() && list.blobs[c.blob].size() == sizeof(TargetViews))
                    std::memcpy(&st.views, list.blobs[c.blob].data(), sizeof st.views);
                break;
            }
            case Cmd::ClearColor:
            case Cmd::ClearDepthStencil: draw_clear(cb, st, c); break;
            case Cmd::CallList:
                if (depth < 8) {
                    const uint64_t done_before = replay::g_stats.done;
                    const uint64_t split_before = g_cb_split_epoch;
                    if (call_table_off) {
                        if (auto l = command_list(c.a[0])) {
                            replay_list(cb, st, *l, depth + 1);
                            if (replay::g_stats.done != done_before || g_cb_split_epoch != split_before) {
                                VkCommandBuffer next_cb = frame_cb(cb);
                                if (next_cb != cb) { cb = next_cb; replay::desc_bind_cache_invalidate(); ++g_cb_split_epoch; }
                            }
                        } else {
                            static uint64_t missing = 0;
                            if (++missing <= 20 || missing % 1000 == 0)
                                log("nvn: called handle %llx is unknown (%llu calls of unknown handles): %s",
                                    (unsigned long long)c.a[0], (unsigned long long)missing,
                                    explain_handle(c.a[0]).c_str());
                        }
                    } else if (const CmdList* l = submit_command_list_ptr(c.a[0])) {
                        replay_list(cb, st, *l, depth + 1);
                        if (replay::g_stats.done != done_before || g_cb_split_epoch != split_before) {
                            VkCommandBuffer next_cb = frame_cb(cb);  // NX_PIPELINED: the called list may have split the submit
                            if (next_cb != cb) { cb = next_cb; replay::desc_bind_cache_invalidate(); ++g_cb_split_epoch; }
                        }
                    } else {
                        static uint64_t missing = 0;
                        if (++missing <= 20 || missing % 1000 == 0)
                            log("nvn: called handle %llx is unknown (%llu calls of unknown handles): %s",
                                (unsigned long long)c.a[0], (unsigned long long)missing,
                                explain_handle(c.a[0]).c_str());
                    }
                }
                break;
            case Cmd::CopyTextureToTexture:
                atlas_xfer_count(true);  // counted here, not at record: this is a copy that actually runs
                draw_end_rendering(cb, 5);
                if (gpu_profile_on()) gpu_profile_mark(cb, "texture copies");
                replay_copy(cb, c, list);
                if (gpu_profile_on()) gpu_profile_mark(cb, "outside passes (clears, uploads, copies)");
                break;
            default:
                if (c.op == Cmd::DrawArrays || c.op == Cmd::DrawElements || c.op == Cmd::DispatchCompute) {
                    // Check chunk submission only on draw/dispatch commands, not every state command.
                    if (g_frame_chunk_gate.due(replay::g_stats.done)) {
                        VkCommandBuffer next_cb = frame_chunk(cb, replay::g_stats.done, pass_open());  // original submission policy
                        if (next_cb != cb) { cb = next_cb; replay::desc_bind_cache_invalidate(); ++g_cb_split_epoch; }
                    }
                }
                draw_command(cb, c, list, st);
                // NX_PIPELINED: after the submit's last dispatch the rest goes into a second command buffer.
                if (c.op == Cmd::DispatchCompute) {
                    VkCommandBuffer next_cb = frame_after_dispatch(cb);
                    if (next_cb != cb) { cb = next_cb; replay::desc_bind_cache_invalidate(); ++g_cb_split_epoch; }
                }
                break;
        }
    }
    if (g_fg_curr_pending && !frame_slot_active()) fg_maybe_present_curr();
}

}  // namespace nx::nvn
