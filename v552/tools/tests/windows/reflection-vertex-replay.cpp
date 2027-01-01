// Offline compute replay of captured straight-line vertex math. No game process.
#define NOMINMAX
#include <windows.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>
static std::atomic<unsigned> errors{0};
static VKAPI_ATTR VkBool32 VKAPI_CALL debug(VkDebugUtilsMessageSeverityFlagBitsEXT severity,VkDebugUtilsMessageTypeFlagsEXT,const VkDebugUtilsMessengerCallbackDataEXT* message,void*){
    if(severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)++errors;
    std::fprintf(stderr,"validation: %s\n",message->pMessage);return VK_FALSE;
}
static void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
static void check(VkResult r,const char* text){require(r==VK_SUCCESS,text);}
static std::vector<uint8_t> read(const char* path){std::ifstream f(path,std::ios::binary|std::ios::ate);auto n=f.tellg();require(n>0&&n<(8<<20),"file size");std::vector<uint8_t> b(static_cast<size_t>(n));f.seekg(0);f.read(reinterpret_cast<char*>(b.data()),b.size());require(bool(f),"file read");return b;}
struct Buffer{VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};};
int main(int argc,char** argv)try{
    require(argc==4,"usage: reflection-vertex-replay shader.spv fixture.bin output.bin");
    auto code=read(argv[1]),fixture=read(argv[2]);size_t offset=8;
    require(fixture.size()>=24&&!std::memcmp(fixture.data(),"S2VTX001",8),"fixture header");
    auto u32=[&](){require(offset+4<=fixture.size(),"fixture bounds");uint32_t n;std::memcpy(&n,fixture.data()+offset,4);offset+=4;return n;};
    uint32_t vertices=u32(),inputs=u32(),outputs=u32(),count=u32();require(vertices&&vertices<=64&&inputs&&inputs<=16&&outputs&&outputs<=17&&count<=18,"fixture counts");
    struct Uniform{uint32_t binding;std::vector<uint8_t> bytes;};std::vector<Uniform> uniforms;
    for(unsigned i=0;i<count;++i){auto binding=u32(),n=u32();require(binding<128&&n&&n<=65536&&n%16==0&&offset+n<=fixture.size(),"uniform bounds");
        require(std::none_of(uniforms.begin(),uniforms.end(),[&](auto& u){return u.binding==binding;}),"duplicate binding");
        uniforms.push_back({binding,{fixture.begin()+offset,fixture.begin()+offset+n}});offset+=n;}
    const size_t input_bytes=size_t(vertices)*inputs*16,output_bytes=size_t(vertices)*outputs*16;
    require(offset+input_bytes==fixture.size(),"fixture input bounds");
    VkDebugUtilsMessengerCreateInfoEXT dbg{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};dbg.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;dbg.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;dbg.pfnUserCallback=debug;
    const char* validation="VK_LAYER_KHRONOS_validation";const char* extension=VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.pApplicationName="offline vertex replay";app.apiVersion=VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ci.pApplicationInfo=&app;ci.pNext=&dbg;ci.enabledLayerCount=1;ci.ppEnabledLayerNames=&validation;ci.enabledExtensionCount=1;ci.ppEnabledExtensionNames=&extension;
    VkInstance instance;check(vkCreateInstance(&ci,nullptr,&instance),"instance");
    VkDebugUtilsMessengerEXT messenger;check(reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"))(instance,&dbg,nullptr,&messenger),"debug messenger");
    uint32_t device_count=0;check(vkEnumeratePhysicalDevices(instance,&device_count,nullptr),"devices");std::vector<VkPhysicalDevice> devices(device_count);check(vkEnumeratePhysicalDevices(instance,&device_count,devices.data()),"device list");require(device_count,"no devices");
    auto physical=devices[0];for(auto candidate:devices){VkPhysicalDeviceProperties p{};vkGetPhysicalDeviceProperties(candidate,&p);if(p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU){physical=candidate;break;}}
    VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical,&properties);
    uint32_t queues=0;vkGetPhysicalDeviceQueueFamilyProperties(physical,&queues,nullptr);std::vector<VkQueueFamilyProperties> families(queues);vkGetPhysicalDeviceQueueFamilyProperties(physical,&queues,families.data());uint32_t family=0;while(family<queues&&!(families[family].queueFlags&VK_QUEUE_COMPUTE_BIT))++family;require(family<queues,"compute queue");
    float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
    // The translator declares these capabilities even for arithmetic-only VSs.
    VkPhysicalDeviceVulkan11Features available11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};available.pNext=&available11;vkGetPhysicalDeviceFeatures2(physical,&available);
    require(available.features.shaderImageGatherExtended&&available11.shaderDrawParameters,"translated module capabilities");
    VkPhysicalDeviceFeatures enabled{};enabled.shaderImageGatherExtended=VK_TRUE;VkPhysicalDeviceVulkan11Features enabled11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};enabled11.shaderDrawParameters=VK_TRUE;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;di.pEnabledFeatures=&enabled;di.pNext=&enabled11;VkDevice device;check(vkCreateDevice(physical,&di,nullptr,&device),"device");VkQueue queue;vkGetDeviceQueue(device,family,0,&queue);
    VkPhysicalDeviceMemoryProperties memory{};vkGetPhysicalDeviceMemoryProperties(physical,&memory);
    auto allocate=[&](size_t size,VkBufferUsageFlags usage){Buffer b;VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bi.size=size;bi.usage=usage;bi.sharingMode=VK_SHARING_MODE_EXCLUSIVE;check(vkCreateBuffer(device,&bi,nullptr,&b.buffer),"buffer");VkMemoryRequirements req{};vkGetBufferMemoryRequirements(device,b.buffer,&req);unsigned type=0;
        while(type<memory.memoryTypeCount&&(!(req.memoryTypeBits&(1u<<type))||(memory.memoryTypes[type].propertyFlags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))!=(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)))++type;require(type<memory.memoryTypeCount,"coherent host memory");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type;check(vkAllocateMemory(device,&ai,nullptr,&b.memory),"memory");check(vkBindBufferMemory(device,b.buffer,b.memory,0),"bind");check(vkMapMemory(device,b.memory,0,size,0,&b.mapped),"map");std::memset(b.mapped,0,size);return b;};
    std::vector<Buffer> buffers;std::vector<VkDescriptorSetLayoutBinding> uniform_layout;
    for(auto& uniform:uniforms){buffers.push_back(allocate(uniform.bytes.size(),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT));std::memcpy(buffers.back().mapped,uniform.bytes.data(),uniform.bytes.size());uniform_layout.push_back({uniform.binding,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr});}
    buffers.push_back(allocate(input_bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));std::memcpy(buffers.back().mapped,fixture.data()+offset,input_bytes);buffers.push_back(allocate(output_bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    VkDescriptorSetLayout layouts[4]{};
    VkDescriptorSetLayoutBinding io[]={{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}};
    for(unsigned i=0;i<4;++i){VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};li.bindingCount=i==0?uniform_layout.size():i==3?2:0;li.pBindings=i==0?uniform_layout.data():i==3?io:nullptr;check(vkCreateDescriptorSetLayout(device,&li,nullptr,&layouts[i]),"descriptor layout");}
    VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,std::max(1u,count)},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2}};VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pi.maxSets=4;pi.poolSizeCount=2;pi.pPoolSizes=sizes;VkDescriptorPool pool;check(vkCreateDescriptorPool(device,&pi,nullptr,&pool),"descriptor pool");
    VkDescriptorSet sets[4];VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};da.descriptorPool=pool;da.descriptorSetCount=4;da.pSetLayouts=layouts;check(vkAllocateDescriptorSets(device,&da,sets),"descriptor sets");
    std::vector<VkDescriptorBufferInfo> infos;infos.reserve(buffers.size());std::vector<VkWriteDescriptorSet> writes;
    for(unsigned i=0;i<buffers.size();++i){infos.push_back({buffers[i].buffer,0,i<count?uniforms[i].bytes.size():i==count?input_bytes:output_bytes});VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w.dstSet=sets[i<count?0:3];w.dstBinding=i<count?uniforms[i].binding:i-count;w.descriptorCount=1;w.descriptorType=i<count?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;w.pBufferInfo=&infos.back();writes.push_back(w);}vkUpdateDescriptorSets(device,writes.size(),writes.data(),0,nullptr);
    require(code.size()%4==0,"shader alignment");std::vector<uint32_t> words(code.size()/4);std::memcpy(words.data(),code.data(),code.size());VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};si.codeSize=code.size();si.pCode=words.data();VkShaderModule shader;check(vkCreateShaderModule(device,&si,nullptr,&shader),"shader");
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pli.setLayoutCount=4;pli.pSetLayouts=layouts;VkPipelineLayout layout;check(vkCreatePipelineLayout(device,&pli,nullptr,&layout),"pipeline layout");VkComputePipelineCreateInfo pc{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};pc.layout=layout;pc.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};pc.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pc.stage.module=shader;pc.stage.pName="reflection_vertex_replay";VkPipeline pipeline;check(vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pc,nullptr,&pipeline),"pipeline");
    VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};cpi.queueFamilyIndex=family;VkCommandPool commands;check(vkCreateCommandPool(device,&cpi,nullptr,&commands),"command pool");VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ca.commandPool=commands;ca.commandBufferCount=1;ca.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;VkCommandBuffer cb;check(vkAllocateCommandBuffers(device,&ca,&cb),"command buffer");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};check(vkBeginCommandBuffer(cb,&begin),"begin");vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,4,sets,0,nullptr);vkCmdDispatch(cb,vertices,1,1);
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);check(vkEndCommandBuffer(cb),"end");
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence;check(vkCreateFence(device,&fi,nullptr,&fence),"fence");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cb;check(vkQueueSubmit(queue,1,&submit,fence),"submit");check(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull),"GPU completion");
    std::ofstream output(argv[3],std::ios::binary);output.write(static_cast<const char*>(buffers.back().mapped),output_bytes);require(bool(output),"output");output.close();
    vkDestroyFence(device,fence,nullptr);vkDestroyCommandPool(device,commands,nullptr);vkDestroyPipeline(device,pipeline,nullptr);vkDestroyPipelineLayout(device,layout,nullptr);vkDestroyShaderModule(device,shader,nullptr);vkDestroyDescriptorPool(device,pool,nullptr);for(auto l:layouts)vkDestroyDescriptorSetLayout(device,l,nullptr);for(auto b:buffers){vkUnmapMemory(device,b.memory);vkDestroyBuffer(device,b.buffer,nullptr);vkFreeMemory(device,b.memory,nullptr);}vkDestroyDevice(device,nullptr);
    reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"))(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);
    require(errors==0,"Vulkan validation errors");std::printf("PASS: %u vertices, %u inputs, %u outputs; %s; zero Vulkan validation errors\n",vertices,inputs,outputs,properties.deviceName);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
