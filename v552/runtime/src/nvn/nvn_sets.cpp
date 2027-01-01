#include "cpu_replay_profile.h"
#include "descriptor_input_memo.h"
#include "prepared_buffer_bindings.h"
#include "buffer_range_fastpath.h"
#include "compact_uniform_upload.h"
#include "parallel_upload_prepare.h"
#include "upload_cache_epoch.h"
#include "command_snapshot_cache.h"
#include "nvn_alpha_test.h"
#include "live_reflections.h"
#include "reflection_scene_capture.h"
// The descriptor sets of a draw or dispatch (split from nvn_draw.cpp): the textures its bindings name, resolved once
// per draw (gather_textures), the sets built from the bound state (build_sets) and bound (bind_sets), and the draw's
// shared inputs. The replay's CPU shortcuts of docs/nvn/PERF-PLAN.md live here and in nvn_draw.cpp; NX_DRAW_SLOW
// turns them off (draw_slow, nvn_draw_state.h). Everything here runs under the GPU lock, one draw at a time.
#include <algorithm>
#include <cstdlib>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include <nx/runtime.h>  // NX_LIGHT_PROBE (nx::g_frame, log)
#include "nvn_draw_state.h"
#include "handle_invalidation.h"

namespace nx::nvn {
GpuImage* image_of_known(uint64_t guest, Texture* t);
bool sampled_ready_image_known(uint64_t texture, Texture* t, GpuImage*& image);
uint64_t pool_struct_epoch();
Upload writeback_upload_alloc(uint64_t size, uint64_t align);
void touch_descriptor_image(GpuImage* img, uint64_t frame);
}  // namespace nx::nvn

namespace nx::nvn::replay {

using namespace nx::vk;

DrawTextures g_textures;
static const TexBindings* g_tex_bindings_ptr = nullptr;

const TexBindings& current_tex_bindings() {
    return g_tex_bindings_ptr ? *g_tex_bindings_ptr : g_textures.bindings;
}

bool draw_slow(uint32_t what) {
    static const uint32_t mask = [] {
        const char* e = std::getenv("NX_DRAW_SLOW");
        if (!e) return 0u;
        uint32_t m = 0;
        for (; *e; e++) {  // only letters of "mehsu": those; anything else (1): all
            const char* letters = "mehsu";
            const char* at = std::strchr(letters, *e);
            if (!at) return ~0u;
            m |= 1u << (at - letters);
        }
        return m ? m : ~0u;
    }();
    return (mask & what) != 0;
}

uint32_t handle_texture(uint64_t handle, uint32_t* sampler) {
    if (sampler) *sampler = uint32_t(handle >> 20) & 0xFFF;
    return uint32_t(handle & 0xFFFFF);
}

namespace {

int api_stage(ShaderStage s) { return s == ShaderStage::Fragment ? 1 : s == ShaderStage::Compute ? 5 : 0; }

// The texture and sampler a handle names in the bound pools, looked up (texture_for without its cache).
// `has_sampler`: the sampler pool had the slot (`sampler` is left alone otherwise).
void lookup_handle(uint64_t handle, uint64_t& texture, SamplerInfo& sampler, ViewInfo* view,
                   bool* has_sampler = nullptr) {
    CpuReplayScope detail_scope(CpuReplayStage::HandleResolve);
    uint32_t sid = 0;
    uint32_t tid = handle_texture(handle, &sid);
    texture = 0;
    if (view) *view = {};
    // The pools' maps are read under the objects lock, and at the replay's mark (nvn_incarnation.cpp): the game's
    // recording thread registers the next frame's slots meanwhile (98% of the registrations, DEBUG.md #56).
    auto* tp = get<DescriptorPool>(g_state.texture_pool);
    auto* sp = get<DescriptorPool>(g_state.sampler_pool);
    PoolEntry e;
    {
        std::shared_lock lk(objects_lock());
        // A slot empty at the mark was registered after the lists were recorded but before the submit: the current
        // entry (NVN reads descriptors when the GPU runs; DEBUG.md #64). NX_MARK_EMPTY_OLD=1: the empty entry.
        if (tp && (!pool_entry_at(g_state.texture_pool, tid, t_replay_mark, e) || (!e.has && !mark_empty_old()))) {
            e = {};
            if (auto it = tp->textures.find(tid); it != tp->textures.end()) e.has = true, e.texture = it->second;
            if (auto it = tp->snapshots.find(tid); it != tp->snapshots.end()) e.snapshot = it->second;
            if (auto it = tp->views.find(tid); it != tp->views.end()) e.has_view = true, e.view = it->second;
        }
        SamplerSlot ss;
        // A slot empty at the mark was registered after the lists were recorded but before the submit (NVN reads
        // descriptors when the GPU runs): the current entry is the one.
        if (sp && sampler_entry_at(g_state.sampler_pool, sid, t_replay_mark, ss) && ss.has) {
            sampler = ss.info;
            if (has_sampler) *has_sampler = true;
        } else if (sp) {
            if (auto it = sp->samplers.find(sid); it != sp->samplers.end()) {
                sampler = it->second;
                if (has_sampler) *has_sampler = true;
            }
        }
    }
    if (tp) {
        texture = e.texture;
        // The slot's texture gone or re-initialized as another kind: the copy made at registration (nvn_objects.cpp).
        // NX_SNAPSHOT_SHAPE=1 also uses the copy when only the memory or size changed (the pool's descriptor copy):
        // it broke the course's foreground flowers (dynamic-resolution targets re-initialized every frame are meant
        // to be followed) and did not light the Goombas (docs/nvn/DEBUG.md #45).
        static const bool kind_only = std::getenv("NX_SNAPSHOT_SHAPE") == nullptr;
        // Re-initialized over other memory: the struct now holds another texture, while the pool's descriptor still
        // names the registered memory. Wonder registers its 64x36 aerial-haze texture in a new slot every frame and
        // reuses the struct for a dynamic-resolution target of the same format before the replay: 6.5% of course
        // frames sampled that target instead, and the background lost its haze for a frame (DEBUG-2 #92). A target
        // re-initialized in place (same memory, new size) is still followed (#45). NX_SNAPSHOT_MEMORY=0: as before.
        static const bool memory_rule = [] {
            const char* e = std::getenv("NX_SNAPSHOT_MEMORY");
            return !(e && e[0] == '0');
        }();
        // NX_NO_SNAPSHOT_SUB=1 (bisecting): never substitute the registration copy. Splatoon 2 re-registers its
        // dynamic-resolution targets into rotating slot blocks every frame, so a slot's copy can name a target from
        // an earlier block while the live slot names the one in use; the copy has no image unless a cube pass handed
        // it one (nvn_objects.cpp), and at Inkopolis Square the fullscreen blur then reads a cleared stand-in.
        static const bool no_snapshot_sub = std::getenv("NX_NO_SNAPSHOT_SUB") != nullptr;
        if (!no_snapshot_sub && texture && e.snapshot) {
            Texture* now = get<Texture>(texture);
            Texture* then = get<Texture>(e.snapshot);
            bool moved = now && then && !kind_only &&
                         (now->memory != then->memory || now->width != then->width || now->height != then->height ||
                          now->depth != then->depth || now->levels != then->levels);
            moved = moved || (now && then && memory_rule && now->memory != then->memory);
            bool differs = moved || (now && then && (now->target != then->target || now->format != then->format));
            // PATCH-SNAPSHOT-CONTENT: the copy exists to stand in for a texture the slot no longer has. When the live
            // texture already holds content, the copy is the stale one: at Inkopolis Square the fullscreen blur
            // (mask 6: G and B only) read a full-resolution f25 copy of storage that by then held a rendered smaller
            // f3f target, so the copy's upload stand-in (black) wiped G and B from everything drawn before it and
            // the plaza rendered pure red. Splatoon 2 re-registers dynamic-resolution targets into rotating slot
            // blocks, so the live texture's memory may differ from the copy's: the live image is still the current
            // content, and the nosub A/B fixed the plaza this way (Ronly 1.82% vs 17.14%).
            // Keep the live texture only when its image has content: GPU-rendered, uploaded from guest memory, or
            // given texels. A live texture that is still a cleared stand-in must not hide the registered copy: the
            // news screen's live target is not uploaded yet while its copy holds the last uploaded video frame.
            // The rendered-only guard fixed 09000 but not 08000; the unconditional keep-live guard fixed the plaza
            // but blacked the news screen (2026-11-09). This content guard is the middle ground.
            static const bool sub_stale = std::getenv("NX_SNAPSHOT_SUB_STALE") != nullptr;
            if (differs && !sub_stale && now && then && !then->descriptor_copy && now->image &&
                (now->image->rendered || now->image->texels ||
                 (now->image->uploaded && now->image->content))) {
                static const int keep_cap = std::getenv("NX_KEEP_LOG_ALL") ? 100000 : 40;
                static int keep_live = 0;
                if (keep_live++ < keep_cap)
                    log("nvn: slot keeps live texture %llx over its copy %llx (mem %llx: live f%x %ux%u, copy f%x "
                        "%ux%u)", (unsigned long long)texture, (unsigned long long)e.snapshot,
                        (unsigned long long)now->memory, now->format, now->width, now->height, then->format,
                        then->width, then->height);
                differs = false;
            }
            if (then && (then->descriptor_copy || !now || differs)) texture = e.snapshot;
        }
        if (view && e.has_view) *view = e.view;
    }
}

}  // namespace

// NX_FRAME_SIG's watched draws: how a handle's texture slot resolves (the mark's entry against the current one).
std::string explain_texture_slot(uint64_t handle) {
    uint32_t sid = 0, tid = handle_texture(handle, &sid);
    auto* tp = get<DescriptorPool>(g_state.texture_pool);
    if (!tp) return "no pool";
    std::shared_lock lk(objects_lock());
    PoolEntry e;
    bool at_mark = pool_entry_at(g_state.texture_pool, tid, t_replay_mark, e);
    auto cur = tp->textures.find(tid);
    auto cs = tp->snapshots.find(tid);
    auto desc = [](uint64_t key) {
        auto o = objects().find(key);
        auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
        char b[96];
        std::snprintf(b, sizeof b, "%llx(%ux%u f%x m%llx)", (unsigned long long)(key & 0xFFFFF), t ? t->width : 0,
                      t ? t->height : 0, t ? t->format : 0, (unsigned long long)(t ? t->memory : 0));
        return std::string(b);
    };
    char b[160];
    std::snprintf(b, sizeof b, "{id %x mark %llu now %llu: ", tid, (unsigned long long)t_replay_mark,
                  (unsigned long long)current_epoch());
    std::string s = b;
    if (at_mark) s += "at mark " + (e.has ? desc(e.texture) : std::string("empty")) + " snap " + desc(e.snapshot) + "; ";
    s += "current " + (cur != tp->textures.end() ? desc(cur->second) : std::string("none")) + " snap " +
         (cs != tp->snapshots.end() ? desc(cs->second) : std::string("none")) + "}";
    return s;
}

namespace {

// What a handle resolves to, once per submit (docs/nvn/PERF-PLAN.md step 4). The replay's mark (nvn_incarnation.cpp,
// DEBUG.md #55-#57) makes (texture pool, sampler pool, handle) -> (texture, its object, view) constant within a
// submit: every lookup answers as of the mark, and what the mark resolves to is freed only by drain_objects, between
// replays. Sampler slots have no such history; one registered again during a replay keeps its first value here.
// Resolved image/view/layout is cached per slot with an epoch invalidated on layout transitions, view drops,
// uploads, texel writes, atlas dirties, render passes, and submit resets (NX_TEX_RESOLVE_CACHE=0 disables).
struct HandleSlotKey {
    uint64_t generation = 0;  // g_handle_generation when filled
    uint64_t handle = 0;      // the key (handle: its 32 bits; UINT64_MAX = tombstone)
    uint64_t texture_pool = 0;
    uint64_t sampler_pool = 0;
    uint64_t texture = 0;       // as lookup_handle gives it
    Texture* object = nullptr;  // get<Texture>(texture)
};
static_assert(sizeof(HandleSlotKey) == 48, "HandleSlotKey must be 48 bytes");
struct HandleSlotData {
    bool has_sampler = false;
    SamplerInfo sampler;
    ViewInfo view;
    VkSampler vk_sampler[2] = {};  // sampler_for(sampler, shadow), once a binding asked
    uint64_t resolved_epoch = 0;
    uint64_t resolved_frame = 0;
    VkImageViewType resolved_type = VK_IMAGE_VIEW_TYPE_2D;
    bool resolved_shadow = false;
    bool resolved_ready = false;
    bool in_resolved_list = false;
    bool resolved_dummy = false;
    bool resolved_uploaded = false;
    bool resolved_rendered = false;
    bool resolved_alpha_from_r = false;
    GpuImage* resolved_image = nullptr;
    VkImageView resolved_view = VK_NULL_HANDLE;
    VkImageLayout resolved_layout = VK_IMAGE_LAYOUT_UNDEFINED;
};
constexpr uint32_t kHandleSlots = 8192;  // 8192 * 48B = 384 KiB hot key array
constexpr uint32_t kNoHandleSlot = 0xFFFFu;
struct PreResolvedTex {
    bool valid = false;
    uint32_t slot = kNoHandleSlot;
    GpuImage* image = nullptr;
    VkImageView view = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};
static std::vector<PreResolvedTex> g_pre_resolved;
uint64_t g_tex_resolve_epoch = 1;
uint64_t g_tex_resolve_hits = 0, g_tex_resolve_misses = 0;
static bool tex_resolve_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_TEX_RESOLVE_CACHE");
        return !(e && e[0] == '0');
    }();
    return on && !draw_slow(kSlowHandles) && !draw_slow(kSlowScratch);
}
HandleSlotKey g_handle_keys[kHandleSlots];
HandleSlotData g_handle_data[kHandleSlots];
uint64_t g_resolved_img_bloom[4] = {};
uint16_t g_resolved_slots[kHandleSlots] = {};
uint32_t g_resolved_slot_count = 0;
inline uint32_t resolved_img_bit(const GpuImage* img) {
    const uintptr_t x = reinterpret_cast<uintptr_t>(img) >> 4;
    return uint32_t(((x ^ (x >> 13)) * 0x9E3779B97F4A7C15ull) >> 56) & 255u;
}
inline void resolved_slot_register(uint32_t slot, const GpuImage* img) {
    const uint32_t bit = resolved_img_bit(img);
    g_resolved_img_bloom[bit >> 6] |= 1ull << (bit & 63);
    HandleSlotData& sd = g_handle_data[slot];
    if (!sd.in_resolved_list && g_resolved_slot_count < kHandleSlots) {
        sd.in_resolved_list = true;
        g_resolved_slots[g_resolved_slot_count++] = uint16_t(slot);
    }
}
// Sampler bindings often keep the same handle across consecutive material draws.
// Hints point only into the existing fixed table; their full key/generation is
// rechecked after the replay mark. No image readiness/layout result is retained.
uint16_t g_bound_handle_slots[kStages][32] = {};
uint64_t g_handle_hint_hits=0;
uint64_t g_handle_generation = 1, g_handle_mark = 0;
uint64_t g_last_pool_struct_epoch = 0, g_last_incarnation_epoch = 0;
uint64_t g_last_inv_seq = 0;
uint64_t g_handle_resets_kept = 0, g_handle_resets_flushed = 0;
uint32_t g_handle_used = 0;
uint64_t g_handle_hits = 0, g_handle_misses = 0, g_sets_skipped = 0;
uint64_t g_handle_uncached = 0; // misses past the fixed table fill limit, never a dropped binding

