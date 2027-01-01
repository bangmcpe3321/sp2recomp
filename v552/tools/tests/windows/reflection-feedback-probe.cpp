#include <vulkan/vulkan.h>
#include <cstdio>
#include <cstring>
#include <vector>
int main(){
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_3;app.pApplicationName="reflection vertex feature probe";VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ci.pApplicationInfo=&app;VkInstance instance{};if(vkCreateInstance(&ci,nullptr,&instance)!=VK_SUCCESS)return 1;
    uint32_t count=0;vkEnumeratePhysicalDevices(instance,&count,nullptr);std::vector<VkPhysicalDevice> devices(count);vkEnumeratePhysicalDevices(instance,&count,devices.data());
    for(auto device:devices){uint32_t n=0;vkEnumerateDeviceExtensionProperties(device,nullptr,&n,nullptr);std::vector<VkExtensionProperties> extensions(n);vkEnumerateDeviceExtensionProperties(device,nullptr,&n,extensions.data());bool found=false;for(auto& e:extensions)found|=!std::strcmp(e.extensionName,VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME);
        VkPhysicalDeviceTransformFeedbackFeaturesEXT features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT};VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};f.pNext=&features;vkGetPhysicalDeviceFeatures2(device,&f);VkPhysicalDeviceTransformFeedbackPropertiesEXT limits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT};VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};p.pNext=&limits;vkGetPhysicalDeviceProperties2(device,&p);
        std::printf("%s: extension=%u transformFeedback=%u geometryStreams=%u maxStride=%u maxStreamBytes=%u maxBufferBytes=%u\n",p.properties.deviceName,unsigned(found),features.transformFeedback,features.geometryStreams,limits.maxTransformFeedbackBufferDataStride,limits.maxTransformFeedbackStreamDataSize,limits.maxTransformFeedbackBufferDataSize);
    }vkDestroyInstance(instance,nullptr);return 0;
}
