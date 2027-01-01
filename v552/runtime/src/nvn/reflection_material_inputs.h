#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <span>
namespace nx::nvn {
struct ReflectionMaterialInputParameters {
    uint32_t samples=0,stride=0,triangles=0,fragcoord_slot=UINT32_MAX,derivative_quads=0;
};
// GPU hit -> material-input assembly. No allocations of image/buffer memory,
// submissions, waits or guest-pointer retention. The caller owns every buffer
// and must retire previous uses before re-recording or destroying this object.
// Inputs are triangle-major, vertex-major, then vec4 material-input slot. The
// FragCoord slot stores original clip W per vertex; its output XYZ is supplied
// separately by the caller in the destination buffer. Unsupported hit quads
// receive status=0 and zero inputs. They MUST NOT be shaded as valid materials.
// Live material binning/helper-lane handling is not provided by this component.
class ReflectionMaterialInputs {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    ReflectionMaterialInputs(VkDevice,PFN_vkGetDeviceProcAddr,std::span<const uint32_t> shader);
    ~ReflectionMaterialInputs();
    ReflectionMaterialInputs(const ReflectionMaterialInputs&)=delete;
    ReflectionMaterialInputs& operator=(const ReflectionMaterialInputs&)=delete;
    bool record(VkCommandBuffer,const ReflectionMaterialInputParameters&,
                VkDescriptorBufferInfo hits,VkDescriptorBufferInfo vertices,
                VkDescriptorBufferInfo destination,VkDescriptorBufferInfo status);
};
}
