#include "reflection_geometry_inputs.h"
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
namespace nx::nvn {
struct ReflectionGeometryInputs::Impl {
    VkDevice device;PFN_vkGetDeviceProcAddr proc;
    VkDescriptorSetLayout descriptors{};VkDescriptorPool pool{};VkDescriptorSet set{};
    VkPipelineLayout layout{};VkPipeline pipeline{};VkShaderModule module{};
    Impl(VkDevice d,PFN_vkGetDeviceProcAddr p):device(d),proc(p){}
    template<class T>T fn(const char* name)const{auto p=proc(device,name);if(!p)throw std::runtime_error(std::string("geometry inputs function unavailable: ")+name);return reinterpret_cast<T>(p);}
#define GI(name) fn<PFN_##name>(#name)
    static void check(VkResult result){if(result!=VK_SUCCESS)throw std::runtime_error("geometry input pipeline creation failed: "+std::to_string(result));}
    ~Impl(){if(module)GI(vkDestroyShaderModule)(device,module,nullptr);if(pipeline)GI(vkDestroyPipeline)(device,pipeline,nullptr);if(layout)GI(vkDestroyPipelineLayout)(device,layout,nullptr);if(pool)GI(vkDestroyDescriptorPool)(device,pool,nullptr);if(descriptors)GI(vkDestroyDescriptorSetLayout)(device,descriptors,nullptr);}
    void initialize(std::span<const uint32_t> shader){
        if(shader.size()<5||shader.size()>65536||shader[0]!=0x07230203)throw std::runtime_error("geometry input shader bounds");
        std::array<VkDescriptorSetLayoutBinding,3> bindings{};for(unsigned n=0;n<3;++n)bindings[n]={n,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};ds.bindingCount=3;ds.pBindings=bindings.data();check(GI(vkCreateDescriptorSetLayout)(device,&ds,nullptr,&descriptors));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,3};VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};dp.maxSets=1;dp.poolSizeCount=1;dp.pPoolSizes=&size;check(GI(vkCreateDescriptorPool)(device,&dp,nullptr,&pool));
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};allocate.descriptorPool=pool;allocate.descriptorSetCount=1;allocate.pSetLayouts=&descriptors;check(GI(vkAllocateDescriptorSets)(device,&allocate,&set));
        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(ReflectionGeometryInputParameters)};VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pl.setLayoutCount=1;pl.pSetLayouts=&descriptors;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&push;check(GI(vkCreatePipelineLayout)(device,&pl,nullptr,&layout));
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=shader.size_bytes();sm.pCode=shader.data();check(GI(vkCreateShaderModule)(device,&sm,nullptr,&module));
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};cp.layout=layout;cp.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};cp.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;cp.stage.module=module;cp.stage.pName="main";check(GI(vkCreateComputePipelines)(device,VK_NULL_HANDLE,1,&cp,nullptr,&pipeline));GI(vkDestroyShaderModule)(device,module,nullptr);module={};
    }
    bool record(VkCommandBuffer cb,const ReflectionGeometryInputParameters& p,std::array<VkDescriptorBufferInfo,3> buffers){
        if(!cb||!p.vertices||p.vertices>196608||!p.stride||p.stride>32||p.position_slot>=p.stride||p.reserved||
            !std::isfinite(p.projection[0])||!std::isfinite(p.projection[1])||p.projection[0]<=1e-6f||p.projection[1]<=1e-6f||p.projection[2]!=0||p.projection[3]!=0)return false;
        for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)if(!std::isfinite(p.view[r][c]))return false;
        for(unsigned r=0;r<3;++r)for(unsigned s=0;s<3;++s){double dot=0;for(unsigned c=0;c<3;++c)dot+=double(p.view[r][c])*p.view[s][c];if(std::abs(dot-double(r==s))>1e-4)return false;}
        const uint64_t needed[]={uint64_t(p.vertices)*p.stride*16,uint64_t(p.vertices)*12,uint64_t(p.vertices)*4};
        for(unsigned n=0;n<3;++n)if(!buffers[n].buffer||buffers[n].offset||buffers[n].range<needed[n]||buffers[n].range>(64ull<<20))return false;
        for(unsigned a=0;a<3;++a)for(unsigned b=a+1;b<3;++b)if(buffers[a].buffer==buffers[b].buffer)return false;
        VkWriteDescriptorSet writes[3]{};for(unsigned n=0;n<3;++n){auto& w=writes[n];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=set;w.dstBinding=n;w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;w.pBufferInfo=&buffers[n];}GI(vkUpdateDescriptorSets)(device,3,writes,0,nullptr);
        GI(vkCmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);GI(vkCmdBindDescriptorSets)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);GI(vkCmdPushConstants)(cb,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof p,&p);GI(vkCmdDispatch)(cb,(p.vertices+63)/64,1,1);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};after.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;after.dstAccessMask=VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR|VK_ACCESS_SHADER_READ_BIT;
        GI(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&after,0,nullptr,0,nullptr);return true;
    }
#undef GI
};
ReflectionGeometryInputs::ReflectionGeometryInputs(VkDevice d,PFN_vkGetDeviceProcAddr p,std::span<const uint32_t> shader){if(!d||!p)throw std::runtime_error("geometry inputs device missing");impl_=std::make_unique<Impl>(d,p);impl_->initialize(shader);}
ReflectionGeometryInputs::~ReflectionGeometryInputs()=default;
bool ReflectionGeometryInputs::record(VkCommandBuffer cb,const ReflectionGeometryInputParameters& p,VkDescriptorBufferInfo v,VkDescriptorBufferInfo o,VkDescriptorBufferInfo s){return impl_->record(cb,p,{v,o,s});}
static_assert(sizeof(ReflectionGeometryInputParameters)==80);
}
