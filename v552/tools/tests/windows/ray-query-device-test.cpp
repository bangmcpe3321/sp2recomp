#include "nvn/ray_query_device.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using nx::nvn::RayQueryDeviceConfig;
static unsigned queries = 0, support = 7;
static void VKAPI_CALL features(VkPhysicalDevice, VkPhysicalDeviceFeatures2* f) {
    ++queries;
    auto* address = static_cast<VkPhysicalDeviceBufferDeviceAddressFeatures*>(f->pNext);
    auto* structure = static_cast<VkPhysicalDeviceAccelerationStructureFeaturesKHR*>(address->pNext);
    auto* query = static_cast<VkPhysicalDeviceRayQueryFeaturesKHR*>(structure->pNext);
    address->bufferDeviceAddress = !!(support & 1);
    structure->accelerationStructure = !!(support & 2);
    query->rayQuery = !!(support & 4);
    address->bufferDeviceAddressCaptureReplay = VK_TRUE;
    address->bufferDeviceAddressMultiDevice = VK_TRUE;
    structure->accelerationStructureCaptureReplay = VK_TRUE;
    structure->accelerationStructureIndirectBuild = VK_TRUE;
    structure->accelerationStructureHostCommands = VK_TRUE;
    structure->descriptorBindingAccelerationStructureUpdateAfterBind = VK_TRUE;
}
int main() {
    std::vector<VkExtensionProperties> available;
    for (auto name : {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME,
                      VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME}) {
        VkExtensionProperties e{}; std::strcpy(e.extensionName, name); available.push_back(e);
    }
    for (bool request : {false, true}) for (unsigned bits = 0; bits < 8; ++bits) {
        support = bits; queries = 0; RayQueryDeviceConfig config;
        assert(config.probe(request, VK_NULL_HANDLE, available, features) == (request && bits == 7));
        assert(queries == unsigned(request));
        std::vector<const char*> extensions; void* head = nullptr; void** tail = &head;
        config.append(extensions, tail);
        if (config.enabled()) {
            assert(extensions.size() == 3);
            auto* a = static_cast<VkPhysicalDeviceBufferDeviceAddressFeatures*>(head);
            auto* s = static_cast<VkPhysicalDeviceAccelerationStructureFeaturesKHR*>(a->pNext);
            auto* q = static_cast<VkPhysicalDeviceRayQueryFeaturesKHR*>(s->pNext);
            assert(a->bufferDeviceAddress && s->accelerationStructure && q->rayQuery && !q->pNext);
            assert(!a->bufferDeviceAddressCaptureReplay && !a->bufferDeviceAddressMultiDevice);
            assert(!s->accelerationStructureCaptureReplay && !s->accelerationStructureIndirectBuild &&
                   !s->accelerationStructureHostCommands && !s->descriptorBindingAccelerationStructureUpdateAfterBind);
            assert(tail == &q->pNext);
        } else assert(!head && extensions.empty() && tail == &head);
    }
    for (unsigned missing = 0; missing < available.size(); ++missing) {
        auto partial = available; partial.erase(partial.begin() + missing);
        queries = 0; RayQueryDeviceConfig config;
        assert(!config.probe(true, VK_NULL_HANDLE, partial, features) && queries == 0);
    }
    RayQueryDeviceConfig unavailable;
    assert(!unavailable.probe(true, VK_NULL_HANDLE, available, nullptr));
    std::puts("PASS: 20 ray-query capability cases; disabled/unsupported fallback and minimal feature chain");
}