void handles_reset() {
    const uint64_t mark = t_replay_mark;
    if (!mark) return;  // Wait until ReplayScope establishes t_replay_mark.
    const uint64_t pse = nx::nvn::pool_struct_epoch();
    const uint64_t inc = current_epoch();
    nx::nvn::HandleInvalidation buf[1024];
    size_t count = 0;
    const bool ok = nx::nvn::handle_inv_drain(g_last_inv_seq, mark, buf, 1024, count);
    if (ok && g_handle_mark != 0 && mark >= g_handle_mark && g_handle_used < (kHandleSlots * 3) / 4) {
        if (count > 0) {
            for (uint32_t i = 0; i < kHandleSlots; ++i) {
                HandleSlotKey& k = g_handle_keys[i];
                if (k.generation != g_handle_generation || k.handle == UINT64_MAX) continue;
                bool dead = false;
                for (size_t j = 0; j < count; ++j) {
                    const auto& e = buf[j];
                    switch (e.kind) {
                        case nx::nvn::HandleInvalidation::TexSlot:
                            dead = (k.texture_pool == e.a && (k.handle & 0xFFFFFull) == e.b);
                            break;
                        case nx::nvn::HandleInvalidation::SamplerSlot:
                            dead = (k.sampler_pool == e.a && ((k.handle >> 20) & 0xFFFull) == e.b);
                            break;
                        case nx::nvn::HandleInvalidation::TextureObj:
                            dead = (k.texture == e.a);
                            break;
                        case nx::nvn::HandleInvalidation::PoolAll:
                            dead = (k.texture_pool == e.a || k.sampler_pool == e.a);
                            break;
                    }
                    if (dead) break;
                }
                if (dead) {
                    k.handle = UINT64_MAX;
                    k.object = nullptr;
                    HandleSlotData& d = g_handle_data[i];
                    d.resolved_epoch = 0;
                    d.resolved_image = nullptr;
                    d.resolved_view = VK_NULL_HANDLE;
                    d.resolved_ready = false;
                }
            }
        }
        g_last_pool_struct_epoch = pse;
        g_last_incarnation_epoch = inc;
        g_handle_mark = mark;
        ++g_handle_resets_kept;
        return;
    }
    g_last_pool_struct_epoch = pse;
    g_last_incarnation_epoch = inc;
    g_handle_mark = mark;
    g_handle_generation++;
    g_handle_used = 0;
    std::memset(g_resolved_img_bloom, 0, sizeof g_resolved_img_bloom);
    g_resolved_slot_count = 0;
    ++g_tex_resolve_epoch;
    ++g_handle_resets_flushed;
}

// The slot index of `handle` in the bound pools, filled on first use; kNoHandleSlot without a replay mark
// (NX_TEXTURE_RACE_OLD: a lookup then answers as of now) or with NX_DRAW_SLOW. Valid until the next call.
uint32_t handle_slot(uint64_t handle, uint16_t* hint = nullptr) {
    CpuReplayScope detail_scope(CpuReplayStage::HandleResolve);
    uint64_t mark = t_replay_mark;
    if (!mark || draw_slow(kSlowHandles)) return kNoHandleSlot;
    // Keep the submit's already resolved snapshots when a busy frame names many
    // new handles. Clearing on saturation discarded hot answers repeatedly.
    if (mark != g_handle_mark) handles_reset();
    handle &= 0xFFFFFFFFull;  // 20 bits of texture id, 12 of sampler id
    uint64_t tp = g_state.texture_pool, sp = g_state.sampler_pool;
    if (hint && *hint != kNoHandleSlot) {
        const uint32_t idx = *hint;
        const HandleSlotKey& k = g_handle_keys[idx];
        if (k.generation == g_handle_generation && k.handle == handle && k.texture_pool == tp && k.sampler_pool == sp) {
            ++g_handle_hits; ++g_handle_hint_hits; return idx;
        }
    }
    uint64_t h = (handle + 1) * 0x9E3779B97F4A7C15ull ^ tp * 0xC2B2AE3D27D4EB4Full ^ sp * 0x165667B19E3779F9ull;
    uint32_t first_tombstone = kNoHandleSlot;
    for (uint32_t probe = uint32_t(h >> 40);; probe++) {
        const uint32_t idx = probe & (kHandleSlots - 1);
        HandleSlotKey& k = g_handle_keys[idx];
        if (k.generation == g_handle_generation) {
            if (k.handle == UINT64_MAX) {
                if (first_tombstone == kNoHandleSlot) first_tombstone = idx;
                continue;
            }
            if (k.handle != handle || k.texture_pool != tp || k.sampler_pool != sp) continue;
            g_handle_hits++;
            if (hint) *hint = uint16_t(idx);
            return idx;
        }
        uint32_t dst = first_tombstone;
        if (dst == kNoHandleSlot) {
            // Retain at least one quarter of the existing table as empty probe
            // terminators. An uncached new key uses the caller's original live
            // resolution path; existing keys still keep their first snapshot.
            if (g_handle_used >= kHandleSlots * 3 / 4) {
                ++g_handle_uncached;
                if (hint) *hint = kNoHandleSlot;
                return kNoHandleSlot;
            }
            dst = idx;
            g_handle_used++;
        }
        HandleSlotKey& dk = g_handle_keys[dst];
        HandleSlotData& dd = g_handle_data[dst];
        dk = HandleSlotKey{};
        dd = HandleSlotData{};
        dk.generation = g_handle_generation, dk.handle = handle, dk.texture_pool = tp, dk.sampler_pool = sp;
        lookup_handle(handle, dk.texture, dd.sampler, &dd.view, &dd.has_sampler);
        dk.object = dk.texture ? get<Texture>(dk.texture) : nullptr;
        g_handle_misses++;
        if (hint) *hint = uint16_t(dst);
        return dst;
    }
}

// Host data every draw binds (the support buffer, c[0]) is the same for most draws of a submit, and was built and
// copied for each stage of each draw (~11 KB per draw). DEBUG.md #30's rule stands: dedup shares bytes by address, so
// only bytes that do not change during the submit may go through it, and the stack copies these were built in did.
// Here each distinct content gets a block of its own for the submit, found by what it is made from, and dedup keeps
// one upload of it. The blocks are reused from sets_begin_submit on, where dedup starts over too.
struct SupportBlock {
    uint32_t alpha_ref=0;
    float width = 0, height = 0;  // the key: support_buffer_set_viewport's arguments
    SupportBuffer sb;
};
struct ConstantsBlock {
    int hw = 0;         // the key: the Maxwell stage (vertex 0, fragment 4) and the stage's storage bindings,
    Range storage[16];  // all driver_constants reads outside compute
    std::array<uint8_t, 0x1000> bytes;
};
constexpr size_t kBlocks = 32;  // more distinct ones in a submit: copied per draw, as before
// Viewport combinations outnumber driver-constant tables during scene entry.
// Keep immutable, stable-address support blocks bounded independently (~175 KiB).
constexpr size_t kSupportBlocks = 128;
std::vector<std::unique_ptr<SupportBlock>> g_support;
std::vector<std::unique_ptr<ConstantsBlock>> g_constants;
size_t g_support_used = 0, g_constants_used = 0;
size_t g_support_last = kSupportBlocks, g_support_high_water = 0;
uint64_t g_support_requests=0,g_support_hot_hits=0,g_support_fallbacks=0;
uint64_t g_memo_mismatch_fallbacks[4]={};
size_t g_constants_last[2] = {kBlocks, kBlocks}; // one borrowed slot per graphics stage, reset per submit

const SupportBuffer* support_block(float width, float height) {
    const bool track=descriptor_input_validation_on();
    if(track)++g_support_requests;
    const uint32_t alpha_ref=alpha_reference_bits();
    auto matches=[&](size_t k){return g_support[k]->alpha_ref==alpha_ref&&std::memcmp(&g_support[k]->width,&width,4)==0&&std::memcmp(&g_support[k]->height,&height,4)==0;};
    if(g_support_last<g_support_used&&matches(g_support_last)){
        if(track)++g_support_hot_hits;
        return &g_support[g_support_last]->sb;
    }
    for (size_t k = 0; k < g_support_used; k++)
        if (k!=g_support_last&&matches(k)){
            g_support_last=k;
            return &g_support[k]->sb;
        }
    if (g_support_used == kSupportBlocks){if(track)++g_support_fallbacks;return nullptr;}
    if (g_support_used == g_support.size()) g_support.push_back(std::make_unique<SupportBlock>());
    g_support_last=g_support_used;
    SupportBlock& b = *g_support[g_support_used++];
    g_support_high_water=std::max(g_support_high_water,g_support_used);
    b.width = width, b.height = height;
    b.sb = support_buffer_defaults();
    b.alpha_ref=alpha_ref;std::memcpy(&b.sb.alpha_test[0],&alpha_ref,4);
    support_buffer_set_viewport(b.sb, width, height);
    return &b.sb;
}

const uint8_t* constants_block(ShaderStage stage, int st) {
    CpuReplayScope detail_scope(CpuReplayStage::ConstantBlockLookup);
    if (stage == ShaderStage::Compute) return nullptr;  // its table also lists the uniform blocks; a few per frame
    int hw = stage == ShaderStage::Fragment ? 4 : 0;
    const Range* key = g_state.storage[st];
    size_t& last = g_constants_last[hw == 4];
    // Consecutive draws normally keep a stage's storage bindings. Check that
    // exact existing block first instead of rescanning all earlier blocks.
    if (last < g_constants_used &&
        std::memcmp(g_constants[last]->storage, key, sizeof g_constants[last]->storage) == 0)
        return g_constants[last]->bytes.data();
    for (size_t k = 0; k < g_constants_used; k++)
        if (k != last && g_constants[k]->hw == hw &&
            std::memcmp(g_constants[k]->storage, key, sizeof g_constants[k]->storage) == 0) {
            last = k;
            return g_constants[k]->bytes.data();
        }
    if (g_constants_used == kBlocks) return nullptr;
    if (g_constants_used == g_constants.size()) g_constants.push_back(std::make_unique<ConstantsBlock>());
    last = g_constants_used;
    ConstantsBlock& b = *g_constants[g_constants_used++];
    b.hw = hw;
    std::memcpy(b.storage, key, sizeof b.storage);
    b.bytes = driver_constants(stage, st);
    return b.bytes.data();
}

// The buffer a descriptor points to: `bytes` copied into the upload buffer (at least 16 bytes, zero padded).
// Storage buffers written by compute shaders go back to guest memory after the submit (the GPU's writes are what the
// game and later work read; WriteBack in nvn_vk.h). One copy per written range, shared by the later work of the
// submit (nvn_written.cpp); g_write_backs: NX_COMPUTE_SEPARATE=1, a copy per binding.
std::vector<WriteBack> g_write_backs;
bool all_write_backs() {  // NX_WRITE_BACK_ALL=1: every compute storage binding, written or not (bisecting)
    static const bool on = std::getenv("NX_WRITE_BACK_ALL") != nullptr;
    return on;
}

// guest: the bytes are guest memory (a copy is shared by later draws of the submit); host scratch data (the support
// buffer, c[0]: on the stack, at the same address for every draw) is copied every time (docs/nvn/DEBUG.md #30).
VkDescriptorBufferInfo buffer_of(VkCommandBuffer cb, const void* bytes, uint64_t size, uint64_t min_size = 16,
                                 bool write_back = false, bool guest = true) {
    CpuReplayScope detail_scope(CpuReplayStage::BufferPrepare);
    uint64_t n = std::max<uint64_t>((size + 15) & ~15ull, min_size);
    const auto* p = static_cast<const uint8_t*>(bytes);
    if (!write_back && guest) {
        Upload u = read_upload(cb, p, size, n, 256);
        return {u.buffer, u.offset, n};
    }
    if (write_back && p && size && !written_separate()) {
        Upload u = written_bind(cb, p, size, n);
        return {u.buffer, u.offset, n};
    }
    const bool needs_wb = bytes && size && (write_back || draw_slow(kSlowUploads));
    Upload u = needs_wb ? nx::nvn::writeback_upload_alloc(n, 256) : upload_alloc(n, 256);
    if (bytes && size) {
        std::memcpy(u.ptr, bytes, size);
        if (n > size) std::memset(u.ptr + size, 0, n - size);
    } else {
        std::memset(u.ptr, 0, n);
    }
    // Only what a compute shader may have written goes back. Host scratch data came here too and was "written back"
    // after the submit to the stack address it had been built at (the support buffer and c[0] of every stage of every
    // draw, into a dead frame; with NX_ASYNC_GPU from whichever thread retired the submit). NX_DRAW_SLOW keeps that.
    if (needs_wb)
        g_write_backs.push_back({u.ptr, const_cast<uint8_t*>(static_cast<const uint8_t*>(bytes)), size});
    return {u.buffer, u.offset, n};
}

bool compact_storage_reads_on(){static const bool on=[](){const char* e=std::getenv("NX_COMPACT_STORAGE_READS");return e&&e[0]=='1';}();return on;}
uint64_t g_compact_storage_requests=0,g_compact_storage_admitted=0,g_compact_storage_old_bytes=0,g_compact_storage_new_bytes=0;
VkDescriptorBufferInfo storage_buffer_of(VkCommandBuffer cb,const std::vector<const ShaderInfo*>& shaders,
                                        const DescriptorBinding& binding,const uint8_t* source,uint64_t size,bool written){
    uint64_t minimum=0x10000;
    bool allowed=compact_storage_reads_on()&&compact_uniform_alignment()&&!written&&!all_write_backs()&&!draw_slow(~0u)&&
        size<=0x10000&&binding.set<2&&binding.binding<64&&binding.count==1&&binding.type==DescriptorType::StorageBuffer&&
        binding.nvn.index>=0&&binding.nvn.index<16&&!shaders.empty();
    // Reject the WHOLE program if any stage's storage writes are unknown or
    // nonzero. This also excludes writable aliases at a shared Vulkan binding.
    if(allowed)for(const ShaderInfo* shader:shaders)if(!shader||!shader->masks_known||shader->written_storage){allowed=false;break;}
    if(compact_storage_reads_on())++g_compact_storage_requests;
    if(allowed){
        minimum=compact_uniform_minimum(size,minimum,compact_uniform_alignment());++g_compact_storage_admitted;
        g_compact_storage_old_bytes+=std::max<uint64_t>((size+15)&~15ull,0x10000);
        g_compact_storage_new_bytes+=std::max<uint64_t>((size+15)&~15ull,minimum);
    }
    // Preserve the original live/composed GPU-written read and write-back paths.
    return buffer_of(cb,source,size,minimum,written);
}

