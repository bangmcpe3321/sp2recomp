#pragma once
#include <vulkan/vulkan.h>
#include <cstring>
#include <vector>
namespace nx::nvn {
// Optional native material prerequisites. Separate from ray-query capability:
// hardware intersections do not imply native vertex capture or derivative quads.
class ReflectionNativeDeviceConfig {
    VkPhysicalDeviceTransformFeedbackFeaturesEXT feedback_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT};
    VkPhysicalDeviceComputeShaderDerivativesFeaturesNV derivatives_{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_NV};
    bool enabled_=false;const char* reason_="off";
public:
    ReflectionNativeDeviceConfig()=default;
    ReflectionNativeDeviceConfig(const ReflectionNativeDeviceConfig&)=delete;
    ReflectionNativeDeviceConfig& operator=(const ReflectionNativeDeviceConfig&)=delete;
    bool probe(bool requested,bool ray_queries,VkPhysicalDevice device,const std::vector<VkExtensionProperties>& available,PFN_vkGetPhysicalDeviceFeatures2 query){
        enabled_=false;reason_="off";feedback_={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT};derivatives_={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_NV};
        if(!requested)return false;
        if(!ray_queries){reason_="ray queries unavailable";return false;}
        for(auto name:{VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME,VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME}){
            bool found=false;for(const auto& extension:available)found|=!std::strcmp(extension.extensionName,name);
            if(!found){reason_="native vertex/derivative extension unavailable";return false;}
        }
        if(!query){reason_="native feature query unavailable";return false;}
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};features.pNext=&feedback_;feedback_.pNext=&derivatives_;query(device,&features);
        const bool supported=feedback_.transformFeedback&&derivatives_.computeDerivativeGroupQuads;
        feedback_={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT};derivatives_={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_NV};
        if(!supported){reason_="native vertex/derivative feature unavailable";return false;}
        feedback_.transformFeedback=VK_TRUE;derivatives_.computeDerivativeGroupQuads=VK_TRUE;feedback_.pNext=&derivatives_;
        enabled_=true;reason_="enabled: native capture/quad prerequisites only, not complete reflections";return true;
    }
    void append(std::vector<const char*>& extensions,void**& tail){
        if(!enabled_)return;
        extensions.push_back(VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME);extensions.push_back(VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME);
        *tail=&feedback_;tail=&derivatives_.pNext;
    }
    bool enabled()const{return enabled_;}const char* reason()const{return reason_;}
};
}
