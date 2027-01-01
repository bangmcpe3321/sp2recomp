#pragma once
#include <vulkan/vulkan.h>
#include <cstring>
#include <vector>

namespace nx::nvn {
// Self-contained optional feature chain. It never enables ray tracing implicitly.
// Vulkan 1.3 supplies the core 1.2 dependencies (SPIR-V 1.4, descriptor indexing,
// shader float controls and buffer device address); the three extensions below
// remain explicit. Only the three required feature bits are enabled.
class RayQueryDeviceConfig {
    VkPhysicalDeviceBufferDeviceAddressFeatures addresses_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structures_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR queries_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    bool enabled_ = false;
    const char* reason_ = "off";
public:
    RayQueryDeviceConfig() = default;
    RayQueryDeviceConfig(const RayQueryDeviceConfig&) = delete;
    RayQueryDeviceConfig& operator=(const RayQueryDeviceConfig&) = delete;
    bool probe(bool requested, VkPhysicalDevice device, const std::vector<VkExtensionProperties>& available,
               PFN_vkGetPhysicalDeviceFeatures2 get_features) {
        enabled_ = false; reason_ = "off";
        if (!requested) return false;
        for (auto name : {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                          VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME}) {
            bool found = false;
            for (const auto& item : available) if (!std::strcmp(item.extensionName, name)) { found = true; break; }
            if (!found) { reason_ = "required device extension unavailable"; return false; }
        }
        if (!get_features) { reason_ = "feature query unavailable"; return false; }
        addresses_ = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
        structures_ = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
        queries_ = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features.pNext = &addresses_; addresses_.pNext = &structures_; structures_.pNext = &queries_;
        get_features(device, &features);
        const bool supported = addresses_.bufferDeviceAddress && structures_.accelerationStructure && queries_.rayQuery;
        // Discard optional feature bits filled by the query, including capture
        // replay and indirect builds, so unsupported use cannot creep in later.
        addresses_ = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
        structures_ = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
        queries_ = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
        if (!supported) { reason_ = "required ray-query feature unavailable"; return false; }
        addresses_.bufferDeviceAddress = structures_.accelerationStructure = queries_.rayQuery = VK_TRUE;
        addresses_.pNext = &structures_; structures_.pNext = &queries_;
        enabled_ = true; reason_ = "enabled; experimental live floors require NX_RT_REFLECTIONS=1";
        return true;
    }
    void append(std::vector<const char*>& extensions, void**& tail) {
        if (!enabled_) return;
        extensions.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        extensions.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
        extensions.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        *tail = &addresses_; tail = &queries_.pNext;
    }
    bool enabled() const { return enabled_; }
    const char* reason() const { return reason_; }
};
} // namespace nx::nvn