// A bound read-only uniform frequently repeats before the source is invalidated.
// Retain its already prepared ring slice per NVN uniform slot, rather than repeat
// read_upload/dedup's lookup. This is NOT a cached descriptor set or guest bytes.
// Resolve the source pointer anew, and never bypass the GPU-written-region path.
struct UniformUploadHint {
    const uint8_t* source=nullptr;
    uint64_t size=0,padded=0,epoch=0;
    VkDescriptorBufferInfo info{};
};
UniformUploadHint g_uniform_upload_hints[kStages][18];
// A uniform slot can alternate between several objects' blocks. Keep three
// additional non-owning slices per slot, with exactly the primary's guards.
// No byte ownership, invalidation lifetime or GPU-written admission is widened.
UniformUploadHint g_uniform_upload_alternates[kStages][18][3];
uint8_t g_uniform_upload_next[kStages][18]{};
uint64_t g_uniform_alternate_hits=0;
bool uniform_alternates_on(){
    static const bool on=[](){const char* e=std::getenv("NX_UNIFORM_HINT_ALTERNATES");return e&&e[0]=='1';}();return on;
}
uint64_t g_uniform_hint_hits=0,g_uniform_hint_misses=0;
uint64_t g_uniform_range_hint_hits=0;
uint64_t g_compact_uniform_requests=0,g_compact_uniform_reduced=0,g_compact_uniform_requested_bytes=0,g_compact_uniform_bound_bytes=0;
VkDescriptorBufferInfo uniform_buffer_of(VkCommandBuffer cb,const uint8_t* source,uint64_t size,uint64_t minimum,
                                        int stage,int index){
    CpuReplayScope detail_scope(CpuReplayStage::BufferPrepare);
    if(const auto alignment=compact_uniform_alignment();alignment&&!draw_slow(~0u)){
        const auto original=std::max<uint64_t>((size+15)&~15ull,minimum);
        minimum=compact_uniform_minimum(size,minimum,alignment);
        ++g_compact_uniform_requests;g_compact_uniform_requested_bytes+=original;
        g_compact_uniform_bound_bytes+=std::max<uint64_t>((size+15)&~15ull,minimum);
        if(minimum<original)++g_compact_uniform_reduced;
    }
    static const bool no_dedup=std::getenv("NX_NO_DEDUP")!=nullptr;
    static const bool enabled=[](){const char* e=std::getenv("NX_UNIFORM_UPLOAD_HINTS");return !(e&&e[0]=='0');}();
    const uint64_t padded=std::max<uint64_t>((size+15)&~15ull,minimum);
    const uint64_t epoch=nx::nvn::uniform_upload_epoch();
    UniformUploadHint* hint=stage>=0&&stage<kStages&&index>=0&&index<18?&g_uniform_upload_hints[stage][index]:nullptr;
    const bool ranges=written_ranges_present();
    const bool disjoint=!ranges||(buffer_range_fastpath_on()&&!written_overlaps(source,size));
    const bool allowed=enabled&&!no_dedup&&source&&size&&hint&&!draw_slow(~0u)&&disjoint;
    if(allowed&&hint->epoch==epoch&&hint->source==source&&hint->size==size&&hint->padded==padded){
        ++g_uniform_hint_hits;if(ranges)++g_uniform_range_hint_hits;return hint->info;
    }
    if(allowed&&uniform_alternates_on())for(const auto& other:g_uniform_upload_alternates[stage][index]){
        if(other.epoch==epoch&&other.source==source&&other.size==size&&other.padded==padded){
            ++g_uniform_hint_hits;++g_uniform_alternate_hits;if(ranges)++g_uniform_range_hint_hits;return other.info;
        }
    }
    ++g_uniform_hint_misses;
    const auto info=buffer_of(cb,source,size,minimum);
    // upload_alloc can rotate the ring while building a miss. Publish only a
    // result whose entire preparation stayed in the same invalidation epoch.
    if(allowed&&epoch==nx::nvn::uniform_upload_epoch()&&(!written_ranges_present()||(buffer_range_fastpath_on()&&!written_overlaps(source,size)))){
        if(uniform_alternates_on()&&hint->epoch==epoch){
            auto& next=g_uniform_upload_next[stage][index];
            g_uniform_upload_alternates[stage][index][next]=*hint;next=uint8_t((next+1)%3);
        }
        *hint={source,size,padded,epoch,info};
    }
    else if(hint)hint->epoch=0;
    return info;
}

// Immutable host support/driver blocks and shader-owned constant data already
// have stable source identity. Remember their upload slice directly, bounded by
// their existing host-block/stage slots; no map lookup or new copied ownership.
constexpr size_t kImmutableUploadSlots=kSupportBlocks+kBlocks+kStages;
struct ImmutableUploadHint {
    const uint8_t* source=nullptr;
    uint64_t bytes=0,padded=0,epoch=0,generation=0;
    VkDescriptorBufferInfo info{};
};
ImmutableUploadHint g_immutable_upload_hints[kImmutableUploadSlots];
uint64_t g_immutable_upload_generation=1,g_immutable_upload_hits=0,g_immutable_upload_misses=0;
void immutable_upload_hints_reset(){++g_immutable_upload_generation;}
bool immutable_upload_hints_on(){
    // Keep experimental reuse opt-in until a controlled comparison establishes
    // a gameplay benefit. Ordinary launches take the original preparation path.
    static const bool enabled=[](){const char* e=std::getenv("NX_IMMUTABLE_UPLOAD_HINTS");return e&&e[0]=='1';}();
    return enabled;
}
VkDescriptorBufferInfo immutable_upload_of(VkCommandBuffer cb,const uint8_t* source,uint64_t bytes,uint64_t padded,
                                           size_t slot,bool guest){
    static const bool no_dedup=std::getenv("NX_NO_DEDUP")!=nullptr;
    const uint64_t epoch=nx::nvn::g_upload_cache_epoch,generation=g_immutable_upload_generation;
    auto* hint=slot<kImmutableUploadSlots?&g_immutable_upload_hints[slot]:nullptr;
    const bool disjoint=!guest||!written_ranges_present()||(buffer_range_fastpath_on()&&!written_overlaps(source,bytes));
    const bool allowed=immutable_upload_hints_on()&&!no_dedup&&source&&bytes&&hint&&!draw_slow(~0u)&&disjoint;
    if(allowed&&hint->source==source&&hint->bytes==bytes&&hint->padded==padded&&
       hint->epoch==epoch&&hint->generation==generation){++g_immutable_upload_hits;return hint->info;}
    ++g_immutable_upload_misses;
    VkDescriptorBufferInfo info;
    if(guest)info=buffer_of(cb,source,bytes,padded);
    else{const Upload u=dedup_upload(source,bytes,padded,256);info={u.buffer,u.offset,padded};}
    const bool store_disjoint=!guest||!written_ranges_present()||(buffer_range_fastpath_on()&&!written_overlaps(source,bytes));
    if(allowed&&epoch==nx::nvn::g_upload_cache_epoch&&generation==g_immutable_upload_generation&&store_disjoint)
        *hint={source,bytes,padded,epoch,generation,info};
    else if(hint)hint->epoch=0;
    return info;
}

// The sets being built: scratch kept from draw to draw (three vectors, one of them ~130 KB, were allocated per draw).
struct SetWrite {  // one write of a set, as the set cache compares it
    uint32_t binding = 0, type = 0;
    uint64_t a = 0, b = 0, c = 0;  // buffer, offset, range; or view, sampler, layout
};
struct Descriptors {
    VkDescriptorSet sets[4] = {};
    bool sets_bound = false; // bind_sets compacts writes; copied metadata expires there
    bool reused_buffer_sets = false; // only sets 0/1; textures and storage images always rebuild
    bool buffer_scratch_fallback = false;
    std::vector<VkWriteDescriptorSet> writes;
    std::vector<uint8_t> set_index;  // the set of each write (its dstSet is filled when the set is known)
    std::vector<VkDescriptorBufferInfo> buffers;
    std::vector<VkDescriptorImageInfo> images;
    // Set 2's image writes and the image each actually samples (null: the dummy): bind_sets rewrites the layout these
    // declare to the image's layout at bind time, because build_sets runs before begin_rendering and cannot know it
    // (VUID-vkCmdDrawIndexed-imageLayout-00344).
    struct TexWrite {
        VkDescriptorImageInfo* info = nullptr;
        GpuImage* image = nullptr;
    };
    std::vector<TexWrite> tex_writes;
    std::vector<SetWrite> key;  // scratch for the set cache
    uint64_t dynamic = 0;              // set 0 bindings given a dynamic offset (ProgramLayout::dynamic)
    uint32_t dynamic_offset[64] = {};  // their ring offsets, by binding
};
Descriptors g_sets;

// The set cache (docs/nvn/android-perf/PLAN.md R3): a set with the same layout and the same writes as one made earlier
// in this submit is that set. Every draw allocated and wrote up to four sets (~1,500 allocations and ~5,000 writes per
// course frame), most of it driver time on Adreno; texture sets repeat across the draws of a material, and buffer sets
// whenever dedup gave the same ring offsets. Sets come from the submit's pool and are reset with it, so entries live
// one submit (sets_begin_submit). The writes are compared in full, not by hash only. NX_SET_CACHE=0: off.
struct CachedSet {
    uint64_t generation = 0, hash = 0;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    uint32_t at = 0, n = 0;  // its writes in g_set_arena
    VkDescriptorSet set = VK_NULL_HANDLE;
};
constexpr uint32_t kSetSlots = 16384;
CachedSet g_set_cache[kSetSlots];
std::vector<SetWrite> g_set_arena;
uint64_t g_set_generation = 1, g_set_hits = 0, g_set_misses = 0;
uint32_t g_set_used = 0;

bool set_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_SET_CACHE");
        return !(e && e[0] == '0') && !draw_slow(kSlowEmptySets);
    }();
    return on;
}

template <typename H>
uint64_t handle_bits(H h) {
    uint64_t v = 0;
    std::memcpy(&v, &h, sizeof h < sizeof v ? sizeof h : sizeof v);
    return v;
}

// Read-only sets 0/1 can be reused before constructing all their writes. Resolve
// every source anew and keep the exact same upload invalidation/submit lifetime.
PreparedBufferBindings g_prepared_buffers;
struct PreparedGuestRange {
    const uint8_t* address = nullptr;
    uint64_t bytes = 0;
};
PreparedGuestRange g_prepared_guest_ranges[PreparedBufferBindings::limit];
size_t g_prepared_guest_range_count = 0;
PreparedBufferScope prepared_buffer_scope(VkCommandBuffer cb,const ProgramLayout& layout){
    PreparedBufferScope scope;
    scope.memory=nx::nvn::prepared_upload_epoch();scope.submit=g_set_generation;scope.mark=t_replay_mark;
    scope.resources=current_epoch();scope.program=g_state.program;scope.layout=reinterpret_cast<uintptr_t>(&layout);
    scope.command_buffer=handle_bits(cb);scope.dynamic=layout.dynamic;
    scope.revision=g_buffer_bindings_revision;
    scope.set_layouts={handle_bits(layout.sets[0]),handle_bits(layout.sets[1])};
    float w=g_state.has_viewport?float(g_state.viewport[2]):1280.0f,h=g_state.has_viewport?float(g_state.viewport[3]):720.0f;
    std::memcpy(&scope.width,&w,4);std::memcpy(&scope.height,&h,4);
    return scope;
}
bool begin_prepared_buffers(VkCommandBuffer cb,const std::vector<const ShaderInfo*>& shaders,const ProgramLayout& layout){
    static const bool enabled=[](){const char* e=std::getenv("NX_BUFFER_BINDING_REUSE");return !(e&&e[0]=='0');}();
    static const bool no_dedup=std::getenv("NX_NO_DEDUP")!=nullptr;
    static const bool probes=std::getenv("NX_UBO_DUMP")||std::getenv("NX_WPROBE");
    g_prepared_guest_range_count=0;
    auto reject=[](){g_prepared_guest_range_count=0;g_prepared_buffers.reject();return false;};
    static const bool material_capture=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER")!=nullptr;
    if(material_capture)for(const auto* shader:shaders)if(reflection_scene_capture_material_wanted(shader))return reject();
    if(live_reflections_requested())for(const auto* shader:shaders)
        if(shader&&shader->stage==ShaderStage::Vertex&&live_reflection_position_contract(shader))return reject();
    const bool ranges=written_ranges_present();
    if(!enabled||no_dedup||probes||!set_cache_on()||!t_replay_mark||draw_slow(~0u)||
       (ranges&&!buffer_range_fastpath_on())||
       layout.bindings.buffers.empty()||layout.bindings.buffers.size()>PreparedBufferBindings::limit||
       !layout.bindings.storage_buffers.empty()||!layout.bindings.images.empty())return reject();
    if(!g_prepared_buffers.admit(g_buffer_bindings_revision,reinterpret_cast<uintptr_t>(&layout)))return false;
    for(const ShaderInfo* shader:shaders)
        if(!shader||(shader->stage!=ShaderStage::Vertex&&shader->stage!=ShaderStage::Fragment))return reject();
    const auto scope=prepared_buffer_scope(cb,layout);
    g_prepared_buffers.begin(scope);
    for(auto [shader,binding]:layout.bindings.buffers){
        if(!shader||!binding||binding->set>1||binding->count!=1||
           (shader->stage!=ShaderStage::Vertex&&shader->stage!=ShaderStage::Fragment))return reject();
        const auto& b=*binding;const int stage=api_stage(shader->stage);
        const uint8_t* address=nullptr;uint64_t bytes=0,minimum=16;bool is_guest=false;
        switch(b.nvn.source){
            case NvnSource::SupportBuffer:
                // Viewport bits and revision identify this immutable host input.
                // The original builder rejects publication on scratch fallback.
                address=reinterpret_cast<const uint8_t*>(uintptr_t(1));bytes=sizeof(SupportBuffer);break;
            case NvnSource::ConstantData:
                address=shader->constants.data();bytes=shader->constants.size();is_guest=true;break;
            case NvnSource::UniformBlock:
            case NvnSource::UniformAsStorage:{
                if(b.nvn.index<0||b.nvn.index>=18)return reject();
                const auto& range=g_state.uniforms[stage][b.nvn.index];
                address=range.address?guest_bytes(range.address):nullptr;bytes=std::min<uint64_t>(range.size,0x10000);
                const bool indexed=b.set==0&&b.binding<64&&(dynamic_uniform_bindings(shader)>>b.binding&1);
                minimum=indexed?0x10000:0x1000;is_guest=true;break;
            }
            case NvnSource::DriverConstants:
                // The revision changes whenever any storage binding changes.
                address=reinterpret_cast<const uint8_t*>(uintptr_t(1));bytes=minimum=0x1000;break;
            default:return reject();
        }
        // Null/unmapped inputs, GPU-written overlapping ranges, and host scratch fallbacks take the original path.
        if(!address||!bytes)return reject();
        if(is_guest){
            if(ranges&&written_overlaps(address,bytes))return reject();
            if(g_prepared_guest_range_count<PreparedBufferBindings::limit)
                g_prepared_guest_ranges[g_prepared_guest_range_count++]={address,bytes};
        }
        if(!g_prepared_buffers.add({reinterpret_cast<uintptr_t>(shader),reinterpret_cast<uintptr_t>(address),bytes,minimum,
            uint32_t(b.set),uint32_t(b.binding),uint32_t(b.type),uint32_t(b.nvn.source)}))return false;
    }
    if(!(scope==prepared_buffer_scope(cb,layout)))return reject();
    const bool candidate=g_prepared_buffers.probe();
    // Research mode always executes the builder, then checks actual final sets
    // and dynamic offsets. No texture/layout processing or Vulkan bind is skipped.
    if(!candidate||descriptor_input_validation_on())return false;
    const auto& output=g_prepared_buffers.outputs();
    auto& d=g_sets;d.reused_buffer_sets=true;d.dynamic=output.dynamic;
    for(size_t k=0;k<2;++k)std::memcpy(&d.sets[k],&output.sets[k],sizeof d.sets[k]);
    for(uint64_t bits=output.dynamic;bits;bits&=bits-1){const unsigned k=unsigned(__builtin_ctzll(bits));d.dynamic_offset[k]=output.offsets[k];}
    return true;
}
void finish_prepared_buffers(VkCommandBuffer cb,const ProgramLayout& layout){
    if(!g_prepared_buffers.pending())return;
    if(g_sets.buffer_scratch_fallback){g_prepared_guest_range_count=0;g_prepared_buffers.reject();return;}
    if(written_ranges_present()){
        if(!buffer_range_fastpath_on()){g_prepared_guest_range_count=0;g_prepared_buffers.reject();return;}
        for(size_t i=0;i<g_prepared_guest_range_count;++i){
            if(written_overlaps(g_prepared_guest_ranges[i].address,g_prepared_guest_ranges[i].bytes)){
                g_prepared_guest_range_count=0;g_prepared_buffers.reject();return;
            }
        }
    }
    g_prepared_guest_range_count=0;
    if(g_sets.reused_buffer_sets){g_prepared_buffers.finish_reuse(prepared_buffer_scope(cb,layout));return;}
    PreparedBufferOutputs output;
    output.sets={handle_bits(g_sets.sets[0]),handle_bits(g_sets.sets[1])};output.dynamic=g_sets.dynamic;
    for(uint64_t bits=output.dynamic;bits;bits&=bits-1){const unsigned k=unsigned(__builtin_ctzll(bits));output.offsets[k]=g_sets.dynamic_offset[k];}
    const auto before=g_prepared_buffers.mismatches;
    if(!g_prepared_buffers.finish(output,prepared_buffer_scope(cb,layout),descriptor_input_validation_on())&&before<8)
        log("nvn: prepared buffer binding mismatch; full builder retained, snapshot rejected");
}

