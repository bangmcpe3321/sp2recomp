// Built-in AMD FidelityFX FSR 3.1 (Optical Flow + Frame Interpolation) 2x Frame Generator (NX_FRAME_GEN=1).
// Supports Phase 1 (HUDless), Phase 2 (Real Depth), and Phase 3 (Camera-Reprojected MVs + Hybrid FSR 3.1
// + Automatic OF-Only Fallback). Private to candidate-clean-rustendo-fast5/src-o3/. GPL-3.0-or-later.
// Uses AMD FidelityFX SDK v1.1.4 (MIT License).
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include <FidelityFX/host/ffx_opticalflow.h>
#include <FidelityFX/host/ffx_frameinterpolation.h>
#include <FidelityFX/host/backends/vk/ffx_vk.h>

#include "nvn_fg_camera_mv_spirv.inc"
#include "nvn_vk.h"
#include "platform.h"
#include "present_geometry.h"

namespace nx::nvn {

// Implemented in ffx_vk_shims.cpp; resolves the 8 Vulkan loader symbols referenced by libffx_fsr31.a.
void ffx_vk_shims_init(PFN_vkGetInstanceProcAddr gipa, VkInstance inst, VkDevice dev);

// Strict acyclic leaf mutex for VkQueue operations (vkQueueSubmit, vkQueuePresentKHR, vkQueueWaitIdle).
// CRITICAL: NEVER acquire gpu_lock() while holding vk_queue_mutex()!
std::mutex& vk_queue_mutex();

// Dedicated Async Present + FSR 3.1 FG Thread hooks (implemented in nvn_vk.cpp).
void fg_present_thread_drain();
void fg_present_thread_stop();

// Fast read-only flag checked at slot-free boundaries (protected by gpu_lock()).
inline bool g_fg_curr_pending = false;

bool frame_slot_active();
void fg_maybe_present_curr();

// Implemented in nvn_vk.cpp; callable from nvn_draw.cpp / nvn_pipeline.cpp without pulling FFX headers in.
void fg_forget_image(VkImage img);
bool fg_needs_scene_observe();
bool fg_needs_tonemap_probe();
void fg_draw_note_blend_on_target(VkImage target_img);
void fg_draw_observe_3d(VkImage hdr_img, int32_t hdr_fmt, uint32_t hdr_w, uint32_t hdr_h,
                        GpuImage* depth_gpu,
                        uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h,
                        const float* vp_c3, size_t vp_c3_floats);
bool fg_draw_is_tonemap_candidate(VkImage target_img, int32_t target_fmt,
                                  uint32_t target_w, uint32_t target_h,
                                  uint32_t vp_w, uint32_t vp_h,
                                  const VkImage* sampled_vks, size_t sampled_count);
bool fg_draw_before_tonemap(VkCommandBuffer cb, GpuImage* target_gpu, int32_t target_fmt,
                            uint32_t target_w, uint32_t target_h,
                            uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h,
                            const VkImage* sampled_vks, size_t sampled_count);
void fg_draw_after_tonemap(VkCommandBuffer cb, GpuImage* target_gpu,
                           uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h);
bool fg_draw_is_hudless_copy_candidate(VkImage target_img,
                                       uint32_t target_w, uint32_t target_h,
                                       uint32_t vp_w, uint32_t vp_h,
                                       const VkImage* sampled_vks, size_t sampled_count);
void fg_draw_maybe_copy_hudless(VkCommandBuffer cb, GpuImage* target_gpu,
                                uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h,
                                const VkImage* sampled_vks, size_t sampled_count);

namespace {

inline bool fg_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_FRAME_GEN");
        return e && e[0] == '1';
    }();
    return on;
}

inline bool fg_hybrid_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_FRAME_GEN_HYBRID");
        return !(e && e[0] == '0');
    }();
    return on;
}

inline bool fg_hudless_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_FRAME_GEN_HUDLESS");
        return !(e && e[0] == '0');
    }();
    return on;
}

inline bool fg_async_present_enabled() {
    static const bool on = [] {
        if (!fg_enabled()) return false;
        const char* e = std::getenv("NX_ASYNC_PRESENT");
        return !(e && e[0] == '0');
    }();
    return on;
}

inline uint64_t fg_clamp_dt(uint64_t dt_ns) {
    constexpr uint64_t kMinNs = 14'000'000ull;  // ~71 Hz
    constexpr uint64_t kMaxNs = 45'000'000ull;  // ~22 Hz
    return std::clamp(dt_ns, kMinNs, kMaxNs);
}

inline void fg_active_rect(const GpuImage& src, const int32_t* crop,
                           int32_t& cx, int32_t& cy, uint32_t& cw, uint32_t& ch) {
    if (crop && crop[2] >= 16 && crop[3] >= 16 && crop[0] >= 0 && crop[1] >= 0 &&
        crop[0] + crop[2] <= int32_t(src.width) && crop[1] + crop[3] <= int32_t(src.height)) {
        cx = crop[0];
        cy = crop[1];
        cw = uint32_t(crop[2]);
        ch = uint32_t(crop[3]);
    } else {
        cx = 0;
        cy = 0;
        cw = src.width;
        ch = src.height;
    }
}

