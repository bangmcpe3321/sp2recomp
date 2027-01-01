#pragma once
#include "vk_gen.h"

namespace nx::nvn {
// Owned by the draw's Bound cache; command-buffer/foreign-state resets clear it.
struct PipelineDynamicState {
    bool valid = false;
    uint32_t values[16]{};
};

// Vulkan 1.3 promotes these commands without optional extended-state features.
// Keep the whole group static unless every command is available before drawing.
struct PipelineDynamicCommands {
    PFN_vkCmdSetCullMode cull{};
    PFN_vkCmdSetFrontFace front{};
    PFN_vkCmdSetDepthTestEnable depth_test{};
    PFN_vkCmdSetDepthWriteEnable depth_write{};
    PFN_vkCmdSetDepthCompareOp depth_compare{};
    PFN_vkCmdSetDepthBoundsTestEnable depth_bounds{};
    PFN_vkCmdSetStencilTestEnable stencil_test{};
    PFN_vkCmdSetStencilOp stencil_op{};
    PFN_vkCmdSetDepthBiasEnable depth_bias{};

    bool load(VkDevice device, PFN_vkGetDeviceProcAddr get, uint32_t api, bool requested) {
        *this = {};
        if (!requested || api < VK_API_VERSION_1_3 || !get) return false;
#define NX_DYNAMIC_LOAD(field, name) field = reinterpret_cast<PFN_##name>(get(device, #name))
        NX_DYNAMIC_LOAD(cull, vkCmdSetCullMode);
        NX_DYNAMIC_LOAD(front, vkCmdSetFrontFace);
        NX_DYNAMIC_LOAD(depth_test, vkCmdSetDepthTestEnable);
        NX_DYNAMIC_LOAD(depth_write, vkCmdSetDepthWriteEnable);
        NX_DYNAMIC_LOAD(depth_compare, vkCmdSetDepthCompareOp);
        NX_DYNAMIC_LOAD(depth_bounds, vkCmdSetDepthBoundsTestEnable);
        NX_DYNAMIC_LOAD(stencil_test, vkCmdSetStencilTestEnable);
        NX_DYNAMIC_LOAD(stencil_op, vkCmdSetStencilOp);
        NX_DYNAMIC_LOAD(depth_bias, vkCmdSetDepthBiasEnable);
#undef NX_DYNAMIC_LOAD
        if (cull && front && depth_test && depth_write && depth_compare && depth_bounds &&
            stencil_test && stencil_op && depth_bias) return true;
        *this = {};
        return false;
    }
};

inline constexpr VkDynamicState pipeline_dynamic_states[] = {
    VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
    VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
    VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_DEPTH_BIAS,
    VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
    VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE,
    VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,
    VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE};
}
