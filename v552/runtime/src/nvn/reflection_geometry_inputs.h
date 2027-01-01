#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <span>
namespace nx::nvn {
// Unproject the actual native vertex Position output into world-space AS input.
// Caller separately proves the original shader's symmetric perspective camera
// contract. This adapter does not infer it from a shader hash or varying name.
struct alignas(16) ReflectionGeometryInputParameters {
    uint32_t vertices=0,stride=0,position_slot=0,reserved=0;
    float view[3][4]{};
    float projection[4]{}; // projection X/Y scale, remaining entries must be zero
};
class ReflectionGeometryInputs {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    ReflectionGeometryInputs(VkDevice,PFN_vkGetDeviceProcAddr,std::span<const uint32_t> shader);
    ~ReflectionGeometryInputs();
    // Caller makes native vertex/TF output visible to compute, keeps all buffers
    // alive, and retires earlier dispatches before descriptor reuse/destruction.
    // Whole buffers only. Writes packed float3 positions and one status per vertex.
    // Invalid GPU values become degenerate zero positions, never NaNs in the AS.
    // Records compute -> AS-build/compute visibility. No allocation/waits/submits.
    bool record(VkCommandBuffer,const ReflectionGeometryInputParameters&,
                VkDescriptorBufferInfo native_outputs,VkDescriptorBufferInfo world_positions,VkDescriptorBufferInfo status);
};
}