inline VkFormat fg_ffx_to_vk_format(FfxSurfaceFormat fmt) {
    switch (fmt) {
        case FFX_SURFACE_FORMAT_R8G8B8A8_UNORM:     return VK_FORMAT_R8G8B8A8_UNORM;
        case FFX_SURFACE_FORMAT_R16G16_SINT:        return VK_FORMAT_R16G16_SINT;
        case FFX_SURFACE_FORMAT_R16G16_FLOAT:       return VK_FORMAT_R16G16_SFLOAT;
        case FFX_SURFACE_FORMAT_R32_UINT:           return VK_FORMAT_R32_UINT;
        case FFX_SURFACE_FORMAT_R32_FLOAT:          return VK_FORMAT_R32_SFLOAT;
        case FFX_SURFACE_FORMAT_R16_FLOAT:          return VK_FORMAT_R16_SFLOAT;
        case FFX_SURFACE_FORMAT_R8G8_UNORM:         return VK_FORMAT_R8G8_UNORM;
        case FFX_SURFACE_FORMAT_R16G16B16A16_FLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
        default:                                    return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

struct FgCameraMvPush {
    float currNdcToPrevClip[16];
    float depthCrop[4];
    uint32_t params[4];
};
static_assert(sizeof(FgCameraMvPush) == 96, "FgCameraMvPush must be 96 bytes");

struct FgDepthViewEntry {
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageView view = VK_NULL_HANDLE;
    uint64_t stamp = 0;
};

constexpr size_t kFgMvSetRing = 4;
constexpr size_t kFgDepthViewCacheSize = 8;

struct FgSceneSnapshot {
    bool depth_captured = false;
    bool mvs_valid = false;
    bool hudless_captured = false;
    bool has_camera = false;
    uint32_t obs_3d_count = 0;
    uint32_t tm_match_count = 0;
    float curr_view[12]{};
    float curr_eye[3]{};
    float curr_fwd[3]{};
    float znear = 0.1f;
    float zfar = 1000.0f;
    float fovy = 1.0f;
    uint64_t dt_ema_ns = 16'666'667ull;
};

struct FgSceneState {
    // Ping-pong slot (0/1) written by Replay Thread; Present Thread reads the previous slot.
    int capture_slot = 0;

    // Per-frame 3D scene capture state (cleared by fg_scene_reset_frame()).
    VkImage hdr_vk = VK_NULL_HANDLE;
    int32_t hdr_fmt = 0;
    uint32_t hdr_w = 0, hdr_h = 0;

    GpuImage* depth_gpu = nullptr;

    GpuImage* tonemap_gpu = nullptr;
    VkImage tonemap_vk = VK_NULL_HANDLE;
    bool tonemap_pending = false;

    uint32_t vp_x = 0, vp_y = 0, vp_w = 0, vp_h = 0;

    uint32_t obs_3d_count = 0;
    uint32_t tm_match_count = 0;

    bool has_camera = false;
    bool observe_locked = false;
    bool depth_captured = false;
    bool mvs_valid = false;
    bool hudless_captured = false;
    bool hudless_copy_done = false;

    float curr_view[12]{};   // row-major 3x4
    float curr_proj[16]{};   // row-major 4x4
    float curr_eye[3]{};
    float curr_fwd[3]{};
    float znear = 0.1f;
    float zfar = 1000.0f;
    float fovy = 1.0f;

    // Cross-frame camera history (preserved across fg_scene_reset_frame()).
    bool has_prev_camera = false;
    float prev_view[12]{};
    float prev_proj[16]{};
    float prev_eye[3]{};
    float prev_fwd[3]{};
    float prev_fovy = 1.0f;
    uint32_t prev_w = 0, prev_h = 0;
};

struct FrameGenState {
    bool init_tried = false;
    bool ready = false;
    bool failed = false;
    bool dispatch_error_logged = false;
    bool diag_first_active_logged = false;

    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkInstance instance = VK_NULL_HANDLE;
    void* gipa = nullptr;

    FfxInterface backend_iface{};
    std::vector<uint8_t> scratch;
    VkDeviceContext vk_dev_ctx{};
    FfxDevice ffx_device = nullptr;

    FfxOpticalflowContext of_ctx{};
    bool of_ready = false;
    FfxFrameInterpolationContext fi_ctx{};
    bool fi_ready = false;

    // Camera-MV compute pipeline (created in fg_init_static, destroyed in fg_shutdown).
    bool mv_pipe_ready = false;
    VkSampler mv_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout mv_dsl = VK_NULL_HANDLE;
    VkPipelineLayout mv_layout = VK_NULL_HANDLE;
    VkPipeline mv_pipeline = VK_NULL_HANDLE;
    VkDescriptorPool mv_pool = VK_NULL_HANDLE;
    VkDescriptorSet mv_sets[kFgMvSetRing]{};
    uint32_t mv_set_cursor = 0;

    // Small 8-slot depth image -> depth-aspect VkImageView cache.
    FgDepthViewEntry depth_views[kFgDepthViewCacheSize]{};
    uint64_t depth_view_stamp = 0;

    uint32_t width = 0, height = 0;

    // Active crop rectangle saved for seed/synthesis.
    int32_t crop_x = 0, crop_y = 0;
    uint32_t crop_w = 0, crop_h = 0;

    // Ping-pong active-size RGBA8 and interpolated midpoint output.
    GpuImage img[2]{};
    GpuImage mid_img{};

    // Shared AMD Optical Flow outputs (dimensions & formats from ffxOpticalflowGetSharedResourceDescriptions).
    GpuImage of_vector{};
    GpuImage of_scd{};
    FfxSurfaceFormat of_vector_fmt = FFX_SURFACE_FORMAT_R16G16_SINT;
    FfxSurfaceFormat of_scd_fmt = FFX_SURFACE_FORMAT_R32_UINT;

    // Phase 1/2/3 hybrid resources (double-buffered ping-pong for async Present Thread).
    GpuImage hudless_img[2]{};
    GpuImage scene_depth[2]{};
    GpuImage camera_mvs[2]{};
    GpuImage dilated_depth{};
    GpuImage dilated_mvs{};
    GpuImage reconstructed_prev_depth{};

    // Dummy cleared inputs for OF-only fallback.
    GpuImage dummy_depth{};
    GpuImage dummy_mvs{};
    GpuImage dummy_prev_depth{};
    bool dummies_cleared = false;

    // Cadence / pacing state (single GPU-lock thread, zero sleep()).
    int parity = 0;
    bool has_prev = false;
    bool prev_luma_valid = false;  // kept for compatibility with nvn_vk.cpp call sites
    bool curr_pending = false;
    uint64_t curr_due_ns = 0;
    uint64_t last_guest_ns = 0;
    uint64_t dt_ema_ns = 16'666'667ull;
    uint64_t frame_id = 0;
};

FrameGenState g_fg;
FgSceneState g_fg_scene;

inline void fg_scene_reset_frame() {
    g_fg_scene.hdr_vk = VK_NULL_HANDLE;
    g_fg_scene.hdr_fmt = 0;
    g_fg_scene.hdr_w = 0;
    g_fg_scene.hdr_h = 0;
    g_fg_scene.depth_gpu = nullptr;
    g_fg_scene.tonemap_gpu = nullptr;
    g_fg_scene.tonemap_vk = VK_NULL_HANDLE;
    g_fg_scene.tonemap_pending = false;
    g_fg_scene.vp_x = 0;
    g_fg_scene.vp_y = 0;
    g_fg_scene.vp_w = 0;
    g_fg_scene.vp_h = 0;
    g_fg_scene.obs_3d_count = 0;
    g_fg_scene.tm_match_count = 0;
    g_fg_scene.has_camera = false;
    g_fg_scene.observe_locked = false;
    g_fg_scene.depth_captured = false;
    g_fg_scene.mvs_valid = false;
    g_fg_scene.hudless_captured = false;
    g_fg_scene.hudless_copy_done = false;
}

inline void fg_commit_camera_and_reset_scene() {
    if (g_fg_scene.has_camera) {
        std::memcpy(g_fg_scene.prev_view, g_fg_scene.curr_view, sizeof(g_fg_scene.prev_view));
        std::memcpy(g_fg_scene.prev_proj, g_fg_scene.curr_proj, sizeof(g_fg_scene.prev_proj));
        std::memcpy(g_fg_scene.prev_eye, g_fg_scene.curr_eye, sizeof(g_fg_scene.prev_eye));
        std::memcpy(g_fg_scene.prev_fwd, g_fg_scene.curr_fwd, sizeof(g_fg_scene.prev_fwd));
        g_fg_scene.prev_fovy = g_fg_scene.fovy;
        g_fg_scene.prev_w = g_fg.width;
        g_fg_scene.prev_h = g_fg.height;
        g_fg_scene.has_prev_camera = true;
    } else {
        g_fg_scene.has_prev_camera = false;
    }
    fg_scene_reset_frame();
}

inline bool fg_validate_and_store_vp_c3(const float* f, size_t float_count) {
    if (!f || float_count < 44) return false;

    const float* v = f;       // rows 0..2: row-major 3x4 view matrix
    const float* p = f + 28;  // rows 7..10: row-major 4x4 projection matrix

    for (int i = 0; i < 12; ++i) {
        if (!std::isfinite(v[i])) return false;
    }
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(p[i])) return false;
    }

    // Check upper 3x3 of view matrix is orthonormal within tolerance.
    const float r0x = v[0], r0y = v[1], r0z = v[2];
    const float r1x = v[4], r1y = v[5], r1z = v[6];
    const float r2x = v[8], r2y = v[9], r2z = v[10];
    const float n0 = std::sqrt(r0x * r0x + r0y * r0y + r0z * r0z);
    const float n1 = std::sqrt(r1x * r1x + r1y * r1y + r1z * r1z);
    const float n2 = std::sqrt(r2x * r2x + r2y * r2y + r2z * r2z);
    if (std::fabs(n0 - 1.0f) > 0.02f || std::fabs(n1 - 1.0f) > 0.02f || std::fabs(n2 - 1.0f) > 0.02f)
        return false;
    const float d01 = std::fabs(r0x * r1x + r0y * r1y + r0z * r1z);
    const float d02 = std::fabs(r0x * r2x + r0y * r2y + r0z * r2z);
    const float d12 = std::fabs(r1x * r2x + r1y * r2y + r1z * r2z);
    if (d01 > 0.02f || d02 > 0.02f || d12 > 0.02f) return false;

    // Check perspective projection matrix shape.
    if (p[0] <= 0.05f || p[5] <= 0.05f) return false;
    if (std::fabs(p[14] + 1.0f) >= 1e-3f) return false;
    if (std::fabs(p[15]) >= 1e-4f) return false;
    const float off_diag = std::fabs(p[1]) + std::fabs(p[2]) + std::fabs(p[3]) +
                           std::fabs(p[4]) + std::fabs(p[6]) + std::fabs(p[7]);
    if (off_diag >= 1e-3f) return false;

    const float denom_n = p[10] - 1.0f;
    const float denom_f = p[10] + 1.0f;
    if (std::fabs(denom_n) < 1e-6f || std::fabs(denom_f) < 1e-6f) return false;
    const float znear = p[11] / denom_n;
    const float zfar = p[11] / denom_f;
    const float fovy = 2.0f * std::atan(1.0f / p[5]);
    if (!(znear > 1e-4f && zfar > znear && fovy > 0.05f && fovy < 3.0f)) return false;

    std::memcpy(g_fg_scene.curr_view, v, sizeof(g_fg_scene.curr_view));
    std::memcpy(g_fg_scene.curr_proj, p, sizeof(g_fg_scene.curr_proj));
    g_fg_scene.znear = znear;
    g_fg_scene.zfar = zfar;
    g_fg_scene.fovy = fovy;

    // eye = -R^T * t
    const float tx = v[3], ty = v[7], tz = v[11];
    g_fg_scene.curr_eye[0] = -(r0x * tx + r1x * ty + r2x * tz);
    g_fg_scene.curr_eye[1] = -(r0y * tx + r1y * ty + r2y * tz);
    g_fg_scene.curr_eye[2] = -(r0z * tx + r1z * ty + r2z * tz);
    // Forward direction in world space for right-handed camera is -row2.
    g_fg_scene.curr_fwd[0] = -r2x;
    g_fg_scene.curr_fwd[1] = -r2y;
    g_fg_scene.curr_fwd[2] = -r2z;
    g_fg_scene.has_camera = true;
    return true;
}

inline void fg_mat4_mul_row_major(const double a[4][4], const double b[4][4], double out[4][4]) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] +
                        a[r][2] * b[2][c] + a[r][3] * b[3][c];
        }
    }
}