// d.sets from the cache or newly made, the writes of the cached ones dropped and the rest pointed at their new sets.
void resolve_sets(const ProgramLayout& layout) {
    CpuReplayScope detail_scope(CpuReplayStage::DescriptorResolve);
    Descriptors& d = g_sets;
    // Group keys in the existing scratch vector. Previously each set scanned
    // all writes, then every new set scanned them again to assign dstSet.
    // Keep each set's original write order and the exact same hash sequence.
    uint32_t count[4] = {}, begin[4] = {}, next[4] = {};
    uint64_t hash[4];
    bool fresh[4] = {};
    for (uint8_t k : d.set_index) ++count[k];
    for (uint32_t k = 0; k < 4; ++k) {
        if (k) begin[k] = begin[k - 1] + count[k - 1];
        next[k] = begin[k];
        hash[k] = handle_bits(layout.sets[k]) * 0x9E3779B97F4A7C15ull;
    }
    d.key.resize(d.writes.size());
    for (size_t i = 0; i < d.writes.size(); ++i) {
        const uint32_t k = d.set_index[i];
        const VkWriteDescriptorSet& w = d.writes[i];
        SetWrite e;
        e.binding = w.dstBinding, e.type = uint32_t(w.descriptorType);
        if (w.pBufferInfo)
            e.a = handle_bits(w.pBufferInfo->buffer), e.b = w.pBufferInfo->offset, e.c = w.pBufferInfo->range;
        else if (w.pImageInfo)
            e.a = handle_bits(w.pImageInfo->imageView), e.b = handle_bits(w.pImageInfo->sampler),
            e.c = uint64_t(w.pImageInfo->imageLayout);
        for (uint64_t v : {uint64_t(e.binding) << 32 | e.type, e.a, e.b, e.c})
            hash[k] = (hash[k] ^ v) * 0x100000001B3ull, hash[k] ^= hash[k] >> 31;
        d.key[next[k]++] = e;
    }
    for (uint32_t k = 0; k < 4; k++) {
        if(k<2&&d.reused_buffer_sets)continue;
        const uint64_t h = hash[k];
        d.sets[k] = VK_NULL_HANDLE;
        if (!count[k]) continue;
        CachedSet* slot = nullptr;
        for (uint32_t probe = uint32_t(h >> 32);; probe++) {
            CachedSet& c = g_set_cache[probe & (kSetSlots - 1)];
            if (c.generation != g_set_generation) {
                slot = &c;
                break;
            }
            if (c.hash == h && c.layout == layout.sets[k] && c.n == count[k] &&
                std::memcmp(&g_set_arena[c.at], d.key.data() + begin[k], count[k] * sizeof(SetWrite)) == 0) {
                d.sets[k] = c.set, g_set_hits++;
                break;
            }
        }
        if (d.sets[k]) continue;
        d.sets[k] = descriptor_set(layout.sets[k]), g_set_misses++;
        fresh[k] = d.sets[k] != VK_NULL_HANDLE;
        if (!d.sets[k] || g_set_used >= kSetSlots / 2) continue;
        *slot = {g_set_generation, h, layout.sets[k], uint32_t(g_set_arena.size()), count[k], d.sets[k]};
        g_set_arena.insert(g_set_arena.end(), d.key.begin() + begin[k], d.key.begin() + begin[k] + count[k]);
        g_set_used++;
    }
    size_t kept = 0;  // the writes of new sets only
    for (size_t i = 0; i < d.writes.size(); i++)
        if (fresh[d.set_index[i]]) {
            d.writes[i].dstSet = d.sets[d.set_index[i]];
            d.writes[kept++] = d.writes[i];
        }
    d.writes.resize(kept);
}

}  // namespace

std::vector<WriteBack>& separate_write_backs() { return g_write_backs; }

void texture_for(uint64_t handle, uint64_t& texture, SamplerInfo& sampler, ViewInfo* view) {
    const uint32_t idx = handle_slot(handle);
    if (idx == kNoHandleSlot) return lookup_handle(handle, texture, sampler, view);
    texture = g_handle_keys[idx].texture;
    const HandleSlotData& d = g_handle_data[idx];
    if (d.has_sampler) sampler = d.sampler;
    if (view) *view = d.view;
}

