// [FAST6-EDS3] Private header for VK_EXT_extended_dynamic_state3 and
// VK_EXT_vertex_input_dynamic_state support inside fast6/src-o3/.
// ZERO edits to shared v552/runtime/src/nvn/.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

#include "nvn_pipeline_dynamic.h"

namespace nx::nvn {

struct PipelineKey;
struct ShaderInfo;

// Fine-grained dirty bits for skipping per-draw EDS3/DynVI rebuilds & memcmps on clean draws.
constexpr uint32_t EDS3_DIRTY_POLY  = 1u << 0;  // polygon mode, depth clamp
constexpr uint32_t EDS3_DIRTY_A2C   = 1u << 1;  // alpha-to-coverage
constexpr uint32_t EDS3_DIRTY_BLEND = 1u << 2;  // blend enable, blend equation, color mask, color_count / ufloat_colors
constexpr uint32_t EDS3_DIRTY_VI    = 1u << 3;  // vertex attributes, vertex streams, vertex shader key.vs
constexpr uint32_t EDS3_DIRTY_ALL   = 0xFu;

// Global dirty bitmask set by nvn_draw_state.cpp and cleared on emit in graphics_eds3_state().
extern uint32_t g_eds3_dirty_mask;

struct Fast6Eds3State {
    // Sub-features enabled (each requires GPU feature support AND non-null PFN AND env != "0").
    bool polygon_mode = false;
    bool depth_clamp_enable = false;
    bool alpha_to_coverage_enable = false;
    bool color_blend_enable = false;
    bool color_blend_equation = false;
    bool color_write_mask = false;
    bool vertex_input = false;

    // Function pointers resolved via vkGetDeviceProcAddr.
    PFN_vkCmdSetPolygonModeEXT cmd_set_polygon_mode = nullptr;
    PFN_vkCmdSetDepthClampEnableEXT cmd_set_depth_clamp_enable = nullptr;
    PFN_vkCmdSetAlphaToCoverageEnableEXT cmd_set_alpha_to_coverage_enable = nullptr;
    PFN_vkCmdSetColorBlendEnableEXT cmd_set_color_blend_enable = nullptr;
    PFN_vkCmdSetColorBlendEquationEXT cmd_set_color_blend_equation = nullptr;
    PFN_vkCmdSetColorWriteMaskEXT cmd_set_color_write_mask = nullptr;
    PFN_vkCmdSetVertexInputEXT cmd_set_vertex_input = nullptr;

    // Active dynamic state list passed to VkPipelineDynamicStateCreateInfo.
    // Always begins with the 16 states from pipeline_dynamic_states[] when
    // vk_dynamic_pipeline_state() is enabled.
    VkDynamicState dynamic_states[24]{};
    uint32_t dynamic_state_count = 0;

    bool any_eds3() const {
        return polygon_mode || depth_clamp_enable || alpha_to_coverage_enable ||
               color_blend_enable || color_blend_equation || color_write_mask;
    }
    bool any() const { return any_eds3() || vertex_input; }

    // Stable bitmask encoding which optional dynamic states are active (for GPL keys).
    uint32_t feature_bits() const {
        uint32_t bits = 0;
        if (polygon_mode) bits |= 1u << 0;
        if (depth_clamp_enable) bits |= 1u << 1;
        if (alpha_to_coverage_enable) bits |= 1u << 2;
        if (color_blend_enable) bits |= 1u << 3;
        if (color_blend_equation) bits |= 1u << 4;
        if (color_write_mask) bits |= 1u << 5;
        if (vertex_input) bits |= 1u << 6;
        return bits;
    }

    void reset() { *this = {}; }

