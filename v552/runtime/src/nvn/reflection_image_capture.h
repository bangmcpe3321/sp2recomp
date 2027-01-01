#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
namespace nx::nvn {
// Caller owns source images until the recording submission has retired.
struct ReflectionImageSource {
    VkImage image{};
    VkFormat format{};
    VkImageAspectFlags aspect{};
    VkImageLayout layout{};
    VkImageUsageFlags usage{};
    VkSampleCountFlagBits samples{};
    uint32_t width=0,height=0,depth=1,levels=1,layers=1;
};
struct ReflectionImagePlan {
    uint64_t bytes=0;
    std::vector<VkBufferImageCopy> copies;
};
// Pure planning: no Vulkan calls and no output mutation on rejection.
bool reflection_image_plan(const ReflectionImageSource&,ReflectionImagePlan&);
class ReflectionImageCapture {
    struct Impl;std::unique_ptr<Impl> impl;
public:
    static constexpr uint64_t allocation_limit=64ull<<20;
    static constexpr unsigned image_limit=32;
    ReflectionImageCapture(VkDevice,PFN_vkGetDeviceProcAddr,const VkPhysicalDeviceMemoryProperties&);
    ~ReflectionImageCapture();
    // Atomic prepare; rejects unsupported/oversized inputs before recording.
    bool prepare(std::span<const ReflectionImageSource>);
    bool record(VkCommandBuffer); // outside rendering; restores every source layout
    bool pending()const;
    // Only after the recording submission's full fence has retired.
    bool save_and_release(const std::string& directory);
    uint64_t allocated_bytes()const;
};
}