// Descriptor sets for a program's stages from the bound state: buffers (sets 0/1), textures (set 2, g_textures as
// gather_textures left them), storage images (set 3). Records uploads and layout changes, so it runs outside render
// passes when textures or images need them. A set is allocated when its first binding is written: the sets no stage
// declares anything in (usually two of the four) are neither allocated nor bound.
void build_sets(VkCommandBuffer cb, const std::vector<const ShaderInfo*>& shaders, const ProgramLayout& layout) {
    CpuReplayScope cpu_scope(CpuReplayStage::Descriptors);
    const bool validate_inputs=descriptor_input_validation_on();
    // Disengaged in normal play: do not clear/copy a multi-KiB key per draw.
    std::optional<DescriptorMemoInputs> memo_storage;
    bool memo_allowed=false,memo_candidate=false;
    uint32_t memo_fallbacks=0;
    uint64_t memo_upload_before=0;
    if(validate_inputs){
        memo_upload_before=upload_bytes_used();
        auto& memo_inputs=memo_storage.emplace();
        memo_allowed=t_replay_mark&&layout.bindings.buffers.size()>0&&layout.bindings.buffers.size()<=DescriptorMemoOutputs::limit&&
            layout.bindings.storage_buffers.empty()&&layout.bindings.images.empty()&&!written_ranges_present()&&
            !draw_slow(~0u)&&!std::getenv("NX_UBO_DUMP")&&!std::getenv("NX_WPROBE");
        for(const ShaderInfo* shader:shaders){
            if(!shader||(shader->stage!=ShaderStage::Vertex&&shader->stage!=ShaderStage::Fragment)){memo_allowed=false;break;}
            memo_inputs.shaders[shader->stage==ShaderStage::Vertex?0:1]=reinterpret_cast<uintptr_t>(shader);
        }
        for(auto [shader,binding]:layout.bindings.buffers){
            (void)shader;
            if(!binding||binding->set>1||binding->count!=1){memo_allowed=false;break;}
            const auto source=binding->nvn.source;
            if(source!=NvnSource::SupportBuffer&&source!=NvnSource::ConstantData&&source!=NvnSource::UniformBlock&&
               source!=NvnSource::UniformAsStorage&&source!=NvnSource::DriverConstants){memo_allowed=false;break;}
        }
        if(memo_allowed){
            memo_inputs.memory_epoch=g_descriptor_input_epoch;memo_inputs.submit_generation=g_set_generation;
            memo_inputs.replay_mark=t_replay_mark;memo_inputs.resource_epoch=current_epoch();memo_inputs.program=g_state.program;
            memo_inputs.layout=reinterpret_cast<uintptr_t>(&layout);memo_inputs.dynamic=layout.dynamic;
            memo_inputs.buffers=uint32_t(layout.bindings.buffers.size());
            float w=g_state.has_viewport?float(g_state.viewport[2]):1280.0f,h=g_state.has_viewport?float(g_state.viewport[3]):720.0f;
            std::memcpy(&memo_inputs.viewport_w,&w,4);std::memcpy(&memo_inputs.viewport_h,&h,4);
            size_t index=0;for(const auto& stage:g_state.uniforms)for(const auto& range:stage){memo_inputs.uniforms[index++]=range.address;memo_inputs.uniforms[index++]=range.size;}
            index=0;for(const auto& stage:g_state.storage)for(const auto& range:stage){memo_inputs.storage[index++]=range.address;memo_inputs.storage[index++]=range.size;}
        }
        memo_candidate=descriptor_input_memo().candidate(memo_inputs,memo_allowed);
    }
    Descriptors& d = g_sets;
    if (draw_slow(kSlowScratch))
        d = Descriptors{};
    else
        d.writes.clear(), d.set_index.clear(), d.buffers.clear(), d.images.clear(), d.tex_writes.clear();
    d.dynamic = 0;
    d.reused_buffer_sets = false;
    d.sets_bound = false;
    d.buffer_scratch_fallback = false;
    const bool every_set = draw_slow(kSlowEmptySets), shared = !draw_slow(kSlowUploads), cached = set_cache_on();
    for (int k = 0; k < 4; k++) d.sets[k] = every_set ? descriptor_set(layout.sets[k]) : VK_NULL_HANDLE;
    auto set_of = [&](uint32_t k) {  // with the set cache, made (or found) in bind_sets
        d.set_index.push_back(uint8_t(k));
        if (cached) return VkDescriptorSet(VK_NULL_HANDLE);
        if (!d.sets[k]) d.sets[k] = descriptor_set(layout.sets[k]);
        return d.sets[k];
    };
    auto& writes = d.writes;
    auto& buffers = d.buffers;
    auto& images = d.images;
    buffers.reserve(1024), images.reserve(1024), writes.reserve(2048);  // pointers into them are kept
    d.tex_writes.reserve(256);
    const bool reuse_buffers=begin_prepared_buffers(cb,shaders,layout);
    float vw = g_state.has_viewport ? float(g_state.viewport[2]) : 1280.0f;
    float vh = g_state.has_viewport ? float(g_state.viewport[3]) : 720.0f;
    SupportBuffer sb;  // built when a binding gets a copy of its own
    bool sb_built = false;
    auto support = [&]() -> VkDescriptorBufferInfo {
        const SupportBuffer* block = shared ? support_block(vw, vh) : nullptr;
        if (block) {
            if(immutable_upload_hints_on())return immutable_upload_of(cb,reinterpret_cast<const uint8_t*>(block),sizeof sb,sizeof sb,g_support_last,false);
            const Upload u=dedup_upload(reinterpret_cast<const uint8_t*>(block),sizeof sb,sizeof sb,256);
            return {u.buffer,u.offset,sizeof sb};
        }
        d.buffer_scratch_fallback=true;
        if(validate_inputs)memo_fallbacks|=1; // actual support cache fallback
        if (!sb_built) {
            sb = support_buffer_defaults();
            const uint32_t alpha_ref=alpha_reference_bits();std::memcpy(&sb.alpha_test[0],&alpha_ref,4);
            support_buffer_set_viewport(sb, vw, vh);
            sb_built = true;
        }
        return buffer_of(cb, &sb, sizeof sb, 16, false, false);
    };
    // A storage binding's bytes, and whether this compute stage writes them.
    auto storage = [](const ShaderInfo* s, const DescriptorBinding& b, int st, const uint8_t*& p, uint64_t& size) {
        const Range& r = b.nvn.index >= 0 && b.nvn.index < 16 ? g_state.storage[st][b.nvn.index] : Range{};
        p = r.address ? guest_bytes(r.address) : nullptr;
        size = p ? std::min<uint64_t>(r.size, 16ull << 20) : 0;
        return s->stage == ShaderStage::Compute &&
               (all_write_backs() || (b.binding < 64 && written_storage_bindings(s) >> b.binding & 1));
    };
    // The written ranges first (nvn_written.cpp): two bindings of one dispatch that meet get one copy, and bindings
    // that read what the dispatch writes see it, as on the GPU.
    for (auto [s, binding] : layout.bindings.storage_buffers) {
        const DescriptorBinding& b = *binding;
        if (s->stage != ShaderStage::Compute &&
            (b.set > 1 || b.count != 1 || b.type != DescriptorType::StorageBuffer)) written_count_untracked();
        const uint8_t* p;
        uint64_t size;
        if (storage(s, b, api_stage(s->stage), p, size) && p && size && !written_separate())
            written_bind(cb, p, size, std::max<uint64_t>((size + 15) & ~15ull, 0x10000));
    }
    if(!reuse_buffers)for (auto [s, binding] : layout.bindings.buffers) {
        int st = api_stage(s->stage);
        const DescriptorBinding& b = *binding;
        VkDescriptorBufferInfo info{};
        switch (b.nvn.source) {
            case NvnSource::SupportBuffer: info = support(); break;
            case NvnSource::ConstantData:
                if(immutable_upload_hints_on()&&shared&&(s->stage==ShaderStage::Vertex||s->stage==ShaderStage::Fragment))
                    info=immutable_upload_of(cb,s->constants.data(),s->constants.size(),std::max<uint64_t>((s->constants.size()+15)&~15ull,16),kSupportBlocks+kBlocks+st,true);
                else info=buffer_of(cb,s->constants.data(),s->constants.size());
                break;
            case NvnSource::UniformBlock:
            case NvnSource::UniformAsStorage: {
                const Range& r = b.nvn.index >= 0 && b.nvn.index < 18 ? g_state.uniforms[st][b.nvn.index] : Range{};
                const uint8_t* p = r.address ? guest_bytes(r.address) : nullptr;
                // Reads past the bound size return 0 on Maxwell and garbage on Metal (a UI shader read c3[10]
                // of a 0x90-byte block and wrote Inf): the bound data goes in a zero-padded 4 KB at least.
                // Banks the shader indexes with a computed value (clamped to 64 KB, nvn_spirv_patch.cpp): all
                // 64 KB, so every read past the data returns 0 as on Maxwell.
                bool indexed = b.set == 0 && b.binding < 64 && (dynamic_uniform_bindings(s) >> b.binding & 1);
                // NX_UBO_DUMP=<dir> (+NX_UBO_DUMP_FROM/_TO): write every DISTINCT uniform block bound in the
                // frame window once, with an index, so a grey run and a red run can be diffed byte for byte.
                // Scanning every float of every binding on every draw stalls the run (the hang detector fires),
                // so this dedupes by (frame,address,size) and copies each block at most once.
                {
                    static const char* ud_dir = std::getenv("NX_UBO_DUMP");
                    if (ud_dir && p) {
                        static const uint64_t ud_lo = std::getenv("NX_UBO_DUMP_FROM")
                                                          ? std::strtoull(std::getenv("NX_UBO_DUMP_FROM"), nullptr, 10)
                                                          : 0;
                        static const uint64_t ud_hi = std::getenv("NX_UBO_DUMP_TO")
                                                          ? std::strtoull(std::getenv("NX_UBO_DUMP_TO"), nullptr, 10)
                                                          : ~0ull;
                        static std::set<std::pair<uint64_t, uint32_t>> ud_seen;
                        static FILE* ud_idx = nullptr;
                        static uint32_t ud_seq = 0;
                        static uint64_t ud_ok = 0, ud_fail = 0;
                        static uint32_t ud_idx_told = 0;
                        const uint64_t fr = nx::g_frame.load();
                        // UBODUMP-REPORT: one line proving the branch is reached at all, and with what.
                        {
                            static bool first = true;
                            if (first) {
                                first = false;
                                log("UBODUMP armed dir=%s window=%llu..%llu first f=%llu set=%d bind=%u idx=%d "
                                    "addr=%llx size=%llx", ud_dir, (unsigned long long)ud_lo,
                                    (unsigned long long)ud_hi, (unsigned long long)fr, b.set, b.binding,
                                    b.nvn.index, (unsigned long long)r.address, (unsigned long long)r.size);
                            }
                        }
                        if (fr >= ud_lo && fr <= ud_hi && ud_seq < 20000u) {
                            const uint32_t nb = uint32_t(std::min<uint64_t>(r.size, 0x10000));
                            if (nb && ud_seen.insert({uint64_t(p), nb}).second) {
                                char name[512];
                                std::snprintf(name, sizeof name, "%s/blk_%05u_%d_%u_%d_f%llu.bin", ud_dir,
                                              ud_seq, b.set, b.binding, b.nvn.index, (unsigned long long)fr);
                                FILE* f = std::fopen(name, "wb");
                                if (!f && ud_fail++ == 0)  // UBODUMP-REPORT
                                    log("UBODUMP open failed: %s errno=%d", name, errno);
                                if (f) {
                                    std::fwrite(p, 1, nb, f);
                                    std::fclose(f);
                                    ud_ok++;
                                }
                                if (!ud_idx) {
                                    ud_idx = std::fopen((std::string(ud_dir) + "/index.txt").c_str(), "w");
                                    if (!ud_idx && ud_idx_told++ == 0)  // UBODUMP-REPORT
                                        log("UBODUMP index open failed: %s errno=%d", ud_dir, errno);
                                }
                                if (ud_idx) {
                                    std::fprintf(ud_idx, "%05u %d %u %d %d %u %s\n", ud_seq, b.set, b.binding,
                                                 b.nvn.index, st, nb, s->hash.c_str());
                                    std::fflush(ud_idx);
                                }
                                ud_seq++;
                            }
                        }
                        if (fr > ud_hi) {
                            static bool told = false;
                            if (!told) {
                                told = true;
                                log("UBODUMP %s wrote %llu blocks (%llu failed), seq=%u",  // UBODUMP-REPORT
                                    ud_dir, (unsigned long long)ud_ok, (unsigned long long)ud_fail, ud_seq);
                            }
                        }
                    }
                }
                // NX_WPROBE=<frame>: for that presented frame only, one line per (stage,slot)
                // uniform block with the quads the world lighting formula reads. The UBO dump
                // dedupes globally by (address,size), so it can miss the block an individual
                // draw really saw; this reads the slots live at the draw. O(1) per slot.
                {
                    static const char* wp = std::getenv("NX_WPROBE");
                    static const uint64_t wp_frame = wp ? std::strtoull(wp, nullptr, 10) : ~0ull;
                    static uint32_t wp_n = 0;
                    if (wp && p && st == 1 && b.nvn.index >= 0 && b.nvn.index < 18 && wp_n < 400 &&
                        nx::g_frame.load() >= wp_frame) {
                        // Keyed by (shader, index): keying by index alone let the first draws of the
                        // run consume all 18 slots, so the world shader's lighting blocks were never
                        // printed. A handful of keys is all this needs; the cap bounds the work.
                        static std::set<std::pair<std::string, int>> seen;
                        if (seen.insert({s->hash, b.nvn.index}).second) {
                            const uint64_t n = std::min<uint64_t>(r.size / 16, 4096);
                            const float* f = reinterpret_cast<const float*>(p);
                            int offs[64];
                            int no = 0;
                            if (b.nvn.index == 3) {  // cb6: lighting quads plus the view/projection rows
                                for (int k : {5, 10, 11, 12, 13, 14, 15, 17, 18, 23}) offs[no++] = k;
                                for (int k = 28; k <= 43; k++) offs[no++] = k;
                            }
                            else if (b.nvn.index == 5)  // cb8
                                for (int k : {0, 5, 29, 30, 31, 32, 35, 38, 52, 53, 54}) offs[no++] = k;
                            else if (b.nvn.index == 7)  // cb10
                                for (int k : {0x190, 0x191, 0x192, 0x193, 0x194, 0x195, 0x196, 0x1ae,
                                              0x1cc, 0x1ea, 0x208, 0x226, 0x227, 0x228, 0x229, 0x22a,
                                              0x22b, 0x22d})
                                    offs[no++] = k;
                            else
                                for (uint64_t k = 0; k < 4; k++) offs[no++] = int(k);
                            std::string out;
                            char q[160];
                            for (int i = 0; i < no; i++) {
                                const int k = offs[i];
                                const bool ok = uint64_t(k) * 4 + 3 < n * 4;
                                std::snprintf(q, sizeof q, " [%x]=%g,%g,%g,%g", k,
                                              ok ? f[4 * k] : 0.0f, ok ? f[4 * k + 1] : 0.0f,
                                              ok ? f[4 * k + 2] : 0.0f, ok ? f[4 * k + 3] : 0.0f);
                                out += q;
                            }
                            wp_n++;
                            log("WPROBE f=%llu fs=%s idx=%d bind=%u addr=%llx size=%llu%s",
                                (unsigned long long)nx::g_frame.load(), s->hash.c_str(), b.nvn.index,
                                b.binding, (unsigned long long)r.address, (unsigned long long)r.size,
                                out.c_str());
                        }
                    }
                }
                info = uniform_buffer_of(cb, p, p ? std::min<uint64_t>(r.size, 0x10000) : 0, indexed ? 0x10000 : 0x1000,st,b.nvn.index);
                break;
            }
            case NvnSource::StorageBuffer: {
                const uint8_t* p;
                uint64_t size;
                bool written = storage(s, b, st, p, size);
                if (!written && s->stage != ShaderStage::Compute && written_overlaps(p, size)) written_count_bind();
                // At least 64 KB: Metal does not bound-check, and a shader writing past a small or missing
                // buffer overwrote the next data in the upload buffer (garbage everywhere after a compute).
                info = storage_buffer_of(cb,shaders,b,p,size,written);
                // Graphics storage may write even when the compute write-back policy says otherwise.
                // Track the actual descriptor, including read-upload aliases; never infer readonly here.
                if (s->stage != ShaderStage::Compute) written_track_storage(info);
                break;
            }
            case NvnSource::DriverConstants: {
                if (const uint8_t* block = shared ? constants_block(s->stage, st) : nullptr) {
                    if(immutable_upload_hints_on())info=immutable_upload_of(cb,block,0x1000,0x1000,kSupportBlocks+g_constants_last[s->stage==ShaderStage::Fragment],false);
                    else{const Upload u=dedup_upload(block,0x1000,0x1000,256);info={u.buffer,u.offset,0x1000};}
                    break;
                }
                d.buffer_scratch_fallback=true;
                if(validate_inputs)memo_fallbacks|=2; // actual constants cache fallback
                auto c0 = driver_constants(s->stage, st);
                info = buffer_of(cb, c0.data(), c0.size(), 16, false, false);
                break;
            }
            default: info = buffer_of(cb, nullptr, 0x1000, 16, false, false); break;
        }
        VkDescriptorType type = VkDescriptorType(b.type);
        if (b.set == 0 && b.binding < 64 && layout.dynamic >> b.binding & 1) {  // the offset goes with the bind
            d.dynamic |= 1ull << b.binding, d.dynamic_offset[b.binding] = uint32_t(info.offset);
            info.offset = 0, type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        }
        buffers.push_back(info);
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set_of(b.set);
        w.dstBinding = b.binding;
        w.descriptorCount = 1;
        w.descriptorType = type;
        w.pBufferInfo = &buffers.back();
        writes.push_back(w);
    }
    if(validate_inputs&&memo_allowed){
        const auto& memo_inputs=*memo_storage;
        DescriptorMemoOutputs outputs{};outputs.count=uint32_t(buffers.size());outputs.dynamic=d.dynamic;
        if(buffers.size()<=outputs.limit&&writes.size()==buffers.size()){
            for(size_t k=0;k<buffers.size();++k){const auto& buffer=buffers[k];const auto& write=writes[k];
                auto& output=outputs.buffers[k];output.buffer=handle_bits(buffer.buffer);output.offset=buffer.offset;output.range=buffer.range;
                output.set=d.set_index[k];output.binding=write.dstBinding;output.type=uint32_t(write.descriptorType);
                output.dynamic_offset=output.set==0&&output.binding<64&&(d.dynamic>>output.binding&1)?d.dynamic_offset[output.binding]:0;
            }
        }else outputs.count=uint32_t(outputs.limit+1);
        const uint64_t after=g_descriptor_input_epoch;
        if(current_epoch()!=memo_inputs.resource_epoch)outputs.count=uint32_t(outputs.limit+1);
        auto& memo=descriptor_input_memo();
        if(memo_candidate&&memo.mismatches<8&&after==memo_inputs.memory_epoch&&outputs.count==memo_inputs.buffers&&outputs.count<=outputs.limit){
            const auto* previous=memo.previous_outputs();
            if(previous&&!(*previous==outputs)){
                size_t first=0;
                while(first<std::min(previous->count,outputs.count)&&previous->buffers[first]==outputs.buffers[first])++first;
                log("descriptor input mismatch detail: frame %llu mark %llu submit %llu program %llx first %zu count %u->%u dynamic %llx->%llx; scratch_fallback_bits %u (support=1 constants=2), blocks %zu/%zu constants %zu/%zu upload_bytes %llu->%llu no_dedup %u; original paths retained",
                    (unsigned long long)nx::g_frame.load(),(unsigned long long)memo_inputs.replay_mark,(unsigned long long)memo_inputs.submit_generation,
                    (unsigned long long)memo_inputs.program,first,previous->count,outputs.count,(unsigned long long)previous->dynamic,(unsigned long long)outputs.dynamic,
                    memo_fallbacks,g_support_used,kSupportBlocks,g_constants_used,kBlocks,(unsigned long long)memo_upload_before,(unsigned long long)upload_bytes_used(),unsigned(std::getenv("NX_NO_DEDUP")!=nullptr));
                if(first<previous->count&&first<outputs.count){
                    const auto& old=previous->buffers[first];const auto& now=outputs.buffers[first];
                    const auto [shader,binding]=layout.bindings.buffers[first];
                    log("descriptor input mismatch tuple: fields %x (buffer=1 offset=2 range=4 set=8 binding=10 type=20 dynamic_offset=40); shader %s source %u index %d; old [%llx,%llu,%llu,%u,%u,%u,%u] new [%llx,%llu,%llu,%u,%u,%u,%u]",
                        descriptor_buffer_difference(old,now),shader->hash.c_str(),unsigned(binding->nvn.source),binding->nvn.index,
                        (unsigned long long)old.buffer,(unsigned long long)old.offset,(unsigned long long)old.range,old.set,old.binding,old.type,old.dynamic_offset,
                        (unsigned long long)now.buffer,(unsigned long long)now.offset,(unsigned long long)now.range,now.set,now.binding,now.type,now.dynamic_offset);
                }
            }
        }
        const uint64_t old_mismatches=memo.mismatches;
        memo.observe(memo_inputs,outputs,memo_candidate,after);
        if(memo.mismatches!=old_mismatches)++g_memo_mismatch_fallbacks[memo_fallbacks&3];
    }
    const DrawTextures& t = g_textures;
    const TexBindings& tex_bindings = current_tex_bindings();
    for (size_t k = 0; k < tex_bindings.size(); k++) {
        auto [s, b] = tex_bindings[k];
        const ResolvedTexture r = k < t.resolved.size() ? t.resolved[k] : ResolvedTexture{};
        VkDescriptorImageInfo ii{};
        ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        // The image the view really belongs to (null: the 1x1 dummy, which lives in SHADER_READ_ONLY and stays
        // there). bind_sets corrects ii.imageLayout to this image's layout at bind time.
        GpuImage* sampled_image = nullptr;
        if (k < g_pre_resolved.size() && g_pre_resolved[k].valid) {
            const PreResolvedTex& pr = g_pre_resolved[k];
            ii.imageView = pr.view;
            ii.imageLayout = pr.layout;
            sampled_image = pr.image;
        } else {
            ii.imageView = r.texture ? sampled_view(cb, r.texture, b->image, &r.view, &ii.imageLayout, &sampled_image)
                                     : dummy_view(cb, b->image);
            if (tex_resolve_cache_on() && r.texture && sampled_image && ii.imageView != VK_NULL_HANDLE &&
                k < g_pre_resolved.size() && g_pre_resolved[k].slot != kNoHandleSlot) {
                const uint32_t slot = g_pre_resolved[k].slot;
                const HandleSlotKey& sk = g_handle_keys[slot];
                if (sk.generation == g_handle_generation && sk.texture == r.texture && sk.object &&
                    !pass_wrote(sampled_image) && !clears_pending_image(sampled_image)) {
                    HandleSlotData& sd = g_handle_data[slot];
                    sd.resolved_epoch = g_tex_resolve_epoch;
                    sd.resolved_frame = nx::g_frame.load(std::memory_order_relaxed);
                    sd.resolved_type = view_type(b->image);
                    sd.resolved_shadow = r.shadow;
                    sd.resolved_ready = true;
                    sd.resolved_dummy = false;
                    sd.resolved_uploaded = sampled_image->uploaded;
                    sd.resolved_rendered = sampled_image->rendered;
                    sd.resolved_alpha_from_r = sampled_image->alpha_from_r;
                    sd.resolved_image = sampled_image;
                    sd.resolved_view = ii.imageView;
                    sd.resolved_layout = ii.imageLayout;
                    resolved_slot_register(slot, sampled_image);
                }
            }
        }
        ii.sampler = r.vk_sampler ? r.vk_sampler : sampler_for(r.sampler, r.shadow);
        // NX_TRACE_SHADOW=1: every set-2 write of a binding the shader declares as a DEPTH image, with the decision
        // that produced its sampler. This is the measurement VUID-vkCmdDrawIndexed-None-06479 needs: which binding,
        // what the guest's sampler asked for, what the resolved image was, and which view and sampler went out.
        static const bool trace_shadow = std::getenv("NX_TRACE_SHADOW") != nullptr;
        if (trace_shadow && b->image.depth) {
            static uint64_t n = 0;
            if (++n <= 40) {
                GpuImage* ti = r.texture ? image_of(r.texture) : nullptr;
                log("nvn: SET2 binding %u %s: decl depth 1, guest compare %u/%u -> shadow %d; texture %llx%s%s; "
                    "view %llx sampler %llx", b->binding, b->name.c_str(), r.sampler.compare_mode,
                    r.sampler.compare_func, int(r.shadow), (unsigned long long)r.texture,
                    ti ? " img " : " no image", ti ? (ti->aspect == VK_IMAGE_ASPECT_COLOR_BIT ? "COLOUR" : "depth") : "",
                    (unsigned long long)ii.imageView, (unsigned long long)ii.sampler);
            }
        }
        images.push_back(ii);
        d.tex_writes.push_back({&images.back(), sampled_image});
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set_of(2);
        w.dstBinding = b->binding;
        w.descriptorCount = 1;
        w.descriptorType = VkDescriptorType(b->type);
        w.pImageInfo = &images.back();
        writes.push_back(w);
    }
    for (auto [s, binding] : layout.bindings.images) {
        int st = api_stage(s->stage);
        const DescriptorBinding& b = *binding;
        uint64_t handle = b.nvn.source == NvnSource::ImageBinding && b.nvn.index >= 0 && b.nvn.index < 16
                              ? g_state.images[st][b.nvn.index]
                              : 0;
        uint64_t texture = 0;
        SamplerInfo si;
        ViewInfo view;
        if (handle) texture_for(handle & 0xFFFFF, texture, si, &view);
        VkDescriptorImageInfo ii{};
        ii.imageView = storage_view(cb, texture, b.image, texture ? &view : nullptr);
        ii.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        images.push_back(ii);
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set_of(3);
        w.dstBinding = b.binding;
        w.descriptorCount = 1;
        w.descriptorType = VkDescriptorType(b.type);
        w.pImageInfo = &images.back();
        writes.push_back(w);
    }
}