inline bool fg_build_ndc_to_prev_clip(float out_col_major[16], uint32_t out_w, uint32_t out_h) {
    // Default identity on failure.
    std::memset(out_col_major, 0, sizeof(float) * 16);
    out_col_major[0] = out_col_major[5] = out_col_major[10] = out_col_major[15] = 1.0f;

    if (!g_fg_scene.has_camera || !g_fg_scene.has_prev_camera) return false;
    if (g_fg_scene.prev_w != out_w || g_fg_scene.prev_h != out_h) return false;

    const double dx = double(g_fg_scene.curr_eye[0]) - double(g_fg_scene.prev_eye[0]);
    const double dy = double(g_fg_scene.curr_eye[1]) - double(g_fg_scene.prev_eye[1]);
    const double dz = double(g_fg_scene.curr_eye[2]) - double(g_fg_scene.prev_eye[2]);
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > 500.0) return false;

    const double fwd_dot = double(g_fg_scene.curr_fwd[0]) * double(g_fg_scene.prev_fwd[0]) +
                           double(g_fg_scene.curr_fwd[1]) * double(g_fg_scene.prev_fwd[1]) +
                           double(g_fg_scene.curr_fwd[2]) * double(g_fg_scene.prev_fwd[2]);
    if (fwd_dot < 0.25) return false;
    if (std::fabs(double(g_fg_scene.fovy) - double(g_fg_scene.prev_fovy)) > 0.2) return false;

    const float* cv = g_fg_scene.curr_view;
    const float* cp = g_fg_scene.curr_proj;
    const float* pv = g_fg_scene.prev_view;
    const float* pp = g_fg_scene.prev_proj;

    // inv_view (4x4) from orthonormal curr_view: [R^T, -R^T * t; 0, 1]
    double inv_view[4][4] = {};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            inv_view[r][c] = double(cv[c * 4 + r]);
        }
        inv_view[r][3] = -(double(cv[0 * 4 + r]) * double(cv[3]) +
                           double(cv[1 * 4 + r]) * double(cv[7]) +
                           double(cv[2 * 4 + r]) * double(cv[11]));
    }
    inv_view[3][3] = 1.0;

    // Exact closed-form inverse of perspective curr_proj (row-major).
    const double p00 = double(cp[0]);
    const double p11 = double(cp[5]);
    const double p22 = double(cp[10]);
    const double p23 = double(cp[11]);
    if (std::fabs(p00) < 1e-8 || std::fabs(p11) < 1e-8 || std::fabs(p23) < 1e-8) return false;

    double inv_proj[4][4] = {};
    inv_proj[0][0] = 1.0 / p00;
    inv_proj[1][1] = 1.0 / p11;
    inv_proj[2][3] = -1.0;
    inv_proj[3][2] = 1.0 / p23;
    inv_proj[3][3] = p22 / p23;

    double prev_view_m[4][4] = {};
    double prev_proj_m[4][4] = {};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) prev_view_m[r][c] = double(pv[r * 4 + c]);
    prev_view_m[3][3] = 1.0;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) prev_proj_m[r][c] = double(pp[r * 4 + c]);

    double pv_x_iv[4][4]{}, pv_x_iv_x_ip[4][4]{}, m[4][4]{};
    fg_mat4_mul_row_major(prev_view_m, inv_view, pv_x_iv);
    fg_mat4_mul_row_major(pv_x_iv, inv_proj, pv_x_iv_x_ip);
    fg_mat4_mul_row_major(prev_proj_m, pv_x_iv_x_ip, m);

    // Transpose row-major M -> column-major for GLSL mat4 * vec4.
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            const float val = float(m[r][c]);
            if (!std::isfinite(val)) return false;
            out_col_major[c * 4 + r] = val;
        }
    }
    return true;
}

inline void fg_clear_depth_view_cache(VkDevice dev) {
    for (auto& e : g_fg.depth_views) {
        if (dev && e.view) vk::p_vkDestroyImageView(dev, e.view, nullptr);
        e = {};
    }
}

inline void fg_forget_image_cached(VkImage image) {
    if (!image) return;
    if (g_fg_scene.hdr_vk == image) {
        g_fg_scene.hdr_vk = VK_NULL_HANDLE;
    }
    if (g_fg_scene.depth_gpu && g_fg_scene.depth_gpu->image == image) {
        g_fg_scene.depth_gpu = nullptr;
    }
    if (g_fg_scene.tonemap_gpu && g_fg_scene.tonemap_gpu->image == image) {
        g_fg_scene.tonemap_gpu = nullptr;
    }
    if (g_fg_scene.tonemap_vk == image) {
        g_fg_scene.tonemap_vk = VK_NULL_HANDLE;
        g_fg_scene.tonemap_pending = false;
    }
    VkDevice dev = g_fg.device;
    for (auto& e : g_fg.depth_views) {
        if (e.image == image) {
            if (dev && e.view) vk::p_vkDestroyImageView(dev, e.view, nullptr);
            e = {};
        }
    }
}

inline VkImageView fg_get_or_create_depth_view(VkDevice dev, VkImage image, VkFormat format) {
    if (!dev || !image) return VK_NULL_HANDLE;
    size_t lru = 0;
    uint64_t lru_stamp = ~0ull;
    for (size_t i = 0; i < kFgDepthViewCacheSize; ++i) {
        auto& e = g_fg.depth_views[i];
        if (e.image == image && e.format == format && e.view) {
            e.stamp = ++g_fg.depth_view_stamp;
            return e.view;
        }
        if (!e.view) {
            lru = i;
            lru_stamp = 0;
            break;
        }
        if (e.stamp < lru_stamp) {
            lru_stamp = e.stamp;
            lru = i;
        }
    }

    auto& slot = g_fg.depth_views[lru];
    if (slot.view) {
        vk::p_vkDestroyImageView(dev, slot.view, nullptr);
        slot = {};
    }

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    if (vk::p_vkCreateImageView(dev, &vi, nullptr, &view) != VK_SUCCESS) return VK_NULL_HANDLE;
    slot.image = image;
    slot.format = format;
    slot.view = view;
    slot.stamp = ++g_fg.depth_view_stamp;
    return view;
}

inline void fg_destroy_mv_pipeline(VkDevice dev) {
    if (dev) {
        fg_clear_depth_view_cache(dev);
        if (g_fg.mv_pipeline) vk::p_vkDestroyPipeline(dev, g_fg.mv_pipeline, nullptr);
        if (g_fg.mv_layout) vk::p_vkDestroyPipelineLayout(dev, g_fg.mv_layout, nullptr);
        if (g_fg.mv_dsl) vk::p_vkDestroyDescriptorSetLayout(dev, g_fg.mv_dsl, nullptr);
        if (g_fg.mv_pool) vk::p_vkDestroyDescriptorPool(dev, g_fg.mv_pool, nullptr);
        if (g_fg.mv_sampler) vk::p_vkDestroySampler(dev, g_fg.mv_sampler, nullptr);
    }
    g_fg.mv_pipeline = VK_NULL_HANDLE;
    g_fg.mv_layout = VK_NULL_HANDLE;
    g_fg.mv_dsl = VK_NULL_HANDLE;
    g_fg.mv_pool = VK_NULL_HANDLE;
    g_fg.mv_sampler = VK_NULL_HANDLE;
    std::memset(g_fg.mv_sets, 0, sizeof(g_fg.mv_sets));
    g_fg.mv_set_cursor = 0;
    g_fg.mv_pipe_ready = false;
}

