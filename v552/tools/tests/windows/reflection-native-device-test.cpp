#include "nvn/reflection_native_device.h"
#include <cassert>
#include <cstdio>
using namespace nx::nvn;
static unsigned queries=0,support=0;
static void VKAPI_CALL features(VkPhysicalDevice,VkPhysicalDeviceFeatures2* f){
    ++queries;auto* feedback=static_cast<VkPhysicalDeviceTransformFeedbackFeaturesEXT*>(f->pNext);auto* derivatives=static_cast<VkPhysicalDeviceComputeShaderDerivativesFeaturesNV*>(feedback->pNext);
    assert(feedback->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT&&derivatives->sType==VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_NV&&!derivatives->pNext);
    feedback->transformFeedback=bool(support&1);feedback->geometryStreams=VK_TRUE;derivatives->computeDerivativeGroupQuads=bool(support&2);derivatives->computeDerivativeGroupLinear=VK_TRUE;
}
int main(){
    std::vector<VkExtensionProperties> available;for(auto name:{VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME,VK_NV_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME}){VkExtensionProperties extension{};std::strcpy(extension.extensionName,name);available.push_back(extension);}
    unsigned cases=0;ReflectionNativeDeviceConfig config;
    for(bool request:{false,true})for(bool rays:{false,true})for(unsigned bits=0;bits<4;++bits){++cases;queries=0;support=bits;const bool enabled=request&&rays&&bits==3;assert(config.probe(request,rays,VK_NULL_HANDLE,available,features)==enabled);assert(queries==unsigned(request&&rays));
        std::vector<const char*> extensions;void* head=nullptr;void** tail=&head;config.append(extensions,tail);
        if(enabled){assert(extensions.size()==2);auto* feedback=static_cast<VkPhysicalDeviceTransformFeedbackFeaturesEXT*>(head);auto* derivatives=static_cast<VkPhysicalDeviceComputeShaderDerivativesFeaturesNV*>(feedback->pNext);assert(feedback->transformFeedback&&!feedback->geometryStreams&&derivatives->computeDerivativeGroupQuads&&!derivatives->computeDerivativeGroupLinear&&!derivatives->pNext&&tail==&derivatives->pNext);}
        else assert(!head&&extensions.empty()&&tail==&head);
    }
    for(unsigned n=0;n<available.size();++n){++cases;queries=0;auto partial=available;partial.erase(partial.begin()+n);assert(!config.probe(true,true,VK_NULL_HANDLE,partial,features)&&queries==0);}
    ++cases;assert(!config.probe(true,true,VK_NULL_HANDLE,available,nullptr));
    std::printf("PASS: %u native vertex/derivative device cases; default-off/unsupported fallback, re-probe and minimal enabled feature chain\n",cases);
}