// A set with no binding in the layout is statically used by no shader, so nothing need be bound there: the runs of
// sets build_sets allocated are bound, in ascending order (each bind leaves the lower sets, bound with this same
// layout, undisturbed).
bool copied_buffer_observation(uint32_t set,uint32_t binding,VkDescriptorBufferInfo& info){
    if(g_sets.reused_buffer_sets||g_sets.sets_bound)return false;
    for(size_t n=0;n<g_sets.writes.size();++n){const auto& w=g_sets.writes[n];
        if(g_sets.set_index[n]!=set||w.dstBinding!=binding||!w.pBufferInfo)continue;
        auto result=*w.pBufferInfo;if(set==0&&binding<64&&(g_sets.dynamic>>binding&1)){
            if(result.offset>UINT64_MAX-g_sets.dynamic_offset[binding])return false;result.offset+=g_sets.dynamic_offset[binding];}
        info=result;return true;
    }return false;
}
bool bound_texture_observation(size_t index,const ShaderInfo* shader,uint32_t set,uint32_t binding,GpuImage*& image,VkDescriptorImageInfo& info){
    const TexBindings& tex_bindings = current_tex_bindings();
    if(!shader||!g_sets.sets_bound||index>=g_sets.tex_writes.size()||index>=tex_bindings.size())return false;
    const auto& [owner,b]=tex_bindings[index];const auto& write=g_sets.tex_writes[index];
    if(owner!=shader||!b||b->set!=set||b->binding!=binding||!write.info||!write.info->imageView)return false;
    image=write.image;info=*write.info;return true;
}
bool copied_uniform_upload(const ShaderInfo* shader,unsigned slot,uint64_t bytes,VkDescriptorBufferInfo& out){
    if(!shader||g_sets.reused_buffer_sets||g_sets.sets_bound)return false;
    for(const auto& b:shader->refl.bindings){
        if((b.nvn.source!=NvnSource::UniformBlock&&b.nvn.source!=NvnSource::UniformAsStorage)||b.nvn.index!=int(slot))continue;
        for(size_t i=0;i<g_sets.writes.size();++i){const auto& w=g_sets.writes[i];
            if(g_sets.set_index[i]!=b.set||w.dstBinding!=b.binding||!w.pBufferInfo)continue;
            auto info=*w.pBufferInfo;
            if(info.range<bytes)return false;
            if(b.set==0&&b.binding<64&&(g_sets.dynamic>>b.binding&1)){
                if(info.offset>UINT64_MAX-g_sets.dynamic_offset[b.binding])return false;
                info.offset+=g_sets.dynamic_offset[b.binding];
            }
            out=info;return true;
        }
    }
    return false;
}
 namespace {
 BoundDrawSets g_bound_draw_sets;
 struct DescBindCache {
     VkCommandBuffer cb = VK_NULL_HANDLE;
     uint64_t generation = 0;
     VkPipelineBindPoint point = VK_PIPELINE_BIND_POINT_MAX_ENUM;
     VkPipelineLayout layout = VK_NULL_HANDLE;
     VkDescriptorSet sets[4] = {};
     uint32_t dyn_count = 0;
     uint32_t dyn_offsets[64] = {};
     bool valid = false;
 };
 DescBindCache g_desc_bind_cache;
 uint64_t g_desc_bind_generation = 1;
 uint64_t g_desc_bind_hits = 0, g_desc_bind_misses = 0;
 bool desc_bind_cache_on() {
     static const bool on = [] {
         const char* e = std::getenv("NX_DESC_BIND_CACHE");
         return !(e && e[0] == '0');
     }();
     return on;
 }
 void bind_descriptor_runs(VkCommandBuffer cb,VkPipelineBindPoint point,VkPipelineLayout layout,const VkDescriptorSet* sets,uint32_t count,const uint32_t* offsets){
     const bool use_cache = desc_bind_cache_on() && !draw_slow(kSlowEmptySets) && count <= 64;
     if (use_cache && g_desc_bind_cache.valid &&
         g_desc_bind_cache.cb == cb &&
         g_desc_bind_cache.generation == g_desc_bind_generation &&
         g_desc_bind_cache.point == point &&
         g_desc_bind_cache.layout == layout) {
         // Per-set dirty check: with identical layout, binding set k does not disturb sets j != k.
         // Dynamic offsets belong exclusively to set 0 (verified in build_sets / bind_sets).
         uint32_t dirty = 0;
         if (sets[0]) {
             if (g_desc_bind_cache.sets[0] != sets[0] ||
                 g_desc_bind_cache.dyn_count != count ||
                 (count > 0 && std::memcmp(g_desc_bind_cache.dyn_offsets, offsets, count * sizeof(uint32_t)) != 0))
                 dirty |= 1u;
         }
         for (uint32_t k = 1; k < 4; ++k) {
             if (sets[k] && g_desc_bind_cache.sets[k] != sets[k]) dirty |= 1u << k;
         }
         if (!dirty) {
             ++g_desc_bind_hits;
             return;
         }
         ++g_desc_bind_misses;
         for (uint32_t k = 0; k < 4;) {
             if (!(dirty >> k & 1)) {
                 ++k;
                 if (!sets[k - 1]) ++g_sets_skipped;
                 continue;
             }
             uint32_t n = 1;
             while (k + n < 4 && (dirty >> (k + n) & 1)) ++n;
             CpuReplayScope detail_bind(CpuReplayStage::DescriptorBind);
             p_vkCmdBindDescriptorSets(cb, point, layout, k, n, sets + k, k == 0 ? count : 0, k == 0 ? offsets : nullptr);
             for (uint32_t j = k; j < k + n; ++j) g_desc_bind_cache.sets[j] = sets[j];
             if (k == 0) {
                 g_desc_bind_cache.dyn_count = count;
                 if (count) std::memcpy(g_desc_bind_cache.dyn_offsets, offsets, count * sizeof(uint32_t));
             }
             k += n;
         }
         return;
     }
     ++g_desc_bind_misses;
     for(uint32_t k=0;k<4;){
         if(!sets[k]){++k;++g_sets_skipped;continue;}
         uint32_t n=1;while(k+n<4&&sets[k+n])++n;
         CpuReplayScope detail_bind(CpuReplayStage::DescriptorBind);
         p_vkCmdBindDescriptorSets(cb,point,layout,k,n,sets+k,k==0?count:0,k==0?offsets:nullptr);
         k+=n;
     }
     if (use_cache) {
         g_desc_bind_cache.cb = cb;
         g_desc_bind_cache.generation = g_desc_bind_generation;
         g_desc_bind_cache.point = point;
         g_desc_bind_cache.layout = layout;
         g_desc_bind_cache.sets[0] = sets[0];
         g_desc_bind_cache.sets[1] = sets[1];
         g_desc_bind_cache.sets[2] = sets[2];
         g_desc_bind_cache.sets[3] = sets[3];
         g_desc_bind_cache.dyn_count = count;
         if (count) std::memcpy(g_desc_bind_cache.dyn_offsets, offsets, count * sizeof(uint32_t));
         g_desc_bind_cache.valid = true;
     } else {
         g_desc_bind_cache.valid = false;
     }
 }
 }
 void desc_bind_cache_invalidate() {
     g_desc_bind_cache.valid = false;
     g_desc_bind_cache.layout = VK_NULL_HANDLE;
     std::memset(g_desc_bind_cache.sets, 0, sizeof g_desc_bind_cache.sets);
     ++g_desc_bind_generation;
 }
 bool bound_draw_sets(VkCommandBuffer cb,const ProgramLayout& layout,BoundDrawSets& out){
     if(g_bound_draw_sets.cb!=cb||g_bound_draw_sets.layout!=layout.layout)return false;
     out=g_bound_draw_sets;return true;
 }
 void rebind_draw_sets(const BoundDrawSets& d){
     desc_bind_cache_invalidate();
     bind_descriptor_runs(d.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,d.layout,d.sets,d.count,d.offsets);
 }
 void bind_sets(VkCommandBuffer cb, VkPipelineBindPoint point, const ProgramLayout& layout) {
    CpuReplayScope cpu_scope(CpuReplayStage::DriverCommands);
    Descriptors& d = g_sets;
    d.sets_bound=true;
    // VUID-vkCmdDrawIndexed-imageLayout-00344. build_sets runs BEFORE begin_rendering (nvn_draw.cpp:595 then :633),
    // and sampled_view (nvn_pipeline.cpp:1109-1110) both transitions the image and decides what the descriptor will
    // declare. begin_rendering then moves the same image to GENERAL and latches rendered -- so a draw that BEGINS a
    // pass whose target it also samples left the descriptor declaring SHADER_READ_ONLY_OPTIMAL while the image was in
    // GENERAL. It fired exactly once, because every later draw of that pass already had rendered == true.
    // bind_sets is the first point that runs after begin_rendering (:792), so the true layout is knowable here: take
    // it from the image itself, and the descriptor and the tracker agree by construction. No transition is added and
    // nothing is silenced -- a genuinely wrong layout still reports, because this states what the image IS.
    // Before resolve_sets on purpose: the set cache keys on the declared layout (resolve_sets, :372-373), so a value
    // corrected afterwards would leave the cache keyed by the stale one.
    for (Descriptors::TexWrite& tw : d.tex_writes)
        if (tw.image && tw.info) tw.info->imageLayout = tw.image->layout;
    if (set_cache_on()) resolve_sets(layout);
    finish_prepared_buffers(cb,layout);
    if (!d.writes.empty()) {
        CpuReplayScope detail_update(CpuReplayStage::DescriptorUpdate);
        p_vkUpdateDescriptorSets(vk_device(), uint32_t(d.writes.size()), d.writes.data(), 0, nullptr);
    }
    // Set 0's dynamic offsets, in binding order (every dynamic binding of the layout; one no stage wrote: 0).
    uint32_t offsets[64];
    uint32_t noff = 0;
     for (uint64_t m = layout.dynamic; m; m &= m - 1) {
        uint32_t b = uint32_t(__builtin_ctzll(m));
         offsets[noff++] = d.dynamic >> b & 1 ? d.dynamic_offset[b] : 0;
     }
     static const bool native_capture=[] {const char* p=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");return p&&std::strcmp(p,"1")==0;}();
     if(native_capture)g_bound_draw_sets={};
     if(native_capture&&point==VK_PIPELINE_BIND_POINT_GRAPHICS){
         g_bound_draw_sets.cb=cb;g_bound_draw_sets.layout=layout.layout;g_bound_draw_sets.count=noff;
         std::copy(d.sets,d.sets+4,g_bound_draw_sets.sets);
         std::copy(offsets,offsets+noff,g_bound_draw_sets.offsets);
     }
    if (draw_slow(kSlowEmptySets)) {
        g_desc_bind_cache.valid = false;
        {
            CpuReplayScope detail_bind(CpuReplayStage::DescriptorBind);
            p_vkCmdBindDescriptorSets(cb, point, layout.layout, 0, 4, d.sets, noff, offsets);
        }
        return;
    }
    bind_descriptor_runs(cb,point,layout.layout,d.sets,noff,offsets);
}

// Updates descriptor sets and captures {sets[0..3], dyn_count, dyn_offsets} for
// deferred secondary command buffer recording without emitting vkCmdBindDescriptorSets on `cb`.
void bind_sets_capture(VkCommandBuffer cb, const ProgramLayout& layout,
                       VkDescriptorSet out_sets[4], uint32_t& out_dyn_count, uint32_t out_dyn_offsets[64]) {
    CpuReplayScope cpu_scope(CpuReplayStage::DriverCommands);
    Descriptors& d = g_sets;
    d.sets_bound = true;
    for (Descriptors::TexWrite& tw : d.tex_writes)
        if (tw.image && tw.info) tw.info->imageLayout = tw.image->layout;
    if (set_cache_on()) resolve_sets(layout);
    finish_prepared_buffers(cb, layout);
    if (!d.writes.empty()) {
        CpuReplayScope detail_update(CpuReplayStage::DescriptorUpdate);
        p_vkUpdateDescriptorSets(vk_device(), uint32_t(d.writes.size()), d.writes.data(), 0, nullptr);
    }
    uint32_t noff = 0;
    for (uint64_t m = layout.dynamic; m; m &= m - 1) {
        uint32_t b = uint32_t(__builtin_ctzll(m));
        out_dyn_offsets[noff++] = (d.dynamic >> b & 1) ? d.dynamic_offset[b] : 0;
    }
    out_dyn_count = noff;
    std::copy(d.sets, d.sets + 4, out_sets);
    g_desc_bind_cache.valid = false;
}

// Private fast6 subresource-aware pass_wrote (implemented in src-o3/nvn_draw.cpp).
bool pass_wrote_view(const GpuImage* img, const ViewInfo& v);

// Texture bindings of a program's stages and their handles, into g_textures. kNeedBreak: one needs a transfer or a
// layout change (so no render pass may be open while the sets are built); kSampledPending: one has a pending clear.
uint32_t gather_textures(const ProgramLayout& layout) {
    CpuReplayScope cpu_scope(CpuReplayStage::Resources);
    DrawTextures& t = g_textures;
    const TexBindings& bindings = layout.bindings.textures;
    g_tex_bindings_ptr = &bindings;
    if (draw_slow(kSlowScratch)) {
        t = DrawTextures{};
        t.bindings = bindings;
    } else if (studio_sig_on()) {
        t.bindings = bindings;
    }
    const size_t tex_count = bindings.size();
    uint32_t out = layout.bindings.images.empty() ? 0 : kNeedBreak;  // storage images change layout
    t.handles.resize(tex_count);
    t.resolved.resize(tex_count);
    g_pre_resolved.resize(tex_count);
    const bool resolve_cache = tex_resolve_cache_on();
    const bool is_pass_open = pass_open();
    const uint64_t submit_ns = submit_start_ns();
    const uint64_t cur_frame = nx::g_frame.load(std::memory_order_relaxed);
    for (size_t k = 0; k < tex_count; k++) {
        auto [s, b] = bindings[k];
        int st = api_stage(s->stage);
        uint64_t handle = 0;
        if (b->nvn.source == NvnSource::SamplerBinding && b->nvn.index >= 0 && b->nvn.index < 32)
            handle = g_state.textures[st][b->nvn.index];
        else if (b->nvn.source == NvnSource::HandleInUniform && b->nvn.bank >= 3) {
            const Range& r = g_state.uniforms[st][b->nvn.bank - 3];
            const uint8_t* p = r.address ? guest_bytes(r.address) : nullptr;
            if (p && uint64_t(b->nvn.word) * 4 + 4 <= r.size) handle = *reinterpret_cast<const uint32_t*>(p + b->nvn.word * 4);
        }
        t.handles[k] = handle;
        ResolvedTexture& r = t.resolved[k];
        r.vk_sampler = VK_NULL_HANDLE;
        uint64_t texture = 0;
        // A pool entry naming a texture that no longer exists samples the dummy, like no texture: it ended the
        // render pass at every draw (~1.4M times in a run, docs/nvn/DEBUG.md #34).
        uint16_t* hint = b->nvn.source == NvnSource::SamplerBinding && b->nvn.index >= 0 && b->nvn.index < 32
                             ? &g_bound_handle_slots[st][b->nvn.index]
                             : nullptr;
        const uint32_t slot = handle_slot(handle, hint);
        Texture* sampled_obj = nullptr;
        if (slot != kNoHandleSlot) {
            const HandleSlotKey& sk = g_handle_keys[slot];
            const HandleSlotData& sd = g_handle_data[slot];
            if (sk.object) texture = sk.texture, sampled_obj = sk.object, sk.object->last_sampled = submit_ns;
            r.sampler = sd.sampler, r.view = sd.view;
        } else {
            r.sampler = SamplerInfo{};
            r.view = ViewInfo{};
            lookup_handle(handle, texture, r.sampler, &r.view);
            if (Texture* sampled = texture ? get<Texture>(texture) : nullptr)
                sampled_obj = sampled, sampled->last_sampled = submit_ns;
            else
                texture = 0;
        }
        // A shader that declares a DEPTH image and issues OpImageSampleDref* needs a sampler with a compare op: the
        // texel the instruction returns IS the comparison's result, and Vulkan makes that a poison value without one.
        // So the flag stays what the shader declared, as it was before. Keying it on the guest sampler's
        // compare_mode instead (the Ryujinx rule) was measured and does NOT silence the layer: both flagged bindings
        // report compare mode 0, yet VUID-vkCmdDrawIndexed-None-06479 fires anyway, because the layer's rule is about
        // the VIEW the shader compares against -- the sampler never enters into it.
        r.shadow = b->image.depth;
        g_pre_resolved[k].valid = false;
        g_pre_resolved[k].slot = slot;
        if (slot != kNoHandleSlot) {  // the same for every draw: a cache key built per binding otherwise (nvn_sampler.cpp)
            HandleSlotData& sd = g_handle_data[slot];
            VkSampler& vk = sd.vk_sampler[r.shadow ? 1 : 0];
            if (!vk) vk = sampler_for(sd.sampler, r.shadow);
            r.vk_sampler = vk;
            const HandleSlotKey& sk = g_handle_keys[slot];
            if (resolve_cache && sk.object && sd.resolved_ready && sd.resolved_image &&
                (!sk.object->image || sk.object->image.get() == sd.resolved_image) &&
                sd.resolved_image->image != VK_NULL_HANDLE &&
                sd.resolved_view != VK_NULL_HANDLE &&
                sd.resolved_epoch == g_tex_resolve_epoch &&
                ((!sd.resolved_alpha_from_r && !sk.object->stride) || sd.resolved_frame == cur_frame) &&
                sd.resolved_type == view_type(b->image) &&
                sd.resolved_shadow == r.shadow &&
                sd.resolved_image->layout == sd.resolved_layout &&
                sd.resolved_image->uploaded == sd.resolved_uploaded &&
                sd.resolved_image->rendered == sd.resolved_rendered &&
                sd.resolved_image->alpha_from_r == sd.resolved_alpha_from_r &&
                !sk.object->has_writes.load(std::memory_order_acquire) &&
                (!sk.object->dirty.load(std::memory_order_acquire) || sd.resolved_image->rendered) &&
                (!is_pass_open || !pass_wrote_view(sd.resolved_image, sd.view)) &&
                !clears_pending_image(sd.resolved_image)) {
                ++g_tex_resolve_hits;
                if (sd.resolved_frame != cur_frame) {
                    sd.resolved_frame = cur_frame;
                    nx::nvn::touch_descriptor_image(sd.resolved_image, cur_frame);
                }
                r.texture = texture;
                g_pre_resolved[k] = {true, slot, sd.resolved_image, sd.resolved_view, sd.resolved_layout};
                continue;
            }
        }
        if (resolve_cache && texture) ++g_tex_resolve_misses;
        // What the layer actually requires: the image view being compared must be a format with
        // VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT. The guest leaves a colour texture in a slot its
        // shader declares as depth -- measured on the two flagged bindings, both resolve to a 4x4 R32_SFLOAT
        // (NVN format 0x0a) placeholder -- and no R32 format has that feature. Turning the comparison off is not an
        // option (it would make the Dref a poison value, above), so the binding takes the depth dummy instead:
        // D32_SFLOAT, cleared to 1, which is a legal comparison and a deterministic result. The decision is made from
        // the SHADER's declaration and the resolved image's aspect only, so it is the same on every draw.
        if (b->image.depth && texture) {
            GpuImage* img = image_of_known(texture, sampled_obj);
            if (img && img->aspect == VK_IMAGE_ASPECT_COLOR_BIT) {
                // NX_TRACE_SHADOW=1: the slots behind VUID-vkCmdDrawIndexed-None-06479, with what each decided. This
                // is the measurement v1's Q3 was missing: which handle, size, format and guest compare mode sit
                // behind the two flagged bindings.
                static const bool trace = std::getenv("NX_TRACE_SHADOW") != nullptr;
                if (trace) {
                    static uint64_t n = 0;
                    if (++n <= 32)
                        log("nvn: shadow binding %u %s: shader declares depth, colour image bound (handle %llx, "
                            "%ux%u format %d, NVN format %#x); guest sampler compare mode %u func %u; %s as the "
                            "R32 placeholder it is -> sampled as the depth dummy (D32_SFLOAT)",
                            b->binding, b->name.c_str(), (unsigned long long)handle, img->width, img->height,
                            int(img->format), img->nvn_format, r.sampler.compare_mode, r.sampler.compare_func,
                            img->rendered ? "rendered" : "uploaded");
                }
                texture = 0;
            }
        }
        r.texture = texture;
        GpuImage* img = nullptr; // PATCH-SAMPLED-IMAGE-REUSE: use the image checked just above.
        if (texture ? !sampled_ready_image_known(texture, sampled_obj, img) : !dummy_ready(b->image)) out |= kNeedBreak;
        if (!texture) continue;
        // Sampling one of the open pass's targets (a depth buffer read back by the character lighting) needs what
        // was rendered stored first: a fresh pass. SetRenderTargets used to end every pass, which did this by chance
        // (docs/nvn/DEBUG.md #35). Only when a draw of this pass wrote it (pass_wrote, nvn_draw.cpp).
        if (is_pass_open && pass_wrote_view(img, r.view)) out |= kNeedBreak;
        if (clears_pending_image(img)) out |= kNeedBreak | kSampledPending;
    }
    return out;
}

// Missing attributes use the constant (0,0,0,1), not an all-zero vec4. In particular,
// Octo's expression mesh uses the missing input's W for opacity. Keep the existing
// 64-byte footprint and stride-zero binding; dedup may share these immutable bytes.
Upload zero_stream() {
    static const float defaults[16] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (!draw_slow(kSlowUploads)) return dedup_upload(reinterpret_cast<const uint8_t*>(defaults), sizeof defaults, sizeof defaults, 16);
    Upload z = upload_alloc(sizeof defaults, 16);
    std::memcpy(z.ptr, defaults, sizeof defaults);
    return z;
}

struct IbUploadHint {
    const uint8_t* ptr = nullptr;
    uint64_t size = 0;
    uint64_t align = 0;
    uint64_t epoch = 0;
    Upload upload{};
};
    static constexpr size_t kIbUploadHintSlots = 512;
static IbUploadHint g_ib_upload_hints[kIbUploadHintSlots][2];
static uint8_t g_ib_hint_next[kIbUploadHintSlots] = {};
static uint64_t g_ib_hint_hits = 0, g_ib_hint_misses = 0;

// draw_inputs (nvn_written.cpp) with the indices shared: a mesh drawn in several passes of a submit (depth, shadows,
// colour) had its index buffer copied each time. Guest bytes, like the vertex streams, so dedup's rule holds; 8-bit
// indices are widened per draw as before.
bool draw_inputs_shared(VkCommandBuffer cb, const ShaderInfo* vs, bool indexed, const Cmd& c, DrawInputs& in) {
    CpuReplayScope cpu_scope(CpuReplayStage::VertexIndex);
    if (!indexed || draw_slow(kSlowUploads) || vk_index_type(c.mask) == VK_INDEX_TYPE_UINT8_EXT)
        return draw_inputs(cb, vs, indexed, c, in);
    draw_inputs(cb, vs, false, c, in);  // the vertex streams
    const uint8_t* p = guest_bytes(c.a[0]);
    if (!p) return false;
    in.index_type = vk_index_type(c.mask);
    uint64_t bytes = uint64_t(uint32_t(c.i[0])) * index_size(c.mask);
    uint64_t align = index_size(c.mask);
    in.index_bytes = bytes;
    static const bool no_dedup = std::getenv("NX_NO_DEDUP") != nullptr;
    const bool can_hint = !no_dedup && !draw_slow(~0u);
    const bool disjoint = !written_ranges_present() || (buffer_range_fastpath_on() && !written_overlaps(p, bytes));
    const uint64_t epoch = nx::nvn::g_vb_ib_epoch;
    const size_t slot = ((reinterpret_cast<uintptr_t>(p) >> 4) ^ (reinterpret_cast<uintptr_t>(p) >> 12) ^ (bytes >> 4)) & (kIbUploadHintSlots - 1);
    if (can_hint && disjoint && epoch != 0 && bytes) {
        for (size_t w = 0; w < 2; ++w) {
            const IbUploadHint& h = g_ib_upload_hints[slot][w];
            if (h.epoch == epoch && h.ptr == p && h.size == bytes && h.align == align) {
                ++g_ib_hint_hits;
                in.index = h.upload;
                return true;
            }
        }
    }
    if (!written_read(cb, p, bytes, bytes, align, in.index)) in.index = dedup_upload(p, bytes, bytes, 16);
    if (can_hint && disjoint && epoch != 0 && bytes) {
        ++g_ib_hint_misses;
        if (nx::nvn::g_vb_ib_epoch == epoch &&
            (!written_ranges_present() || (buffer_range_fastpath_on() && !written_overlaps(p, bytes)))) {
            size_t victim = g_ib_hint_next[slot] & 1u;
            for (size_t w = 0; w < 2; ++w) {
                if (g_ib_upload_hints[slot][w].epoch != epoch || g_ib_upload_hints[slot][w].ptr == p) {
                    victim = w;
                    break;
                }
            }
            if (victim == (g_ib_hint_next[slot] & 1u)) g_ib_hint_next[slot] ^= 1u;
            g_ib_upload_hints[slot][victim] = {p, bytes, align, epoch, in.index};
            nx::nvn::vb_ib_hint_mark_pages(p, bytes);
        }
    }
    return true;
}

 void sets_begin_submit() {
     g_bound_draw_sets={};
     g_tex_bindings_ptr = nullptr;
     desc_bind_cache_invalidate();
    immutable_upload_hints_reset();
    g_prepared_buffers.invalidate();
    // Explicitly forget even if a caller changes submit setup ordering later.
    for(auto& stage:g_uniform_upload_hints)for(auto& hint:stage)hint.epoch=0;
    for(auto& stage:g_uniform_upload_alternates)for(auto& slot:stage)for(auto& hint:slot)hint.epoch=0;
    for(auto& set:g_ib_upload_hints)for(auto& h:set)h.epoch=0;
    std::memset(g_ib_hint_next,0,sizeof g_ib_hint_next);
    if(descriptor_input_validation_on())descriptor_input_memo().invalidate();
    handles_reset();
    g_pre_resolved.clear();
    g_set_generation++, g_set_used = 0, g_set_arena.clear();
    g_support_used = g_constants_used = 0;
    g_support_last=kSupportBlocks;
    g_constants_last[0] = g_constants_last[1] = kBlocks;
}

void descriptor_input_validation_log(){
    if(!descriptor_input_validation_on())return;
    const auto& memo=descriptor_input_memo();static uint64_t previous=0;
    if(memo.attempts==previous)return;previous=memo.attempts;
    log("descriptor input validation: %llu attempts, %llu eligible, %llu candidates, %llu equal, %llu mismatches, %llu unstable; %zu KiB fixed snapshots; current buffer/texture paths always execute",
        (unsigned long long)memo.attempts,(unsigned long long)memo.eligible,(unsigned long long)memo.candidates,
        (unsigned long long)memo.matches,(unsigned long long)memo.mismatches,(unsigned long long)memo.unstable,sizeof memo/1024);
    log("descriptor input support cache: %llu requests, %llu last-hit, %llu scratch fallbacks, high-water %zu/%zu; mismatch scratch categories none %llu support %llu constants %llu both %llu (cumulative)",
        (unsigned long long)g_support_requests,(unsigned long long)g_support_hot_hits,(unsigned long long)g_support_fallbacks,g_support_high_water,kSupportBlocks,
        (unsigned long long)g_memo_mismatch_fallbacks[0],(unsigned long long)g_memo_mismatch_fallbacks[1],(unsigned long long)g_memo_mismatch_fallbacks[2],(unsigned long long)g_memo_mismatch_fallbacks[3]);
}

void lookup_hint_log(){
    history_position_lookup_log();
    nx::nvn::command_snapshot_cache_log();
    if(nx::nvn::prepared_upload_lifetime_on())log("nvn: prepared upload lifetime: source-write/ring epoch; all source, binding, shader, resource, command-buffer, scratch and GPU-writer exclusions retained");
    upload_lookup_log();
    if(nx::nvn::uniform_cache_lifetime_on())log("nvn: uniform upload lifetime: dedicated upload epoch; source-write, GPU-written overlap, ring-reset and submit guards retained");
    written_range_fastpath_log();
    if(buffer_range_fastpath_on())log("nvn: uniform range hints: %llu existing-slice hits while disjoint GPU-written ranges were present",(unsigned long long)g_uniform_range_hint_hits);
    log("nvn: immutable upload hints: %llu existing-slice hits, %llu original prepares; %zu bytes fixed; host scratch excluded",
        (unsigned long long)g_immutable_upload_hits,(unsigned long long)g_immutable_upload_misses,sizeof g_immutable_upload_hints);
    const auto& prepared=g_prepared_buffers;
    log("nvn: prepared buffer bindings: %llu candidates / %llu probes, %llu stores, %llu ineligible, %llu unstable, %llu validated, %llu mismatches; %zu bytes fixed; texture/layout paths unchanged",
        (unsigned long long)prepared.hits,(unsigned long long)prepared.probes,(unsigned long long)prepared.stores,
        (unsigned long long)prepared.ineligible,(unsigned long long)prepared.unstable,(unsigned long long)prepared.checks,
        (unsigned long long)prepared.mismatches,sizeof prepared);
    log("nvn: uniform upload hints: %llu existing-slice hits, %llu original prepares; %zu bytes fixed; GPU-written ranges excluded",
        (unsigned long long)g_uniform_hint_hits,(unsigned long long)g_uniform_hint_misses,sizeof g_uniform_upload_hints);
    if(uniform_alternates_on())log("nvn: uniform alternate slices: %llu secondary hits; %zu additional fixed bytes; source, padding, overlap and lifetime guards retained",
        (unsigned long long)g_uniform_alternate_hits,sizeof g_uniform_upload_alternates+sizeof g_uniform_upload_next);
    if(compact_uniform_alignment())log("nvn: compact uniforms: %llu requests, %llu smaller ranges; %llu requested bytes -> %llu descriptor-bound bytes (not actual copied bytes); original read/upload and GPU-writer paths retained",
        (unsigned long long)g_compact_uniform_requests,(unsigned long long)g_compact_uniform_reduced,(unsigned long long)g_compact_uniform_requested_bytes,(unsigned long long)g_compact_uniform_bound_bytes);
    if(compact_storage_reads_on())log("nvn: compact storage reads: %llu requests, %llu admitted; %llu legacy -> %llu descriptor-bound bytes (not actual copied bytes); programs with unknown/any storage writes and writable bindings retain original padding",
        (unsigned long long)g_compact_storage_requests,(unsigned long long)g_compact_storage_admitted,(unsigned long long)g_compact_storage_old_bytes,(unsigned long long)g_compact_storage_new_bytes);
    log("nvn: texture binding hints: %llu existing-slot hits; %zu bytes fixed; readiness/layout paths unchanged",
        (unsigned long long)g_handle_hint_hits,sizeof g_bound_handle_slots);
    log("nvn: index upload hints: %llu hits, %llu misses; %zu bytes fixed",
        (unsigned long long)g_ib_hint_hits, (unsigned long long)g_ib_hint_misses, sizeof g_ib_upload_hints);
    log("nvn/handles: resets kept=%llu flushed=%llu",
        (unsigned long long)g_handle_resets_kept, (unsigned long long)g_handle_resets_flushed);
    if(parallel_upload_prepare_on()){
        const auto& p=g_parallel_upload_counters;
        log("nvn: parallel upload preparation: %llu fresh copies, %llu parallel jobs, %.2f MiB prepared in parallel jobs, %llu workers, %zu KiB threshold; busy %llu unavailable %llu; all jobs complete before return",
            (unsigned long long)p.calls.load(),(unsigned long long)p.parallel.load(),double(p.parallel_bytes.load())/(1<<20),
            (unsigned long long)p.workers.load(),parallel_upload_minimum()/1024,(unsigned long long)p.busy.load(),(unsigned long long)p.unavailable.load());
        log("nvn: upload copy size inventory (<=64K, <=256K, <=1M, <=4M, >4M): %llu/%llu/%llu/%llu/%llu calls, %.2f/%.2f/%.2f/%.2f/%.2f MiB prepared; not bus traffic",
            (unsigned long long)p.sizes[0].load(),(unsigned long long)p.sizes[1].load(),(unsigned long long)p.sizes[2].load(),(unsigned long long)p.sizes[3].load(),(unsigned long long)p.sizes[4].load(),
            double(p.bytes[0].load())/(1<<20),double(p.bytes[1].load())/(1<<20),double(p.bytes[2].load())/(1<<20),double(p.bytes[3].load())/(1<<20),double(p.bytes[4].load())/(1<<20));
    }
}

#ifdef NX_PIPELINE_PREPARATION_FIXTURE
bool prepared_upload_fixture(VkCommandBuffer cb,VkBuffer output,uint64_t offset,VkPipelineLayout pipeline,const VkDescriptorSetLayout* sets){
    const uint64_t saved_mark=t_replay_mark;t_replay_mark=1;
    sets_begin_submit();dedup_reset();
    ShaderInfo shader;shader.stage=ShaderStage::Vertex;shader.masks_known=true;shader.constants.resize(253);
    for(size_t n=0;n<shader.constants.size();++n)shader.constants[n]=uint8_t(n*19+7);
    DescriptorBinding binding;binding.set=0;binding.binding=0;binding.count=1;binding.type=DescriptorType::UniformBuffer;binding.nvn.source=NvnSource::ConstantData;
    ProgramLayout layout;layout.layout=pipeline;for(unsigned n=0;n<4;++n)layout.sets[n]=sets[n];
    layout.bindings.buffers={{&shader,&binding}};
    std::vector<const ShaderInfo*> stages{&shader};VkDescriptorBufferInfo original{};
    for(unsigned n=0;n<3;++n){build_sets(cb,stages,layout);if(!g_sets.buffers.empty())original=g_sets.buffers[0];bind_sets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout);}
    if(!original.buffer||original.range!=256)return false;
    const auto previous_set=g_sets.sets[0];const auto previous_hits=g_prepared_buffers.hits,previous_checks=g_prepared_buffers.checks;
    for(unsigned n=0;n<64;++n){
        descriptor_input_barrier();build_sets(cb,stages,layout);bind_sets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout);
        if(g_sets.sets[0]!=previous_set)return false;
        if(g_sets.reused_buffer_sets!=(prepared_upload_lifetime_on()&&!descriptor_input_validation_on()))return false;
    }
    if(g_prepared_buffers.hits-previous_hits!=(prepared_upload_lifetime_on()?64u:0u)||g_prepared_buffers.mismatches)return false;
    if(prepared_upload_lifetime_on()&&descriptor_input_validation_on()&&g_prepared_buffers.checks-previous_checks!=64)return false;
    VkBufferCopy old_copy{original.offset,offset,256};p_vkCmdCopyBuffer(cb,original.buffer,output,1,&old_copy);
    shader.constants[3]^=0x9a;dedup_invalidate(shader.constants.data(),shader.constants.size());
    build_sets(cb,stages,layout);if(g_sets.reused_buffer_sets||g_sets.buffers.empty())return false;
    const auto changed=g_sets.buffers[0];bind_sets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout);
    if(changed.offset==original.offset||changed.range!=256)return false;
    VkBufferCopy new_copy{changed.offset,offset+256,256};p_vkCmdCopyBuffer(cb,changed.buffer,output,1,&new_copy);
    g_prepared_buffers.invalidate();t_replay_mark=saved_mark;
    log("PASS native prepared upload: lifetime %u, validation %u; same descriptor sets across 64 list boundaries, actual binds/updates retained, source update rebuilds original bytes",unsigned(prepared_upload_lifetime_on()),unsigned(descriptor_input_validation_on()));
    return true;
}
VkDescriptorBufferInfo uniform_range_fixture_of(VkCommandBuffer cb,const uint8_t* p,uint64_t size,uint64_t minimum){return uniform_buffer_of(cb,p,size,minimum,1,3);}
VkDescriptorBufferInfo storage_read_fixture_of(VkCommandBuffer cb,const uint8_t* p,uint64_t size,unsigned policy){
    ShaderInfo vertex,fragment;vertex.stage=ShaderStage::Vertex;fragment.stage=ShaderStage::Fragment;vertex.masks_known=fragment.masks_known=true;
    if(policy==1)fragment.written_storage=1; // another stage writes, not just the selected binding
    if(policy==2)fragment.masks_known=false;
    DescriptorBinding binding;binding.set=1;binding.binding=3;binding.count=1;binding.type=DescriptorType::StorageBuffer;binding.nvn.index=0;
    std::vector<const ShaderInfo*> shaders{&vertex,&fragment};return storage_buffer_of(cb,shaders,binding,p,size,policy==3);
}
uint64_t uniform_range_fixture_hits(){return g_uniform_range_hint_hits;}
uint64_t uniform_fixture_hits(){return g_uniform_hint_hits;}
bool alpha_support_fixture(){
    const float previous=g_alpha_ref;
    sets_begin_submit();
    g_alpha_ref=0;const auto* first=support_block(1280,720);
    g_alpha_ref=0.5f;const auto* second=support_block(1280,720);
    g_alpha_ref=0;const auto* again=support_block(1280,720);
    uint32_t a=0,b=0;
    if(first)std::memcpy(&a,&first->alpha_test[0],4);
    if(second)std::memcpy(&b,&second->alpha_test[0],4);
    g_alpha_ref=previous;
    return first&&second&&first!=second&&first==again&&a==0&&b==0x3f000000u;
}
#endif