inline bool fg_init_mv_pipeline(VkDevice dev) {
    if (g_fg.mv_pipe_ready) return true;

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 0.0f;
    if (vk::p_vkCreateSampler(dev, &sci, nullptr, &g_fg.mv_sampler) != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    VkDescriptorSetLayoutBinding bindings[3]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 3;
    dslci.pBindings = bindings;
    if (vk::p_vkCreateDescriptorSetLayout(dev, &dslci, nullptr, &g_fg.mv_dsl) != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(FgCameraMvPush)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &g_fg.mv_dsl;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (vk::p_vkCreatePipelineLayout(dev, &plci, nullptr, &g_fg.mv_layout) != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smci.codeSize = sizeof(kFgCameraMvSpirv);
    smci.pCode = kFgCameraMvSpirv;
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vk::p_vkCreateShaderModule(dev, &smci, nullptr, &mod) != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = mod;
    cpci.stage.pName = "main";
    cpci.layout = g_fg.mv_layout;
    VkResult pr = vk::p_vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpci, nullptr, &g_fg.mv_pipeline);
    vk::p_vkDestroyShaderModule(dev, mod, nullptr);
    if (pr != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    VkDescriptorPoolSize sizes[2]{};
    sizes[0] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, uint32_t(kFgMvSetRing)};
    sizes[1] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, uint32_t(kFgMvSetRing * 2)};
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = uint32_t(kFgMvSetRing);
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = sizes;
    if (vk::p_vkCreateDescriptorPool(dev, &dpci, nullptr, &g_fg.mv_pool) != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    VkDescriptorSetLayout layouts[kFgMvSetRing];
    for (size_t i = 0; i < kFgMvSetRing; ++i) layouts[i] = g_fg.mv_dsl;
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = g_fg.mv_pool;
    dsai.descriptorSetCount = uint32_t(kFgMvSetRing);
    dsai.pSetLayouts = layouts;
    if (vk::p_vkAllocateDescriptorSets(dev, &dsai, g_fg.mv_sets) != VK_SUCCESS) {
        fg_destroy_mv_pipeline(dev);
        return false;
    }

    g_fg.mv_set_cursor = 0;
    g_fg.mv_pipe_ready = true;
    return true;
}

inline void fg_destroy_image(VkDevice dev, GpuImage& im) {
    if (im.view) {
        vk::p_vkDestroyImageView(dev, im.view, nullptr);
        im.view = VK_NULL_HANDLE;
    }
    if (im.image) {
        vk::p_vkDestroyImage(dev, im.image, nullptr);
        im.image = VK_NULL_HANDLE;
    }
    if (im.memory) {
        vk::p_vkFreeMemory(dev, im.memory, nullptr);
        im.memory = VK_NULL_HANDLE;
    }
    im.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    im.width = im.height = 0;
}

inline void fg_destroy_size_resources(VkDevice dev) {
    if (g_fg.fi_ready) {
        ffxFrameInterpolationContextDestroy(&g_fg.fi_ctx);
        g_fg.fi_ready = false;
    }
    if (g_fg.of_ready) {
        ffxOpticalflowContextDestroy(&g_fg.of_ctx);
        g_fg.of_ready = false;
    }
    for (int i = 0; i < 2; ++i) {
        fg_destroy_image(dev, g_fg.img[i]);
        fg_destroy_image(dev, g_fg.hudless_img[i]);
        fg_destroy_image(dev, g_fg.scene_depth[i]);
        fg_destroy_image(dev, g_fg.camera_mvs[i]);
    }
    fg_destroy_image(dev, g_fg.mid_img);
    fg_destroy_image(dev, g_fg.of_vector);
    fg_destroy_image(dev, g_fg.of_scd);
    fg_destroy_image(dev, g_fg.dilated_depth);
    fg_destroy_image(dev, g_fg.dilated_mvs);
    fg_destroy_image(dev, g_fg.reconstructed_prev_depth);
    fg_destroy_image(dev, g_fg.dummy_depth);
    fg_destroy_image(dev, g_fg.dummy_mvs);
    fg_destroy_image(dev, g_fg.dummy_prev_depth);
    g_fg.width = g_fg.height = 0;
    g_fg.dummies_cleared = false;
    g_fg.has_prev = false;
    g_fg.prev_luma_valid = false;
    g_fg.curr_pending = false;
    g_fg.frame_id = 0;
    g_fg_curr_pending = false;
    fg_scene_reset_frame();
    g_fg_scene.has_prev_camera = false;
}

inline void fg_shutdown(VkDevice dev) {
    fg_present_thread_stop();
    if (!g_fg.init_tried) return;
    if (dev) {
        vk::p_vkDeviceWaitIdle(dev);
        fg_destroy_size_resources(dev);
        fg_destroy_mv_pipeline(dev);
    }
    g_fg.scratch.clear();
    g_fg.scratch.shrink_to_fit();
    std::memset(&g_fg.backend_iface, 0, sizeof(g_fg.backend_iface));
    std::memset(&g_fg.vk_dev_ctx, 0, sizeof(g_fg.vk_dev_ctx));
    std::memset(&g_fg.of_ctx, 0, sizeof(g_fg.of_ctx));
    std::memset(&g_fg.fi_ctx, 0, sizeof(g_fg.fi_ctx));
    g_fg.init_tried = false;
    g_fg.ready = false;
    g_fg.failed = false;
    g_fg.dispatch_error_logged = false;
    g_fg.diag_first_active_logged = false;
    g_fg.device = VK_NULL_HANDLE;
    g_fg.physical = VK_NULL_HANDLE;
    g_fg.instance = VK_NULL_HANDLE;
    g_fg.gipa = nullptr;
    g_fg.ffx_device = nullptr;
    g_fg.of_ready = false;
    g_fg.fi_ready = false;
    g_fg.width = 0;
    g_fg.height = 0;
    g_fg.crop_x = 0;
    g_fg.crop_y = 0;
    g_fg.crop_w = 0;
    g_fg.crop_h = 0;
    g_fg.of_vector_fmt = FFX_SURFACE_FORMAT_R16G16_SINT;
    g_fg.of_scd_fmt = FFX_SURFACE_FORMAT_R32_UINT;
    g_fg.dummies_cleared = false;
    g_fg.parity = 0;
    g_fg.has_prev = false;
    g_fg.prev_luma_valid = false;
    g_fg.curr_pending = false;
    g_fg.curr_due_ns = 0;
    g_fg.last_guest_ns = 0;
    g_fg.dt_ema_ns = 16'666'667ull;
    g_fg.frame_id = 0;
    g_fg_curr_pending = false;
    g_fg_scene = {};
}

inline void fg_barrier(VkCommandBuffer cb, GpuImage& im, VkImageLayout new_layout,
                       VkPipelineStageFlags src_stage, VkAccessFlags src_access,
                       VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    if (im.layout == new_layout) return;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = im.layout;
    b.newLayout = new_layout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vk::p_vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = new_layout;
}

inline void fg_barrier_discard(VkCommandBuffer cb, GpuImage& im, VkImageLayout new_layout,
                               VkPipelineStageFlags src_stage, VkAccessFlags src_access,
                               VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = new_layout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vk::p_vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
    im.layout = new_layout;
}

inline void fg_barrier_raw(VkCommandBuffer cb, VkImage image, VkImageAspectFlags aspect,
                           VkImageLayout old_layout, VkImageLayout new_layout,
                           VkPipelineStageFlags src_stage, VkAccessFlags src_access,
                           VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    if (!image || old_layout == new_layout) return;
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = old_layout;
    b.newLayout = new_layout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
    vk::p_vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

inline bool fg_create_image(VkDevice dev, uint32_t w, uint32_t h, VkFormat fmt,
                            VkImageUsageFlags usage, GpuImage& out) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = {w, h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk::p_vkCreateImage(dev, &ci, nullptr, &out.image) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    vk::p_vkGetImageMemoryRequirements(dev, out.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vk::p_vkAllocateMemory(dev, &ai, nullptr, &out.memory) != VK_SUCCESS) {
        fg_destroy_image(dev, out);
        return false;
    }
    if (vk::p_vkBindImageMemory(dev, out.image, out.memory, 0) != VK_SUCCESS) {
        fg_destroy_image(dev, out);
        return false;
    }

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = out.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vk::p_vkCreateImageView(dev, &vi, nullptr, &out.view) != VK_SUCCESS) {
        fg_destroy_image(dev, out);
        return false;
    }

    out.format = fmt;
    out.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    out.width = w;
    out.height = h;
    out.levels = 1;
    out.layers = 1;
    out.depth = 1;
    out.view_type = VK_IMAGE_VIEW_TYPE_2D;
    out.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    out.storage = (usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0;
    out.mutable_format = false;
    out.bytes = req.size;
    return true;
}

inline FfxResource fg_make_ffx_resource(const GpuImage& im, FfxSurfaceFormat fmt,
                                        FfxResourceUsage usage, FfxResourceStates state,
                                        const wchar_t* name) {
    FfxResourceDescription desc{};
    desc.type = FFX_RESOURCE_TYPE_TEXTURE2D;
    desc.format = fmt;
    desc.width = im.width;
    desc.height = im.height;
    desc.depth = 1;
    desc.mipCount = 1;
    desc.flags = FFX_RESOURCE_FLAGS_NONE;
    desc.usage = usage;
    return ffxGetResourceVK(reinterpret_cast<void*>(im.image), desc, name, state);
}

inline bool fg_init_static(VkDevice dev, VkPhysicalDevice phys, VkInstance inst, void* gipa_ptr) {
    if (g_fg.init_tried) return g_fg.ready;
    g_fg.init_tried = true;

    if (!dev || !phys || !inst || !gipa_ptr) {
        log("nvn/fg: missing Vulkan handles for FidelityFX FSR 3.1 init");
        g_fg.failed = true;
        return false;
    }

    auto fn_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa_ptr);
    ffx_vk_shims_init(fn_gipa, inst, dev);

    g_fg.device = dev;
    g_fg.physical = phys;
    g_fg.instance = inst;
    g_fg.gipa = gipa_ptr;

    g_fg.vk_dev_ctx = {};
    g_fg.vk_dev_ctx.vkDevice = dev;
    g_fg.vk_dev_ctx.vkPhysicalDevice = phys;
    g_fg.vk_dev_ctx.vkDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        fn_gipa(inst, "vkGetDeviceProcAddr"));
    if (!g_fg.vk_dev_ctx.vkDeviceProcAddr) {
        log("nvn/fg: failed to resolve vkGetDeviceProcAddr");
        g_fg.failed = true;
        return false;
    }

    constexpr size_t kMaxContexts = FFX_OPTICALFLOW_CONTEXT_COUNT + FFX_FRAMEINTERPOLATION_CONTEXT_COUNT;
    const size_t scratch_bytes = ffxGetScratchMemorySizeVK(phys, kMaxContexts);
    if (scratch_bytes == 0) {
        log("nvn/fg: ffxGetScratchMemorySizeVK returned 0");
        g_fg.failed = true;
        return false;
    }
    g_fg.scratch.assign(scratch_bytes + 64, 0);
    void* scratch_aligned = reinterpret_cast<void*>(
        (reinterpret_cast<uintptr_t>(g_fg.scratch.data()) + 31) & ~uintptr_t(31));
    g_fg.ffx_device = ffxGetDeviceVK(&g_fg.vk_dev_ctx);

    FfxErrorCode rc = ffxGetInterfaceVK(&g_fg.backend_iface, g_fg.ffx_device,
                                        scratch_aligned, scratch_bytes, kMaxContexts);
    if (rc != FFX_OK) {
        log("nvn/fg: ffxGetInterfaceVK failed (err=%d)", int(rc));
        g_fg.failed = true;
        return false;
    }

    if (!fg_init_mv_pipeline(dev)) {
        log("nvn/fg: camera-MV compute pipeline init failed (hybrid MVs unavailable, OF-only fallback active)");
    }

    g_fg.ready = true;
    log("nvn/fg: AMD FidelityFX FSR 3.1 backend initialized (NX_FRAME_GEN=1, async_pres=%d, hybrid=%d, hudless=%d, mv_pipe=%d, scratch=%zu bytes)",
        int(fg_async_present_enabled()), int(fg_hybrid_enabled()), int(fg_hudless_enabled()), int(g_fg.mv_pipe_ready), scratch_bytes);
    return true;
}

inline bool fg_ensure_size(VkDevice dev, uint32_t w, uint32_t h) {
    if (!g_fg.ready) return false;
    if (g_fg.width == w && g_fg.height == h && g_fg.mid_img.image && g_fg.of_ready && g_fg.fi_ready)
        return true;
    if (w < 16 || h < 16) return false;

    if (async_gpu()) frame_wait_all();
    fg_present_thread_drain();
    vk::p_vkDeviceWaitIdle(dev);
    fg_destroy_size_resources(dev);

    // 1. Create AMD Optical Flow context for display resolution (w x h).
    FfxOpticalflowContextDescription of_desc{};
    of_desc.backendInterface = g_fg.backend_iface;
    of_desc.flags = 0;
    of_desc.resolution = {w, h};
    FfxErrorCode rc = ffxOpticalflowContextCreate(&g_fg.of_ctx, &of_desc);
    if (rc != FFX_OK) {
        log("nvn/fg: ffxOpticalflowContextCreate(%ux%u) failed (err=%d)", w, h, int(rc));
        g_fg.failed = true;
        g_fg.ready = false;
        return false;
    }
    g_fg.of_ready = true;

    // 2. Query exact shared Optical Flow resource descriptions (format & dimensions).
    FfxOpticalflowSharedResourceDescriptions of_shared{};
    rc = ffxOpticalflowGetSharedResourceDescriptions(&g_fg.of_ctx, &of_shared);
    if (rc != FFX_OK) {
        log("nvn/fg: ffxOpticalflowGetSharedResourceDescriptions failed (err=%d)", int(rc));
        fg_destroy_size_resources(dev);
        g_fg.failed = true;
        g_fg.ready = false;
        return false;
    }
    g_fg.of_vector_fmt = of_shared.opticalFlowVector.resourceDescription.format;
    g_fg.of_scd_fmt = of_shared.opticalFlowSCD.resourceDescription.format;

    // 3. Create AMD Frame Interpolation context (display-resolution MVs, standard-Z 0=near 1=far).
    FfxFrameInterpolationContextDescription fi_desc{};
    fi_desc.flags = FFX_FRAMEINTERPOLATION_ENABLE_DISPLAY_RESOLUTION_MOTION_VECTORS;
    fi_desc.maxRenderSize = {w, h};
    fi_desc.displaySize = {w, h};
    fi_desc.backBufferFormat = FFX_SURFACE_FORMAT_R8G8B8A8_UNORM;
    fi_desc.previousInterpolationSourceFormat = FFX_SURFACE_FORMAT_R8G8B8A8_UNORM;
    fi_desc.backendInterface = g_fg.backend_iface;
    rc = ffxFrameInterpolationContextCreate(&g_fg.fi_ctx, &fi_desc);
    if (rc != FFX_OK) {
        log("nvn/fg: ffxFrameInterpolationContextCreate(%ux%u) failed (err=%d)", w, h, int(rc));
        fg_destroy_size_resources(dev);
        g_fg.failed = true;
        g_fg.ready = false;
        return false;
    }
    g_fg.fi_ready = true;

    // 4. Allocate ping-pong color buffers, midpoint output, shared OF buffers, hybrid inputs, and OF-only dummies.
    const VkImageUsageFlags rgba_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    const VkImageUsageFlags hudless_usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                            VK_IMAGE_USAGE_STORAGE_BIT;
    const VkImageUsageFlags aux_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                        VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    const uint32_t ofv_w = of_shared.opticalFlowVector.resourceDescription.width;
    const uint32_t ofv_h = of_shared.opticalFlowVector.resourceDescription.height;
    const uint32_t scd_w = of_shared.opticalFlowSCD.resourceDescription.width;
    const uint32_t scd_h = of_shared.opticalFlowSCD.resourceDescription.height;

    bool ok = fg_create_image(dev, w, h, VK_FORMAT_R8G8B8A8_UNORM, rgba_usage, g_fg.img[0]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R8G8B8A8_UNORM, rgba_usage, g_fg.img[1]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R8G8B8A8_UNORM, rgba_usage, g_fg.mid_img) &&
              fg_create_image(dev, ofv_w, ofv_h, fg_ffx_to_vk_format(g_fg.of_vector_fmt), aux_usage, g_fg.of_vector) &&
              fg_create_image(dev, scd_w, scd_h, fg_ffx_to_vk_format(g_fg.of_scd_fmt), aux_usage, g_fg.of_scd) &&
              fg_create_image(dev, w, h, VK_FORMAT_R8G8B8A8_UNORM, hudless_usage, g_fg.hudless_img[0]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R8G8B8A8_UNORM, hudless_usage, g_fg.hudless_img[1]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R32_SFLOAT, aux_usage, g_fg.scene_depth[0]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R32_SFLOAT, aux_usage, g_fg.scene_depth[1]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R16G16_SFLOAT, aux_usage, g_fg.camera_mvs[0]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R16G16_SFLOAT, aux_usage, g_fg.camera_mvs[1]) &&
              fg_create_image(dev, w, h, VK_FORMAT_R32_SFLOAT, aux_usage, g_fg.dilated_depth) &&
              fg_create_image(dev, w, h, VK_FORMAT_R16G16_SFLOAT, aux_usage, g_fg.dilated_mvs) &&
              fg_create_image(dev, w, h, VK_FORMAT_R32_UINT, aux_usage, g_fg.reconstructed_prev_depth) &&
              fg_create_image(dev, w, h, VK_FORMAT_R32_SFLOAT, aux_usage, g_fg.dummy_depth) &&
              fg_create_image(dev, w, h, VK_FORMAT_R16G16_SFLOAT, aux_usage, g_fg.dummy_mvs) &&
              fg_create_image(dev, w, h, VK_FORMAT_R32_UINT, aux_usage, g_fg.dummy_prev_depth);
    if (!ok) {
        fg_destroy_size_resources(dev);
        log("nvn/fg: failed to allocate %ux%u FSR 3.1 frame-gen images", w, h);
        return false;
    }

    g_fg.width = w;
    g_fg.height = h;
    g_fg.parity = 0;
    g_fg.dummies_cleared = false;
    g_fg.frame_id = 0;
    g_fg.dispatch_error_logged = false;

    log("nvn/fg: FSR 3.1 initialized %ux%u (of_vector=%ux%u fmt=%d, of_scd=%ux%u fmt=%d, hybrid_resources=ok)",
        w, h, ofv_w, ofv_h, int(g_fg.of_vector_fmt), scd_w, scd_h, int(g_fg.of_scd_fmt));
    return true;
}

inline void fg_record_capture_depth_mvs(VkCommandBuffer cb, VkImage depth_vk, VkImageLayout depth_layout,
                                        VkFormat depth_fmt, uint32_t depth_w, uint32_t depth_h,
                                        uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h) {
    if (!g_fg.ready || !g_fg.mv_pipe_ready || !depth_vk || depth_w == 0 || depth_h == 0 ||
        vp_w < 16 || vp_h < 16)
        return;
    if (g_fg.width == 0 && !fg_ensure_size(g_fg.device, vp_w, vp_h)) return;
    const int cs = g_fg_scene.capture_slot & 1;
    GpuImage& sd = g_fg.scene_depth[cs];
    GpuImage& cm = g_fg.camera_mvs[cs];
    if (!sd.image || !cm.image) return;

    VkImageView depth_view = fg_get_or_create_depth_view(g_fg.device, depth_vk, depth_fmt);
    if (!depth_view) return;

    FgCameraMvPush push{};
    const bool has_prev_ok = fg_build_ndc_to_prev_clip(push.currNdcToPrevClip, g_fg.width, g_fg.height);
    push.depthCrop[0] = float(vp_x) / float(depth_w);
    push.depthCrop[1] = float(vp_y) / float(depth_h);
    push.depthCrop[2] = float(vp_w) / float(depth_w);
    push.depthCrop[3] = float(vp_h) / float(depth_h);
    push.params[0] = g_fg.width;
    push.params[1] = g_fg.height;
    push.params[2] = has_prev_ok ? 1u : 0u;
    push.params[3] = 0u;

    fg_barrier_raw(cb, depth_vk, VK_IMAGE_ASPECT_DEPTH_BIT,
                   depth_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   VK_ACCESS_SHADER_READ_BIT);
    fg_barrier_discard(cb, sd, VK_IMAGE_LAYOUT_GENERAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    fg_barrier_discard(cb, cm, VK_IMAGE_LAYOUT_GENERAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);

    VkDescriptorSet ds = g_fg.mv_sets[g_fg.mv_set_cursor];
    g_fg.mv_set_cursor = (g_fg.mv_set_cursor + 1) % uint32_t(kFgMvSetRing);

    VkDescriptorImageInfo di_depth{g_fg.mv_sampler, depth_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo di_out_d{VK_NULL_HANDLE, sd.view, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo di_out_mv{VK_NULL_HANDLE, cm.view, VK_IMAGE_LAYOUT_GENERAL};

    VkWriteDescriptorSet writes[3]{};
    writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 0, 0, 1,
                 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &di_depth, nullptr, nullptr};
    writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 1, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &di_out_d, nullptr, nullptr};
    writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 2, 0, 1,
                 VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &di_out_mv, nullptr, nullptr};
    vk::p_vkUpdateDescriptorSets(g_fg.device, 3, writes, 0, nullptr);

    vk::p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_fg.mv_pipeline);
    vk::p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_fg.mv_layout, 0, 1, &ds, 0, nullptr);
    vk::p_vkCmdPushConstants(cb, g_fg.mv_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vk::p_vkCmdDispatch(cb, (g_fg.width + 7) / 8, (g_fg.height + 7) / 8, 1);

    fg_barrier(cb, sd, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fg_barrier(cb, cm, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fg_barrier_raw(cb, depth_vk, VK_IMAGE_ASPECT_DEPTH_BIT,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depth_layout,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_SHADER_READ_BIT);

    g_fg_scene.depth_captured = true;
    g_fg_scene.mvs_valid = (g_fg_scene.has_camera && has_prev_ok);
}

inline void fg_record_capture_hudless(VkCommandBuffer cb, VkImage src_vk, VkImageLayout src_layout,
                                      uint32_t src_w, uint32_t src_h,
                                      uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h) {
    const int cs = g_fg_scene.capture_slot & 1;
    GpuImage& hl = g_fg.hudless_img[cs];
    if (!fg_hudless_enabled() || !g_fg.ready || !hl.image || !src_vk ||
        src_w == 0 || src_h == 0 || vp_w < 16 || vp_h < 16)
        return;

    const int32_t sx0 = std::clamp<int32_t>(int32_t(vp_x), 0, int32_t(src_w) - 1);
    const int32_t sy0 = std::clamp<int32_t>(int32_t(vp_y), 0, int32_t(src_h) - 1);
    const int32_t sx1 = std::clamp<int32_t>(int32_t(vp_x + vp_w), sx0 + 1, int32_t(src_w));
    const int32_t sy1 = std::clamp<int32_t>(int32_t(vp_y + vp_h), sy0 + 1, int32_t(src_h));

    fg_barrier_raw(cb, src_vk, VK_IMAGE_ASPECT_COLOR_BIT,
                   src_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    fg_barrier_discard(cb, hl, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {sx0, sy0, 0};
    blit.srcOffsets[1] = {sx1, sy1, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {int32_t(g_fg.width), int32_t(g_fg.height), 1};
    const VkFilter filter = (uint32_t(sx1 - sx0) == g_fg.width && uint32_t(sy1 - sy0) == g_fg.height)
                                ? VK_FILTER_NEAREST
                                : VK_FILTER_LINEAR;
    vk::p_vkCmdBlitImage(cb, src_vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         hl.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);

    fg_barrier_raw(cb, src_vk, VK_IMAGE_ASPECT_COLOR_BIT,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, src_layout,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                       VK_PIPELINE_STAGE_TRANSFER_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
    fg_barrier(cb, hl, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

    g_fg_scene.hudless_captured = true;
}

inline void fg_blit_src_to_img(VkCommandBuffer cb, GpuImage& src, GpuImage& dst,
                               int32_t cx, int32_t cy, uint32_t cw, uint32_t ch) {
    const VkImageLayout src_prev_layout = src.layout;
    transition(cb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    fg_barrier_discard(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                           VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {cx, cy, 0};
    blit.srcOffsets[1] = {cx + int32_t(cw), cy + int32_t(ch), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[1] = {int32_t(dst.width), int32_t(dst.height), 1};
    const VkFilter filter = (cw == dst.width && ch == dst.height) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    vk::p_vkCmdBlitImage(cb, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);
    if (src_prev_layout != VK_IMAGE_LAYOUT_UNDEFINED && src_prev_layout != src.layout) {
        transition(cb, src, src_prev_layout);
    }
}

inline void fg_clear_dummies_once(VkCommandBuffer cb) {
    if (g_fg.dummies_cleared) return;
    const VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    auto clear_f = [&](GpuImage& im, float v, VkImageLayout end_layout) {
        fg_barrier_discard(cb, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue cv{};
        cv.float32[0] = v;
        cv.float32[1] = v;
        cv.float32[2] = v;
        cv.float32[3] = v;
        vk::p_vkCmdClearColorImage(cb, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cv, 1, &rr);
        fg_barrier(cb, im, end_layout,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   (end_layout == VK_IMAGE_LAYOUT_GENERAL)
                       ? (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)
                       : VK_ACCESS_SHADER_READ_BIT);
    };
    auto clear_u = [&](GpuImage& im, uint32_t v, VkImageLayout end_layout) {
        fg_barrier_discard(cb, im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue cv{};
        cv.uint32[0] = v;
        cv.uint32[1] = v;
        cv.uint32[2] = v;
        cv.uint32[3] = v;
        vk::p_vkCmdClearColorImage(cb, im.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cv, 1, &rr);
        fg_barrier(cb, im, end_layout,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   (end_layout == VK_IMAGE_LAYOUT_GENERAL)
                       ? (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)
                       : VK_ACCESS_SHADER_READ_BIT);
    };

    clear_f(g_fg.dummy_depth, 0.5f, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    clear_f(g_fg.dummy_mvs, 0.0f, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    clear_u(g_fg.dummy_prev_depth, 0u, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    clear_f(g_fg.dilated_depth, 0.5f, VK_IMAGE_LAYOUT_GENERAL);
    clear_f(g_fg.dilated_mvs, 0.0f, VK_IMAGE_LAYOUT_GENERAL);
    clear_u(g_fg.reconstructed_prev_depth, 0u, VK_IMAGE_LAYOUT_GENERAL);
    clear_u(g_fg.of_vector, 0u, VK_IMAGE_LAYOUT_GENERAL);
    clear_u(g_fg.of_scd, 0u, VK_IMAGE_LAYOUT_GENERAL);

    g_fg.dummies_cleared = true;
}

inline bool fg_dispatch_fsr31(VkCommandBuffer cb, GpuImage& curr_im, bool reset, uint64_t frame_id,
                              int capture_slot = -1, const FgSceneSnapshot* scene_snap = nullptr) {
    FfxCommandList cmd_list = ffxGetCommandListVK(cb);
    const int cs = (capture_slot >= 0 ? capture_slot : g_fg_scene.capture_slot) & 1;
    GpuImage& hl_im = g_fg.hudless_img[cs];
    GpuImage& sd_im = g_fg.scene_depth[cs];
    GpuImage& cm_im = g_fg.camera_mvs[cs];

    const bool s_depth_captured   = scene_snap ? scene_snap->depth_captured   : g_fg_scene.depth_captured;
    const bool s_mvs_valid        = scene_snap ? scene_snap->mvs_valid        : g_fg_scene.mvs_valid;
    const bool s_hudless_captured = scene_snap ? scene_snap->hudless_captured : g_fg_scene.hudless_captured;
    const bool s_has_camera       = scene_snap ? scene_snap->has_camera       : g_fg_scene.has_camera;
    const uint32_t s_obs_3d_count = scene_snap ? scene_snap->obs_3d_count     : g_fg_scene.obs_3d_count;
    const uint32_t s_tm_match     = scene_snap ? scene_snap->tm_match_count   : g_fg_scene.tm_match_count;
    const float* s_curr_view      = scene_snap ? scene_snap->curr_view        : g_fg_scene.curr_view;
    const float* s_curr_eye       = scene_snap ? scene_snap->curr_eye         : g_fg_scene.curr_eye;
    const float* s_curr_fwd       = scene_snap ? scene_snap->curr_fwd         : g_fg_scene.curr_fwd;
    const float s_znear           = scene_snap ? scene_snap->znear            : g_fg_scene.znear;
    const float s_zfar            = scene_snap ? scene_snap->zfar             : g_fg_scene.zfar;
    const float s_fovy            = scene_snap ? scene_snap->fovy             : g_fg_scene.fovy;
    const uint64_t s_dt_ema_ns    = scene_snap ? scene_snap->dt_ema_ns        : g_fg.dt_ema_ns;

    const bool use_hybrid = fg_hybrid_enabled() && s_depth_captured && s_mvs_valid && !reset;
    const bool use_hudless = fg_hudless_enabled() && s_hudless_captured && hl_im.image;

    const bool active_now = use_hybrid || use_hudless;
    const bool log_first_active = active_now && !g_fg.diag_first_active_logged;
    if (frame_id < 3 || (frame_id % 300) == 0 || log_first_active) {
        if (log_first_active) g_fg.diag_first_active_logged = true;
        log("fg: frame=%llu mode=%s hudless=%d depth=%d mvs=%d obs=%u cam=%d tm=%d znear=%.3f zfar=%.1f fovy=%.3f",
            (unsigned long long)frame_id, use_hybrid ? "hybrid" : "of_only",
            int(use_hudless), int(s_depth_captured), int(s_mvs_valid),
            s_obs_3d_count, int(s_has_camera), int(s_tm_match),
            s_znear, s_zfar, s_fovy);
    }

    FfxResource res_color = fg_make_ffx_resource(
        curr_im, FFX_SURFACE_FORMAT_R8G8B8A8_UNORM,
        FFX_RESOURCE_USAGE_READ_ONLY, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_Color");
    FfxResource res_hudless = use_hudless
        ? fg_make_ffx_resource(hl_im, FFX_SURFACE_FORMAT_R8G8B8A8_UNORM,
                               FFX_RESOURCE_USAGE_READ_ONLY, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_HUDLess")
        : FfxResource{};
    FfxResource res_output = fg_make_ffx_resource(
        g_fg.mid_img, FFX_SURFACE_FORMAT_R8G8B8A8_UNORM,
        FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_UNORDERED_ACCESS, L"NX_FG_Output");
    FfxResource res_of_vec = fg_make_ffx_resource(
        g_fg.of_vector, g_fg.of_vector_fmt,
        FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_UNORDERED_ACCESS, L"NX_FG_OF_Vector");
    FfxResource res_of_scd = fg_make_ffx_resource(
        g_fg.of_scd, g_fg.of_scd_fmt,
        FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_UNORDERED_ACCESS, L"NX_FG_OF_SCD");

    FfxOpticalflowDispatchDescription of_desc{};
    of_desc.commandList = cmd_list;
    of_desc.color = res_color;
    of_desc.opticalFlowVector = res_of_vec;
    of_desc.opticalFlowSCD = res_of_scd;
    of_desc.reset = reset;
    of_desc.backbufferTransferFunction = FFX_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    of_desc.minMaxLuminance = {0.0f, 1.0f};

    FfxErrorCode rc_of = ffxOpticalflowContextDispatch(&g_fg.of_ctx, &of_desc);
    if (rc_of != FFX_OK) {
        if (!g_fg.dispatch_error_logged) {
            log("nvn/fg: ffxOpticalflowContextDispatch failed (err=%d, reset=%d)", int(rc_of), int(reset));
            g_fg.dispatch_error_logged = true;
        }
        return false;
    }

    FfxResource res_dil_depth{};
    FfxResource res_dil_mvs{};
    FfxResource res_prev_depth{};
    uint32_t fi_flags = 0;

    if (use_hybrid) {
        fg_barrier(cb, sd_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        fg_barrier(cb, cm_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        fg_barrier(cb, g_fg.dilated_depth, VK_IMAGE_LAYOUT_GENERAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        fg_barrier(cb, g_fg.dilated_mvs, VK_IMAGE_LAYOUT_GENERAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        fg_barrier(cb, g_fg.reconstructed_prev_depth, VK_IMAGE_LAYOUT_GENERAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

        FfxResource res_scene_d = fg_make_ffx_resource(
            sd_im, FFX_SURFACE_FORMAT_R32_FLOAT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_SceneDepth");
        FfxResource res_cam_mv = fg_make_ffx_resource(
            cm_im, FFX_SURFACE_FORMAT_R16G16_FLOAT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_CameraMVs");
        FfxResource res_prep_dd = fg_make_ffx_resource(
            g_fg.dilated_depth, FFX_SURFACE_FORMAT_R32_FLOAT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_UNORDERED_ACCESS, L"NX_FG_DilatedDepth");
        FfxResource res_prep_dmv = fg_make_ffx_resource(
            g_fg.dilated_mvs, FFX_SURFACE_FORMAT_R16G16_FLOAT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_UNORDERED_ACCESS, L"NX_FG_DilatedMVs");
        FfxResource res_prep_rpd = fg_make_ffx_resource(
            g_fg.reconstructed_prev_depth, FFX_SURFACE_FORMAT_R32_UINT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_UNORDERED_ACCESS, L"NX_FG_ReconPrevDepth");

        FfxFrameInterpolationPrepareDescription prep_desc{};
        prep_desc.flags = 0;
        prep_desc.commandList = cmd_list;
        prep_desc.renderSize = {g_fg.width, g_fg.height};
        prep_desc.jitterOffset = {0.0f, 0.0f};
        prep_desc.motionVectorScale = {float(g_fg.width), float(g_fg.height)};
        prep_desc.frameTimeDelta = float(s_dt_ema_ns) / 1.0e6f;
        prep_desc.cameraNear = s_znear;
        prep_desc.cameraFar = s_zfar;
        prep_desc.viewSpaceToMetersFactor = 1.0f;
        prep_desc.cameraFovAngleVertical = s_fovy;
        prep_desc.depth = res_scene_d;
        prep_desc.motionVectors = res_cam_mv;
        prep_desc.frameID = frame_id;
        prep_desc.dilatedDepth = res_prep_dd;
        prep_desc.dilatedMotionVectors = res_prep_dmv;
        prep_desc.reconstructedPrevDepth = res_prep_rpd;
        prep_desc.cameraPosition[0] = s_curr_eye[0];
        prep_desc.cameraPosition[1] = s_curr_eye[1];
        prep_desc.cameraPosition[2] = s_curr_eye[2];
        prep_desc.cameraRight[0] = s_curr_view[0];
        prep_desc.cameraRight[1] = s_curr_view[1];
        prep_desc.cameraRight[2] = s_curr_view[2];
        prep_desc.cameraUp[0] = s_curr_view[4];
        prep_desc.cameraUp[1] = s_curr_view[5];
        prep_desc.cameraUp[2] = s_curr_view[6];
        prep_desc.cameraForward[0] = s_curr_fwd[0];
        prep_desc.cameraForward[1] = s_curr_fwd[1];
        prep_desc.cameraForward[2] = s_curr_fwd[2];

        FfxErrorCode rc_prep = ffxFrameInterpolationPrepare(&g_fg.fi_ctx, &prep_desc);
        if (rc_prep != FFX_OK) {
            if (!g_fg.dispatch_error_logged) {
                log("nvn/fg: ffxFrameInterpolationPrepare failed (err=%d, falling back to OF-only)", int(rc_prep));
                g_fg.dispatch_error_logged = true;
            }
            fi_flags = FFX_FRAMEINTERPOLATION_DISPATCH_RESERVED_1;
            res_dil_depth = fg_make_ffx_resource(
                g_fg.dummy_depth, FFX_SURFACE_FORMAT_R32_FLOAT,
                FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DummyDepth");
            res_dil_mvs = fg_make_ffx_resource(
                g_fg.dummy_mvs, FFX_SURFACE_FORMAT_R16G16_FLOAT,
                FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DummyMVs");
            res_prev_depth = fg_make_ffx_resource(
                g_fg.dummy_prev_depth, FFX_SURFACE_FORMAT_R32_UINT,
                FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DummyPrevDepth");
        } else {
            sd_im.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            cm_im.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            g_fg.dilated_depth.layout = VK_IMAGE_LAYOUT_GENERAL;
            g_fg.dilated_mvs.layout = VK_IMAGE_LAYOUT_GENERAL;
            g_fg.reconstructed_prev_depth.layout = VK_IMAGE_LAYOUT_GENERAL;

            fg_barrier(cb, g_fg.dilated_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            fg_barrier(cb, g_fg.dilated_mvs, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
            fg_barrier(cb, g_fg.reconstructed_prev_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

            fi_flags = 0;
            res_dil_depth = fg_make_ffx_resource(
                g_fg.dilated_depth, FFX_SURFACE_FORMAT_R32_FLOAT,
                FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DilatedDepth");
            res_dil_mvs = fg_make_ffx_resource(
                g_fg.dilated_mvs, FFX_SURFACE_FORMAT_R16G16_FLOAT,
                FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DilatedMVs");
            res_prev_depth = fg_make_ffx_resource(
                g_fg.reconstructed_prev_depth, FFX_SURFACE_FORMAT_R32_UINT,
                FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_ReconPrevDepth");
        }
    } else {
        // OF-only fallback: no real depth/MVs for this frame.
        fi_flags = FFX_FRAMEINTERPOLATION_DISPATCH_RESERVED_1;
        res_dil_depth = fg_make_ffx_resource(
            g_fg.dummy_depth, FFX_SURFACE_FORMAT_R32_FLOAT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DummyDepth");
        res_dil_mvs = fg_make_ffx_resource(
            g_fg.dummy_mvs, FFX_SURFACE_FORMAT_R16G16_FLOAT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DummyMVs");
        res_prev_depth = fg_make_ffx_resource(
            g_fg.dummy_prev_depth, FFX_SURFACE_FORMAT_R32_UINT,
            FFX_RESOURCE_USAGE_UAV, FFX_RESOURCE_STATE_COMPUTE_READ, L"NX_FG_DummyPrevDepth");
    }

    FfxFrameInterpolationDispatchDescription fi_desc{};
    fi_desc.flags = fi_flags;
    fi_desc.commandList = cmd_list;
    fi_desc.displaySize = {g_fg.width, g_fg.height};
    fi_desc.renderSize = {g_fg.width, g_fg.height};
    fi_desc.currentBackBuffer = res_color;
    fi_desc.currentBackBuffer_HUDLess = res_hudless;
    fi_desc.output = res_output;
    fi_desc.interpolationRect = {0, 0, int32_t(g_fg.width), int32_t(g_fg.height)};
    fi_desc.opticalFlowVector = res_of_vec;
    fi_desc.opticalFlowSceneChangeDetection = res_of_scd;
    fi_desc.opticalFlowBufferSize = {g_fg.of_vector.width, g_fg.of_vector.height};
    fi_desc.opticalFlowScale = {1.0f / float(g_fg.width), 1.0f / float(g_fg.height)};
    fi_desc.opticalFlowBlockSize = 8;
    fi_desc.cameraNear = use_hybrid ? s_znear : 0.1f;
    fi_desc.cameraFar = use_hybrid ? s_zfar : 1000.0f;
    fi_desc.cameraFovAngleVertical = use_hybrid ? s_fovy : 1.0f;
    fi_desc.viewSpaceToMetersFactor = 1.0f;
    fi_desc.frameTimeDelta = float(s_dt_ema_ns) / 1.0e6f;
    fi_desc.reset = reset;
    fi_desc.backBufferTransferFunction = FFX_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    fi_desc.minMaxLuminance[0] = 0.0f;
    fi_desc.minMaxLuminance[1] = 1.0f;
    fi_desc.frameID = frame_id;
    fi_desc.dilatedDepth = res_dil_depth;
    fi_desc.dilatedMotionVectors = res_dil_mvs;
    fi_desc.reconstructedPrevDepth = res_prev_depth;
    fi_desc.distortionField = {};

    FfxErrorCode rc_fi = ffxFrameInterpolationDispatch(&g_fg.fi_ctx, &fi_desc);
    if (rc_fi != FFX_OK) {
        if (!g_fg.dispatch_error_logged) {
            log("nvn/fg: ffxFrameInterpolationDispatch failed (err=%d, reset=%d, flags=0x%x)",
                int(rc_fi), int(reset), fi_flags);
            g_fg.dispatch_error_logged = true;
        }
        return false;
    }

    // UnregisterResourcesVK restores every registered external resource back to its initialState.
    curr_im.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (use_hudless) hl_im.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    g_fg.mid_img.layout = VK_IMAGE_LAYOUT_GENERAL;
    g_fg.of_vector.layout = VK_IMAGE_LAYOUT_GENERAL;
    g_fg.of_scd.layout = VK_IMAGE_LAYOUT_GENERAL;
    if (fi_flags == 0) {
        g_fg.dilated_depth.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        g_fg.dilated_mvs.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        g_fg.reconstructed_prev_depth.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    } else {
        g_fg.dummy_depth.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        g_fg.dummy_mvs.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        g_fg.dummy_prev_depth.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    return true;
}

// Record Frame 0 / post-resize seed onto a caller-supplied command buffer from an active begin() slot.
// Seeds AMD Optical Flow's pyramid AND Frame Interpolation's previousInterpolationSource with reset=true.
inline void fg_record_seed_prev(VkCommandBuffer cb, GpuImage& src, int prev_idx,
                                int32_t cx, int32_t cy, uint32_t cw, uint32_t ch) {
    GpuImage& prev_im = g_fg.img[prev_idx];
    fg_blit_src_to_img(cb, src, prev_im, cx, cy, cw, ch);
    fg_clear_dummies_once(cb);

    fg_barrier(cb, prev_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fg_barrier_discard(cb, g_fg.mid_img, VK_IMAGE_LAYOUT_GENERAL,
                       VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

    g_fg.frame_id = 0;
    fg_dispatch_fsr31(cb, prev_im, /*reset=*/true, /*frame_id=*/0);
    fg_commit_camera_and_reset_scene();

    fg_barrier(cb, g_fg.mid_img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
}

// Record AMD FidelityFX FSR 3.1 Optical Flow + Frame Interpolation synthesis onto caller's command buffer.
// Leaves both img[curr_idx] and mid_img in SHADER_READ_ONLY_OPTIMAL and restores src's prior layout.
inline void fg_record_synthesize_mid(VkCommandBuffer cb, GpuImage& src, int curr_idx, int /*prev_idx*/,
                                     int32_t cx, int32_t cy, uint32_t cw, uint32_t ch) {
    GpuImage& curr_im = g_fg.img[curr_idx];

    // Ensure prior in-flight reads of overwritten FG targets finish before transfer/compute writes.
    VkMemoryBarrier mem_bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mem_bar.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    mem_bar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vk::p_vkCmdPipelineBarrier(cb,
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                               0, 1, &mem_bar, 0, nullptr, 0, nullptr);

    // 1. Crop-aware copy/blit guest src -> img[curr_idx] (NEAREST when 1:1).
    fg_blit_src_to_img(cb, src, curr_im, cx, cy, cw, ch);
    fg_clear_dummies_once(cb);

    // 2. Ensure declared FfxResourceStates layouts before dispatch.
    fg_barrier(cb, curr_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fg_barrier(cb, g_fg.mid_img, VK_IMAGE_LAYOUT_GENERAL,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    fg_barrier(cb, g_fg.of_vector, VK_IMAGE_LAYOUT_GENERAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    fg_barrier(cb, g_fg.of_scd, VK_IMAGE_LAYOUT_GENERAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    fg_barrier(cb, g_fg.dummy_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fg_barrier(cb, g_fg.dummy_mvs, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fg_barrier(cb, g_fg.dummy_prev_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

    // 3. Dispatch AMD FidelityFX FSR 3.1 Optical Flow + Frame Interpolation.
    const bool ok = fg_dispatch_fsr31(cb, curr_im, /*reset=*/false, ++g_fg.frame_id);
    fg_commit_camera_and_reset_scene();

    // 4. Transition mid_img (and fall back to curr_im copy if dispatch failed) for present_pass_record().
    if (!ok) {
        fg_barrier(cb, curr_im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        fg_barrier_discard(cb, g_fg.mid_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageCopy copy{};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.extent = {g_fg.width, g_fg.height, 1};
        vk::p_vkCmdCopyImage(cb, curr_im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             g_fg.mid_img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        fg_barrier(cb, curr_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
        fg_barrier(cb, g_fg.mid_img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
    } else {
        fg_barrier(cb, g_fg.mid_img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
    }
}

}  // namespace

}  // namespace nx::nvn
