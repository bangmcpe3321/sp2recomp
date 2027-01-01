#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
namespace nx::nvn {
struct ReflectionVertexCaptureDraw {
    uint32_t indices=0,instances=1,first_index=0,first_instance=0;
    int32_t vertex_offset=0;
};
// Native GPU attribute fetch and original vertex execution, no raster output.
// The module is the admitted feedback variant with entry "main". Caller supplies
// enabled (not merely advertised) EXT_transform_feedback and probed limits.
// Module/input arrays are consumed during construction; layout remains borrowed.
class ReflectionVertexCapture {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    ReflectionVertexCapture(VkDevice,PFN_vkGetDeviceProcAddr,VkShaderModule,VkPipelineLayout,
        const VkPipelineVertexInputStateCreateInfo&,const VkPhysicalDeviceTransformFeedbackPropertiesEXT&,
        uint32_t output_stride_bytes,bool feature_enabled);
    ~ReflectionVertexCapture();
    // Outside every render pass. Caller binds the original compatible descriptor,
    // vertex and index buffers and proves their draw ranges. All borrowed native
    // resources and this pipeline survive until the final submission fence.
    // Whole output buffer, TF_BUFFER and STORAGE_BUFFER usage, at most 64 MiB.
    // Records TF-write -> compute-read visibility. Caller restores graphics state.
    // No allocation, host readback, submission or wait while recording.
    bool record(VkCommandBuffer,VkDescriptorBufferInfo output,const ReflectionVertexCaptureDraw&);
};
}