    void rebuild_dynamic_state_list() {
        uint32_t n = 0;
        for (VkDynamicState s : pipeline_dynamic_states) dynamic_states[n++] = s;
        if (polygon_mode) dynamic_states[n++] = VK_DYNAMIC_STATE_POLYGON_MODE_EXT;
        if (depth_clamp_enable) dynamic_states[n++] = VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT;
        if (alpha_to_coverage_enable) dynamic_states[n++] = VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT;
        if (color_blend_enable) dynamic_states[n++] = VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT;
        if (color_blend_equation) dynamic_states[n++] = VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT;
        if (color_write_mask) dynamic_states[n++] = VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT;
        if (vertex_input) dynamic_states[n++] = VK_DYNAMIC_STATE_VERTEX_INPUT_EXT;
        dynamic_state_count = n;
    }
};

// Shared singleton owned by nvn_vk.cpp (initialized during init()).
Fast6Eds3State& fast6_eds3();

inline bool fast6_eds3_env_enabled(const char* name) {
    const char* e = std::getenv(name);
    // Default ON unless explicitly set to "0".
    return !(e && e[0] == '0' && e[1] == '\0');
}

inline bool fast6_eds3_want_eds3() { return fast6_eds3_env_enabled("NX_EDS3"); }
inline bool fast6_eds3_want_dyn_vi() { return fast6_eds3_env_enabled("NX_DYN_VERTEX_INPUT"); }

inline bool fast6_eds3_is_dynamic_state(const VkPipelineDynamicStateCreateInfo& dy, VkDynamicState target) {
    for (uint32_t i = 0; i < dy.dynamicStateCount; ++i) {
        if (dy.pDynamicStates[i] == target) return true;
    }
    return false;
}

// Per-command-buffer cached values so redundant vkCmdSet*EXT calls are skipped.
struct Fast6Eds3Bound {
    uint32_t dirty_mask = EDS3_DIRTY_ALL;
    const ShaderInfo* last_vs = nullptr;
    uint32_t last_color_count = 0;
    uint32_t last_ufloat_colors = 0;

    bool polygon_mode_valid = false;
    uint32_t polygon_mode = 0;

    bool depth_clamp_valid = false;
    VkBool32 depth_clamp = VK_FALSE;

    bool alpha_to_coverage_valid = false;
    VkBool32 alpha_to_coverage = VK_FALSE;

    bool blend_enable_valid = false;
    uint32_t blend_enable_count = 0;
    VkBool32 blend_enable[8]{};

    bool blend_eq_valid = false;
    uint32_t blend_eq_count = 0;
    VkColorBlendEquationEXT blend_eq[8]{};

    bool color_mask_valid = false;
    uint32_t color_mask_count = 0;
    VkColorComponentFlags color_mask[8]{};

