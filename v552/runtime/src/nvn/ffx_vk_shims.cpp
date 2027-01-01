// Vulkan loader forwarding shims for AMD FidelityFX SDK (libffx_fsr31.a).
// Avoids any link-time dependency on vulkan-1.dll; resolves via the runtime's
// already-loaded PFN_vkGetInstanceProcAddr.
#include <vulkan/vulkan.h>
#include <FidelityFX/host/ffx_types.h>
#include <FidelityFX/host/backends/vk/ffx_vk.h>

namespace {

PFN_vkCreateBuffer                       s_vkCreateBuffer = nullptr;
PFN_vkEnumerateDeviceExtensionProperties s_vkEnumerateDeviceExtensionProperties = nullptr;
PFN_vkGetDeviceProcAddr                  s_vkGetDeviceProcAddr = nullptr;
PFN_vkGetPhysicalDeviceFeatures          s_vkGetPhysicalDeviceFeatures = nullptr;
PFN_vkGetPhysicalDeviceFeatures2         s_vkGetPhysicalDeviceFeatures2 = nullptr;
PFN_vkGetPhysicalDeviceMemoryProperties  s_vkGetPhysicalDeviceMemoryProperties = nullptr;
PFN_vkGetPhysicalDeviceProperties        s_vkGetPhysicalDeviceProperties = nullptr;
PFN_vkGetPhysicalDeviceProperties2       s_vkGetPhysicalDeviceProperties2 = nullptr;

}  // namespace

namespace nx::nvn {

void ffx_vk_shims_init(PFN_vkGetInstanceProcAddr gipa, VkInstance inst, VkDevice dev) {
    if (!gipa || !inst) return;
    s_vkGetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(
        gipa(inst, "vkGetDeviceProcAddr"));
    s_vkEnumerateDeviceExtensionProperties = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        gipa(inst, "vkEnumerateDeviceExtensionProperties"));
    s_vkGetPhysicalDeviceFeatures = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures>(
        gipa(inst, "vkGetPhysicalDeviceFeatures"));
    s_vkGetPhysicalDeviceFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        gipa(inst, "vkGetPhysicalDeviceFeatures2"));
    s_vkGetPhysicalDeviceMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
        gipa(inst, "vkGetPhysicalDeviceMemoryProperties"));
    s_vkGetPhysicalDeviceProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
        gipa(inst, "vkGetPhysicalDeviceProperties"));
    s_vkGetPhysicalDeviceProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
        gipa(inst, "vkGetPhysicalDeviceProperties2"));

    if (dev && s_vkGetDeviceProcAddr) {
        s_vkCreateBuffer = reinterpret_cast<PFN_vkCreateBuffer>(
            s_vkGetDeviceProcAddr(dev, "vkCreateBuffer"));
    }
    if (!s_vkCreateBuffer) {
        s_vkCreateBuffer = reinterpret_cast<PFN_vkCreateBuffer>(
            gipa(inst, "vkCreateBuffer"));
    }
}

}  // namespace nx::nvn

extern "C" {

VKAPI_ATTR VkResult VKAPI_CALL vkCreateBuffer(
    VkDevice device,
    const VkBufferCreateInfo* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkBuffer* pBuffer) {
    return s_vkCreateBuffer
               ? s_vkCreateBuffer(device, pCreateInfo, pAllocator, pBuffer)
               : VK_ERROR_INITIALIZATION_FAILED;
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateDeviceExtensionProperties(
    VkPhysicalDevice physicalDevice,
    const char* pLayerName,
    uint32_t* pPropertyCount,
    VkExtensionProperties* pProperties) {
    return s_vkEnumerateDeviceExtensionProperties
               ? s_vkEnumerateDeviceExtensionProperties(physicalDevice, pLayerName, pPropertyCount, pProperties)
               : VK_ERROR_INITIALIZATION_FAILED;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(
    VkDevice device,
    const char* pName) {
    return s_vkGetDeviceProcAddr
               ? s_vkGetDeviceProcAddr(device, pName)
               : nullptr;
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures(
    VkPhysicalDevice physicalDevice,
    VkPhysicalDeviceFeatures* pFeatures) {
    if (s_vkGetPhysicalDeviceFeatures)
        s_vkGetPhysicalDeviceFeatures(physicalDevice, pFeatures);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures2(
    VkPhysicalDevice physicalDevice,
    VkPhysicalDeviceFeatures2* pFeatures) {
    if (s_vkGetPhysicalDeviceFeatures2)
        s_vkGetPhysicalDeviceFeatures2(physicalDevice, pFeatures);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties(
    VkPhysicalDevice physicalDevice,
    VkPhysicalDeviceMemoryProperties* pMemoryProperties) {
    if (s_vkGetPhysicalDeviceMemoryProperties)
        s_vkGetPhysicalDeviceMemoryProperties(physicalDevice, pMemoryProperties);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties(
    VkPhysicalDevice physicalDevice,
    VkPhysicalDeviceProperties* pProperties) {
    if (s_vkGetPhysicalDeviceProperties)
        s_vkGetPhysicalDeviceProperties(physicalDevice, pProperties);
}

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties2(
    VkPhysicalDevice physicalDevice,
    VkPhysicalDeviceProperties2* pProperties) {
    if (s_vkGetPhysicalDeviceProperties2)
        s_vkGetPhysicalDeviceProperties2(physicalDevice, pProperties);
}

// Referenced by ffxGetInterfaceVK() for AMD's swapchain replacement path, which
// is unused here (we present via present_image_on_new_slot()).
FFX_API FfxErrorCode ffxSetFrameGenerationConfigToSwapchainVK(FfxFrameGenerationConfig const*) {
    return FFX_OK;
}

}  // extern "C"