void sets_log() {
    if((g_uniform_hint_hits||g_uniform_hint_misses)&&std::getenv("NX_RENDER_STATS"))log("nvn: uniform upload hints: %llu existing-slice hits, %llu original prepares; %zu bytes fixed",
        (unsigned long long)g_uniform_hint_hits,(unsigned long long)g_uniform_hint_misses,sizeof g_uniform_upload_hints);
    g_uniform_hint_hits=g_uniform_hint_misses=0;
    if(g_handle_hint_hits&&std::getenv("NX_RENDER_STATS"))log("nvn: texture binding hints: %llu existing-slot hits; %zu bytes fixed",
        (unsigned long long)g_handle_hint_hits,sizeof g_bound_handle_slots);
    g_handle_hint_hits=0;
    if (g_handle_hits + g_handle_misses + g_sets_skipped)
        log("nvn: texture handles: %llu from the submit's cache, %llu looked up; %llu empty descriptor sets skipped",
            (unsigned long long)g_handle_hits, (unsigned long long)g_handle_misses, (unsigned long long)g_sets_skipped);
    if (g_set_hits + g_set_misses)
        log("nvn: descriptor sets: %llu reused from the submit's cache, %llu made", (unsigned long long)g_set_hits,
            (unsigned long long)g_set_misses);
    if (g_desc_bind_hits + g_desc_bind_misses)
        log("nvn: descriptor bind cache: %llu skipped, %llu bound", (unsigned long long)g_desc_bind_hits,
            (unsigned long long)g_desc_bind_misses);
    g_desc_bind_hits = g_desc_bind_misses = 0;
    if ((g_tex_resolve_hits || g_tex_resolve_misses) && std::getenv("NX_RENDER_STATS"))
        log("nvn: tex resolve cache: %llu hits, %llu misses", (unsigned long long)g_tex_resolve_hits,
            (unsigned long long)g_tex_resolve_misses);
    g_tex_resolve_hits = g_tex_resolve_misses = 0;
    if (g_handle_uncached) log("nvn: texture handles: %llu new-key lookups used the uncached path at the fixed table limit",
        (unsigned long long)g_handle_uncached);
    g_handle_uncached = 0;
    g_handle_hits = g_handle_misses = g_sets_skipped = g_set_hits = g_set_misses = 0;
}

}  // namespace nx::nvn::replay