    bool vertex_input_valid = false;
    uint32_t vi_bind_count = 0;
    uint32_t vi_attr_count = 0;
    VkVertexInputBindingDescription2EXT vi_binds[16]{};
    VkVertexInputAttributeDescription2EXT vi_attrs[16]{};
};

// Captured payload for parallel secondary-CB recording (nvn_parallel_replay.h).
struct Fast6Eds3Captured {
    uint32_t bits = 0;  // matches Fast6Eds3State::feature_bits()
    uint32_t polygon_mode = VK_POLYGON_MODE_FILL;
    VkBool32 depth_clamp = VK_FALSE;
    VkBool32 alpha_to_coverage = VK_FALSE;
    uint32_t color_count = 0;
    VkBool32 blend_enable[8]{};
    VkColorBlendEquationEXT blend_eq[8]{};
    VkColorComponentFlags color_mask[8]{};
    uint32_t vi_bind_count = 0;
    uint32_t vi_attr_count = 0;
    VkVertexInputBindingDescription2EXT vi_binds[16]{};
    VkVertexInputAttributeDescription2EXT vi_attrs[16]{};
};

// Emit dynamic state commands using a per-CB bound cache. Safe on worker threads
// because `eds3` is read-only after device init and `bound` is caller-local.
inline void fast6_eds3_emit(VkCommandBuffer cb, const Fast6Eds3State& eds3,
                            const Fast6Eds3Captured& cap, Fast6Eds3Bound& bound) {
    if ((cap.bits & (1u << 0)) && eds3.cmd_set_polygon_mode) {
        if (!bound.polygon_mode_valid || bound.polygon_mode != cap.polygon_mode) {
            eds3.cmd_set_polygon_mode(cb, VkPolygonMode(cap.polygon_mode));
            bound.polygon_mode = cap.polygon_mode;
            bound.polygon_mode_valid = true;
        }
    }
    if ((cap.bits & (1u << 1)) && eds3.cmd_set_depth_clamp_enable) {
        if (!bound.depth_clamp_valid || bound.depth_clamp != cap.depth_clamp) {
            eds3.cmd_set_depth_clamp_enable(cb, cap.depth_clamp);
            bound.depth_clamp = cap.depth_clamp;
            bound.depth_clamp_valid = true;
        }
    }
    if ((cap.bits & (1u << 2)) && eds3.cmd_set_alpha_to_coverage_enable) {
        if (!bound.alpha_to_coverage_valid || bound.alpha_to_coverage != cap.alpha_to_coverage) {
            eds3.cmd_set_alpha_to_coverage_enable(cb, cap.alpha_to_coverage);
            bound.alpha_to_coverage = cap.alpha_to_coverage;
            bound.alpha_to_coverage_valid = true;
        }
    }
    if (cap.color_count > 0) {
        if ((cap.bits & (1u << 3)) && eds3.cmd_set_color_blend_enable) {
            if (!bound.blend_enable_valid || bound.blend_enable_count != cap.color_count ||
                std::memcmp(bound.blend_enable, cap.blend_enable, cap.color_count * sizeof(VkBool32)) != 0) {
                eds3.cmd_set_color_blend_enable(cb, 0, cap.color_count, cap.blend_enable);
                bound.blend_enable_count = cap.color_count;
                std::memcpy(bound.blend_enable, cap.blend_enable, cap.color_count * sizeof(VkBool32));
                bound.blend_enable_valid = true;
            }
        }
        if ((cap.bits & (1u << 4)) && eds3.cmd_set_color_blend_equation) {
            if (!bound.blend_eq_valid || bound.blend_eq_count != cap.color_count ||
                std::memcmp(bound.blend_eq, cap.blend_eq, cap.color_count * sizeof(VkColorBlendEquationEXT)) != 0) {
                eds3.cmd_set_color_blend_equation(cb, 0, cap.color_count, cap.blend_eq);
                bound.blend_eq_count = cap.color_count;
                std::memcpy(bound.blend_eq, cap.blend_eq, cap.color_count * sizeof(VkColorBlendEquationEXT));
                bound.blend_eq_valid = true;
            }
        }
        if ((cap.bits & (1u << 5)) && eds3.cmd_set_color_write_mask) {
            if (!bound.color_mask_valid || bound.color_mask_count != cap.color_count ||
                std::memcmp(bound.color_mask, cap.color_mask, cap.color_count * sizeof(VkColorComponentFlags)) != 0) {
                eds3.cmd_set_color_write_mask(cb, 0, cap.color_count, cap.color_mask);
                bound.color_mask_count = cap.color_count;
                std::memcpy(bound.color_mask, cap.color_mask, cap.color_count * sizeof(VkColorComponentFlags));
                bound.color_mask_valid = true;
            }
        }
    }
    if ((cap.bits & (1u << 6)) && eds3.cmd_set_vertex_input) {
        const bool same = bound.vertex_input_valid &&
                          bound.vi_bind_count == cap.vi_bind_count &&
                          bound.vi_attr_count == cap.vi_attr_count &&
                          (cap.vi_bind_count == 0 ||
                           std::memcmp(bound.vi_binds, cap.vi_binds,
                                       cap.vi_bind_count * sizeof(VkVertexInputBindingDescription2EXT)) == 0) &&
                          (cap.vi_attr_count == 0 ||
                           std::memcmp(bound.vi_attrs, cap.vi_attrs,
                                       cap.vi_attr_count * sizeof(VkVertexInputAttributeDescription2EXT)) == 0);
        if (!same) {
            eds3.cmd_set_vertex_input(cb, cap.vi_bind_count, cap.vi_bind_count ? cap.vi_binds : nullptr,
                                      cap.vi_attr_count, cap.vi_attr_count ? cap.vi_attrs : nullptr);
            bound.vi_bind_count = cap.vi_bind_count;
            bound.vi_attr_count = cap.vi_attr_count;
            if (cap.vi_bind_count) {
                std::memcpy(bound.vi_binds, cap.vi_binds,
                            cap.vi_bind_count * sizeof(VkVertexInputBindingDescription2EXT));
            }
            if (cap.vi_attr_count) {
                std::memcpy(bound.vi_attrs, cap.vi_attrs,
                            cap.vi_attr_count * sizeof(VkVertexInputAttributeDescription2EXT));
            }
            bound.vertex_input_valid = true;
        }
    }
}

// Implemented in src-o3/nvn_pipeline.cpp.
void graphics_eds3_state(VkCommandBuffer cb, const PipelineKey& key, Fast6Eds3Bound& bound);
bool graphics_eds3_capture(const PipelineKey& key, Fast6Eds3Captured& out);

}  // namespace nx::nvn
