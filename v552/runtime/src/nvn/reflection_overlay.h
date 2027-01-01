#pragma once
#include <vulkan/vulkan.h>
#include <memory>
#include <span>
#include <cstdint>
namespace nx::nvn {
struct ReflectionCamera;
// Owns one low-resolution linear-radiance/floor-height image and overlay pipeline.
// Borrowed target/depth views must survive submission. Caller retires ALL prior
// commands before record(), target replacement or destruction. No waits/submits.
class ReflectionOverlay {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    ReflectionOverlay(VkDevice,PFN_vkGetDeviceProcAddr,const VkPhysicalDeviceMemoryProperties&,
                      std::span<const uint32_t> vertex,std::span<const uint32_t> fragment,
                      VkFormat target_format,VkExtent2D layer_size);
    ~ReflectionOverlay();
    VkImage layer_image()const;VkImageView layer_view()const;VkSampler sampler()const;
    VkExtent2D layer_size()const;uint64_t allocated_bytes()const;
    uint64_t passing_samples()const; // after fence retirement; UINT64_MAX if unavailable
    void record(VkCommandBuffer,VkImageView target,VkImageView depth,VkImageLayout depth_layout,
                VkExtent2D target_size,const ReflectionCamera&,float strength,float depth_tolerance);
};
}