namespace nx::nvn {
void invalidate_resolved_textures() { ++replay::g_tex_resolve_epoch; }
void invalidate_resolved_texture(uint64_t texture) {
    if (!texture) return;
    for (uint32_t i = 0; i < replay::kHandleSlots; ++i) {
        const auto& k = replay::g_handle_keys[i];
        if (k.generation == replay::g_handle_generation && k.handle != UINT64_MAX && k.texture == texture)
            replay::g_handle_data[i].resolved_epoch = 0;
    }
}
void invalidate_resolved_texture_image(const GpuImage* img) {
    if (!img || !replay::g_resolved_slot_count) return;
    const uint32_t bit = replay::resolved_img_bit(img);
    if (!(replay::g_resolved_img_bloom[bit >> 6] & (1ull << (bit & 63)))) return;
    for (uint32_t idx = 0; idx < replay::g_resolved_slot_count; ++idx) {
        const uint32_t i = replay::g_resolved_slots[idx];
        const auto& k = replay::g_handle_keys[i];
        auto& d = replay::g_handle_data[i];
        if (k.generation == replay::g_handle_generation && k.handle != UINT64_MAX && d.resolved_image == img) {
            d.resolved_epoch = 0;
            d.resolved_image = nullptr;
            d.resolved_view = VK_NULL_HANDLE;
            d.resolved_ready = false;
        }
    }
}
}  // namespace nx::nvn
