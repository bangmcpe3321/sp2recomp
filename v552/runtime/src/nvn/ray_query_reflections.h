#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace nx::nvn {
struct RayQueryVertex { float x, y, z; };
// Incoming direction points FROM camera TO surface. All values are world space.
// position.w is maximum ray distance. normal.w and incoming.w are unused.
struct alignas(16) ReflectionSample { float position[4], normal[4], incoming[4]; };
struct alignas(16) ReflectionHit {
    uint32_t hit, primitive, instance, reserved;
    float distance, barycentric_x, barycentric_y, unused;
};
struct alignas(16) ReflectionCamera {
    float eye_distance[4];
    float view[3][4];
    float projection[4][4];
    float crop[4];
    float controls[4];
};
// Bounded opaque-triangle reflection backend, not a game scene extractor.
// The caller owns command recording/submission and MUST wait for its completion
// fence before read_hits(), another record_reflections(), or destruction. This
// backend never waits for the GPU, submits commands or borrows guest pointers.
// Geometry may be replaced within reserved capacity only after fence retirement.
// Alpha-cutout/skinned geometry needs a separate adapter.
class RayQueryReflections {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    static constexpr uint64_t memory_limit = 64ull << 20;
    static constexpr uint32_t max_triangles = 65536, max_samples = 65536;
    static constexpr uint32_t max_color_pixels = 640*360; // color/layer dispatches use no per-pixel sample SSBO
    RayQueryReflections(VkDevice device, PFN_vkGetDeviceProcAddr get_proc,
                        const VkPhysicalDeviceMemoryProperties& memory,
                        const VkPhysicalDeviceAccelerationStructurePropertiesKHR& limits,
                        std::span<const uint32_t> shader,
                        std::span<const RayQueryVertex> vertices,
                        std::span<const uint32_t> indices,
                        std::span<const uint32_t> color_shader = {}, uint32_t reserved_triangles = 0);
    ~RayQueryReflections();
    RayQueryReflections(const RayQueryReflections&) = delete;
    RayQueryReflections& operator=(const RayQueryReflections&) = delete;
    void record_build(VkCommandBuffer command);
    // Caller has retired ALL previous uses, including AS builds and shaders.
    // Validation happens before mapped storage changes. No reallocation occurs.
    void replace_geometry(std::span<const RayQueryVertex>,std::span<const uint32_t>);
    void record_reflections(VkCommandBuffer command, std::span<const ReflectionSample> samples, float epsilon = 0.001f);
    // Geometry/camera diagnostic: position is ray origin, incoming is camera ray,
    // and normal is unused. reserved is primary primitive+1 (0 for miss), unused
    // is primary hit distance. This does not provide material shading.
    void record_primary_reflections(VkCommandBuffer command, std::span<const ReflectionSample> rays, float epsilon = 0.001f);
    // Optional experimental screen-color shading. Source is a separate sampled
    // R8G8B8A8_UNORM image holding encoded sRGB; output is R8G8B8A8_UNORM storage.
    // Crop uses whole pixels; source/output dimensions are at most 16,384 each.
    // Caller owns both images, their transitions and fence lifetime. At most
    // max_color_pixels output pixels. Does not infer game material or HUD semantics.
    void record_color_reflections(VkCommandBuffer command,const ReflectionCamera& camera,
                                  VkImageView source,VkSampler sampler,VkImageLayout source_layout,
                                  VkExtent2D source_size,VkImageView output,VkExtent2D output_size);
    // SP2_REFLECTION_LAYER shader variant: linear sampled source, rgba32f
    // radiance/floor-height output, and a matching full-resolution D32 sampler.
    void record_reflection_layer(VkCommandBuffer,const ReflectionCamera&,VkImageView source,VkSampler,
                                 VkImageLayout source_layout,VkExtent2D source_size,VkImageView output,VkExtent2D output_size,
                                 VkImageView raster_depth,VkImageLayout depth_layout);
    std::vector<ReflectionHit> read_hits() const;
    // Borrowed GPU hit range for a subsequent compute consumer. Valid after
    // recording a trace; caller must add shader-write -> shader-read visibility
    // and keep this scene alive until every consumer's fence has retired.
    VkDescriptorBufferInfo hit_buffer() const;
    // Borrowed writable packed-float3 AS vertex allocation. After fence
    // retirement a compute producer may replace every referenced position.
    // Caller proves finite bounded coordinates and shader-write -> AS-build/
    // compute-read visibility before record_build(). Indices/counts stay owned.
    // Borrowing starts a geometry replacement: record_build is required again
    // before tracing. Primitive topology and reserved counts do not change.
    VkDescriptorBufferInfo begin_gpu_geometry();
    std::vector<RayQueryVertex> read_vertices()const; // diagnostic, after full fence only
    uint64_t allocated_bytes() const;
};
} // namespace nx::nvn
