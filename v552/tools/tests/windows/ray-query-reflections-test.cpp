#define NOMINMAX
#include <windows.h>
#include <vulkan/vulkan.h>
#include "nvn/ray_query_device.h"
#include "nvn/ray_query_reflections.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <vector>
#include <array>
using namespace nx::nvn;
static std::atomic<unsigned> errors{0};
static VKAPI_ATTR VkBool32 VKAPI_CALL debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,const VkDebugUtilsMessengerCallbackDataEXT* data,void*) {
    if(severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)++errors;
    std::fprintf(stderr,"validation: %s\n",data->pMessage);return VK_FALSE;
}
static void check(VkResult result,const char* operation) {
    if(result!=VK_SUCCESS)throw std::runtime_error(std::string(operation)+": "+std::to_string(result));
}
static void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
struct V {float x,y,z;};
static V sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
static V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
static float dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static V scale(V a,float b){return {a.x*b,a.y*b,a.z*b};}
static V norm(V a){return scale(a,1/std::sqrt(dot(a,a)));}
static ReflectionHit intersect(V origin,V direction,float maximum,std::span<const RayQueryVertex> vertices,
                               std::span<const uint32_t> indices,float epsilon) {
    ReflectionHit hit{};float best=maximum;
    for(uint32_t i=0;i<indices.size()/3;++i) {
        auto get=[&](unsigned v){auto a=vertices[indices[i*3+v]];return V{a.x,a.y,a.z};};
        V a=get(0),e1=sub(get(1),a),e2=sub(get(2),a),q=cross(direction,e2);
        float determinant=dot(e1,q);if(std::abs(determinant)<1e-8f)continue;
        float inverse=1/determinant;V t=sub(origin,a);float u=dot(t,q)*inverse;
        if(u<0||u>1)continue;V c=cross(t,e1);float v=dot(direction,c)*inverse;
        if(v<0||u+v>1)continue;float distance=dot(e2,c)*inverse;
        if(distance>=epsilon&&distance<best){best=distance;hit={1,i,0,0,distance,u,v,0};}
    }
    return hit;
}
static ReflectionHit reference(const ReflectionSample& sample,std::span<const RayQueryVertex> vertices,
                               std::span<const uint32_t> indices,float epsilon,bool primary=false) {
    V incoming=norm({sample.incoming[0],sample.incoming[1],sample.incoming[2]});
    V n{},p={sample.position[0],sample.position[1],sample.position[2]};ReflectionHit first{};
    if(primary){
        first=intersect(p,incoming,sample.position[3],vertices,indices,epsilon);if(!first.hit)return {};
        auto vertex=[&](unsigned i){const auto& v=vertices[indices[first.primitive*3+i]];return V{v.x,v.y,v.z};};
        n=norm(cross(sub(vertex(1),vertex(0)),sub(vertex(2),vertex(0))));if(dot(n,incoming)>0)n=scale(n,-1);
        p=sub(p,scale(incoming,-first.distance));
    }else n=norm({sample.normal[0],sample.normal[1],sample.normal[2]});
    V direction=sub(incoming,scale(n,2*dot(incoming,n)));
    V origin=sub(p,scale(n,dot(direction,n)>=0?-epsilon:epsilon));
    auto result=intersect(origin,direction,sample.position[3],vertices,indices,epsilon);
    if(primary){result.reserved=first.primitive+1;result.unused=first.distance;}return result;
}
#include "ray-query-color-fixture.h"
#include "reflection-overlay-fixture.h"
#include "reflection-hdr-overlay-fixture.h"
#include "reflection-image-capture-fixture.h"
int main(int argc,char** argv)try {
    require(argc==3||argc==4,"usage: ray-query-reflections-test.exe shader.spv reflections.ppm [captured-scene.bin]");
    uint32_t count=0;check(vkEnumerateInstanceLayerProperties(&count,nullptr),"enumerate layers");
    std::vector<VkLayerProperties> layers(count);check(vkEnumerateInstanceLayerProperties(&count,layers.data()),"read layers");
    require(std::any_of(layers.begin(),layers.end(),[](auto& l){return !std::strcmp(l.layerName,"VK_LAYER_KHRONOS_validation");}),"validation layer required for GPU test");
    const char* layer="VK_LAYER_KHRONOS_validation";const char* debug_ext=VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkDebugUtilsMessengerCreateInfoEXT debug_info{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug_info.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
    debug_info.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug_info.pfnUserCallback=debug;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.pApplicationName="sp2recomp offline reflection test";app.apiVersion=VK_API_VERSION_1_3;
    VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};create.pApplicationInfo=&app;create.pNext=&debug_info;
    create.enabledLayerCount=1;create.ppEnabledLayerNames=&layer;create.enabledExtensionCount=1;create.ppEnabledExtensionNames=&debug_ext;
    VkInstance instance{};check(vkCreateInstance(&create,nullptr,&instance),"create instance");
    auto make_debug=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));
    auto destroy_debug=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));
    VkDebugUtilsMessengerEXT messenger{};check(make_debug(instance,&debug_info,nullptr,&messenger),"debug messenger");
    check(vkEnumeratePhysicalDevices(instance,&count,nullptr),"enumerate devices");
    std::vector<VkPhysicalDevice> devices(count);check(vkEnumeratePhysicalDevices(instance,&count,devices.data()),"read devices");
    std::stable_sort(devices.begin(),devices.end(),[](auto a,auto b){VkPhysicalDeviceProperties x{},y{};vkGetPhysicalDeviceProperties(a,&x);vkGetPhysicalDeviceProperties(b,&y);return (x.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)>(y.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);});
    VkPhysicalDevice physical{};std::vector<VkExtensionProperties> extensions;
    for(auto d:devices){
        check(vkEnumerateDeviceExtensionProperties(d,nullptr,&count,nullptr),"enumerate extensions");extensions.resize(count);
        check(vkEnumerateDeviceExtensionProperties(d,nullptr,&count,extensions.data()),"read extensions");
        RayQueryDeviceConfig probe;if(probe.probe(true,d,extensions,vkGetPhysicalDeviceFeatures2)){physical=d;break;}
    }
    if(!physical){std::puts("UNSUPPORTED: no hardware ray-query device; no game launched");return 77;}
    VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical,&properties);std::printf("GPU: %s\n",properties.deviceName);
    require(properties.apiVersion>=VK_API_VERSION_1_3,"Vulkan 1.3 required");
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,nullptr);std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families.data());uint32_t family=0;
    while(family<count&&(families[family].queueFlags&(VK_QUEUE_COMPUTE_BIT|VK_QUEUE_GRAPHICS_BIT))!=(VK_QUEUE_COMPUTE_BIT|VK_QUEUE_GRAPHICS_BIT))++family;require(family<count,"graphics/compute queue");
    RayQueryDeviceConfig config;require(config.probe(true,physical,extensions,vkGetPhysicalDeviceFeatures2),"ray-query features");
    std::vector<const char*> enabled;void* head=nullptr;void** tail=&head;config.append(enabled,tail);
    float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;di.pNext=head;
    di.enabledExtensionCount=uint32_t(enabled.size());di.ppEnabledExtensionNames=enabled.data();
    VkDevice device{};check(vkCreateDevice(physical,&di,nullptr,&device),"create RT device");VkQueue queue{};vkGetDeviceQueue(device,family,0,&queue);
    VkPhysicalDeviceMemoryProperties memory{};vkGetPhysicalDeviceMemoryProperties(physical,&memory);
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 prop2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};prop2.pNext=&limits;vkGetPhysicalDeviceProperties2(physical,&prop2);
    VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool_info.queueFamilyIndex=family;pool_info.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool{};check(vkCreateCommandPool(device,&pool_info,nullptr,&pool),"command pool");
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=pool;ca.commandBufferCount=1;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    VkCommandBuffer command{};check(vkAllocateCommandBuffers(device,&ca,&command),"command buffer");
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};check(vkCreateFence(device,&fi,nullptr,&fence),"fence");
    std::ifstream shader_file(argv[1],std::ios::binary);std::vector<char> bytes{std::istreambuf_iterator<char>(shader_file),{}};
    require(bytes.size()>=20&&bytes.size()%4==0,"shader file");std::vector<uint32_t> shader(bytes.size()/4);std::memcpy(shader.data(),bytes.data(),bytes.size());
    std::vector<RayQueryVertex> vertices{{-1,-1,1},{1,-1,1},{0,1,1},{-1,-1,2},{1,-1,2},{0,1,2}};
    std::vector<uint32_t> indices{0,1,2,3,4,5};
    std::vector<ReflectionSample> captured;
    if(argc==4){
        std::ifstream scene(argv[3],std::ios::binary);char magic[8]{};uint32_t sizes[3]{};scene.read(magic,8);scene.read(reinterpret_cast<char*>(sizes),sizeof sizes);
        require(std::memcmp(magic,"S2RTSCN1",8)==0&&sizes[0]&&sizes[0]<=RayQueryReflections::max_triangles*3&&sizes[1]&&sizes[1]%3==0&&sizes[1]/3<=RayQueryReflections::max_triangles&&sizes[2]&&sizes[2]<=RayQueryReflections::max_samples,"captured scene bounds");
        vertices.resize(sizes[0]);indices.resize(sizes[1]);captured.resize(sizes[2]);
        scene.read(reinterpret_cast<char*>(vertices.data()),vertices.size()*sizeof(RayQueryVertex));scene.read(reinterpret_cast<char*>(indices.data()),indices.size()*4);scene.read(reinterpret_cast<char*>(captured.data()),captured.size()*sizeof(ReflectionSample));
        require(bool(scene)&&scene.peek()==EOF,"captured scene length");
    }
    auto reject=[&](const std::vector<RayQueryVertex>& v,const std::vector<uint32_t>& i){bool rejected=false;
        try{RayQueryReflections invalid(device,vkGetDeviceProcAddr,memory,limits,shader,v,i);}catch(const std::exception&){rejected=true;}
        require(rejected,"invalid geometry accepted");};
    reject({},indices);reject(vertices,{0,1});reject(vertices,{0,1,uint32_t(vertices.size())});
    auto nonfinite=vertices;nonfinite[0].x=std::numeric_limits<float>::quiet_NaN();reject(nonfinite,indices);
    const bool captured_secondary=!captured.empty()&&std::getenv("SP2_RT_CAPTURE_SECONDARY");
    uint64_t allocation=0;unsigned compared=0,hits_seen=0;float maximum_distance_error=0,maximum_relative_distance_error=0;
    for(unsigned run=0;run<(captured.empty()?4u:1u);++run){
        bool primary=(!captured.empty()&&!captured_secondary)||run==3;
        if(run==3){vertices.insert(vertices.end(),{{-1,-1,4},{1,-1,4},{0,1,4}});indices.insert(indices.end(),{6,7,8});}
        RayQueryReflections scene(device,vkGetDeviceProcAddr,memory,limits,shader,vertices,indices,{},captured.empty()?0:RayQueryReflections::max_triangles);
        allocation=std::max(allocation,scene.allocated_bytes());require(allocation<=RayQueryReflections::memory_limit,"RT budget");
        std::vector<ReflectionSample> samples;
        if(!captured.empty())samples=captured;
        else if(run==3){samples={{{0,0,3,100},{0,0,0,0},{0,0,-1,0}},{{4,0,3,100},{0,0,0,0},{0,0,-1,0}},{{0,0,3,0.5f},{0,0,0,0},{0,0,-1,0}},{{0,0,3,100},{0,0,0,0},{0.05f,0,-1,0}}};}
        else if(run==2){ // A small diagnostic reflection image, not a gameplay screenshot.
            for(unsigned y=0;y<128;++y)for(unsigned x=0;x<128;++x){float px=(float(x)+0.5f)/128*4-2,py=(float(y)+0.5f)/128*4-2;
                samples.push_back({{px,py,0,100},{0,0,1,0},{px,py+3,-3,0}});}
        }else{
            samples={{{0,0,0,100},{0,0,1,0},{0,0,-1,0}},{{4,0,0,100},{0,0,1,0},{0,0,-1,0}},
                {{0,0,0,0.5f},{0,0,1,0},{0,0,-1,0}},{{0,0,0,100},{0,0,-1,0},{0,0,-1,0}},
                {{0,0,0,100},{0,0,1,0},{0.25f,0,-1,0}}};
            for(unsigned n=0;n<1024;++n){float x=(float(n%32)+0.31f)/32*4-2,y=(float(n/32)+0.43f)/32*4-2;
                samples.push_back({{x,y,0,100},{0,0,1,0},{0.1f,0.2f,-1,0}});}
        }
        check(vkResetCommandPool(device,pool,0),"reset pool");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check(vkBeginCommandBuffer(command,&begin),"begin command");scene.record_build(command);
        if(run==0&&!primary&&captured.empty()){bool invalid=false;auto bad=samples[0];bad.normal[2]=0;
            try{scene.record_reflections(command,std::span(&bad,1));}catch(const std::exception&){invalid=true;}require(invalid,"zero normal accepted");}
        if(primary)scene.record_primary_reflections(command,samples,captured.empty()?0.001f:0.05f);
        else scene.record_reflections(command,samples,captured.empty()?0.001f:0.05f);
        check(vkEndCommandBuffer(command),"end command");
        check(vkResetFences(device,1,&fence),"reset fence");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        check(vkQueueSubmit(queue,1,&submit,fence),"submit");auto wait=vkWaitForFences(device,1,&fence,VK_TRUE,2'000'000'000ull);
        if(wait!=VK_SUCCESS){std::fprintf(stderr,"GPU fence failed: %d; leaving live resources for process teardown\n",wait);std::fflush(stderr);std::_Exit(1);}
        auto actual=scene.read_hits();require(actual.size()==samples.size(),"result count");
        unsigned primary_hits=0;
        for(unsigned i=0;i<samples.size();++i){const auto& got=actual[i];if(got.reserved)++primary_hits;
            if(!captured.empty()&&!captured_secondary&&i%127)continue;
            auto expected=reference(samples[i],vertices,indices,captured.empty()?0.001f:0.05f,primary);
            if(primary){require(got.reserved==expected.reserved,"primary surface identity differs");
                require(std::abs(got.unused-expected.unused)<(captured.empty()?0.0001f:0.1f),"primary distance differs");}
            require(expected.hit==got.hit,"GPU reflection hit/miss differs from CPU reference");
            if(got.hit){++hits_seen;require(got.primitive==expected.primitive&&got.instance==0,"nearest reflected primitive differs");
                float distance_error=std::abs(got.distance-expected.distance);
                maximum_distance_error=std::max(maximum_distance_error,distance_error);
                maximum_relative_distance_error=std::max(maximum_relative_distance_error,distance_error/std::max(1.f,expected.distance));
                // Captured stage coordinates span tens of thousands of game
                // units. GPU/CPU float traversal and normal rounding require
                // a scale-aware bound; the small analytic fixture stays strict.
                float tolerance=captured.empty()?0.0001f:0.05f+0.00004f*std::max(got.distance,expected.distance);
                if(distance_error>=tolerance)std::fprintf(stderr,"Reflection distance mismatch ray %u primitive %u: GPU %.9g CPU %.9g tolerance %.9g\n",i,got.primitive,got.distance,expected.distance,tolerance);
                require(distance_error<tolerance,"reflection distance differs");
                require(std::abs(got.barycentric_x-expected.barycentric_x)<(captured.empty()?0.0001f:0.002f)&&std::abs(got.barycentric_y-expected.barycentric_y)<(captured.empty()?0.0001f:0.002f),"reflection barycentrics differ");}
            ++compared;
        }
        if(!captured.empty()){
            unsigned secondary=0;for(const auto& h:actual)secondary+=h.hit;
            std::printf("Captured scene: %zu triangles, %zu %s rays, %u primary hits, %u reflected hits; CPU comparisons %s\n",indices.size()/3,samples.size(),captured_secondary?"controlled reflection":"camera",primary_hits,secondary,captured_secondary?"for every ray":"sampled every 127 rays");
            std::ofstream binary(std::string(argv[2])+".hits.bin",std::ios::binary);binary.write(reinterpret_cast<const char*>(actual.data()),actual.size()*sizeof(ReflectionHit));
        }
        if(run==2||(!captured.empty()&&!captured_secondary)){require(actual.size()==128*128,"diagnostic image dimensions");std::ofstream image(argv[2],std::ios::binary);image<<"P6\n128 128\n255\n";
            for(unsigned y=0;y<128;++y)for(unsigned x=0;x<128;++x){const auto& h=actual[(127-y)*128+x];
                unsigned char rgb[3];if(h.hit){rgb[0]=uint8_t(std::clamp(1-h.barycentric_x-h.barycentric_y,0.f,1.f)*255);rgb[1]=uint8_t(h.barycentric_x*255);rgb[2]=uint8_t(h.barycentric_y*255);}
                else{uint8_t c=((x/8+y/8)%2)?35:52;rgb[0]=rgb[1]=rgb[2]=c;}image.write(reinterpret_cast<char*>(rgb),3);}
        }
    }
    if(const char* color_shader=std::getenv("SP2_RT_COLOR_SHADER")){
        if(captured.empty())color_fixture(device,queue,pool,command,fence,memory,limits,shader,color_shader);
        else if(std::getenv("SP2_RT_CAPTURED_COLOR"))color_fixture(device,queue,pool,command,fence,memory,limits,shader,color_shader,vertices,indices);
    }
    if(captured.empty()){overlay_fixture(device,queue,pool,command,fence,memory,limits);hdr_overlay_fixture(device,queue,pool,command,fence,memory);}
    if(std::getenv("SP2_RT_IMAGE_CAPTURE_OUTPUT"))image_capture_fixture(device,queue,command,fence,memory);
    check(vkDeviceWaitIdle(device),"device idle");vkDestroyFence(device,fence,nullptr);vkDestroyCommandPool(device,pool,nullptr);
    vkDestroyDevice(device,nullptr);destroy_debug(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);
    require(errors==0,"Vulkan validation errors");require(hits_seen>(captured.empty()?100u:0u),"reflection test did not exercise hits");
    std::printf("Checked distance errors: maximum absolute %.9g game units, maximum relative %.9g\n",maximum_distance_error,maximum_relative_distance_error);
    std::printf("PASS: %u hardware reflection rays compared with CPU reference, %u checked hits, %u scene lifetimes, peak %llu allocated bytes, validation errors %u; no gameplay\n",compared,hits_seen,captured.empty()?4u:1u,(unsigned long long)allocation,errors.load());return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
