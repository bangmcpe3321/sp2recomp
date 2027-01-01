#include "reflection_material_inputs.h"
#include <array>
#include <stdexcept>
#include <string>
namespace nx::nvn {
struct ReflectionMaterialInputs::Impl {
    VkDevice device; PFN_vkGetDeviceProcAddr proc;
    VkDescriptorSetLayout descriptors{};VkDescriptorPool pool{};VkDescriptorSet set{};
    VkPipelineLayout layout{};VkPipeline pipeline{};VkShaderModule module{};
    Impl(VkDevice d,PFN_vkGetDeviceProcAddr p):device(d),proc(p){}
    template<class T>T fn(const char* name)const{auto p=proc(device,name);if(!p)throw std::runtime_error(std::string("material inputs function unavailable: ")+name);return reinterpret_cast<T>(p);}
#define MI(name) fn<PFN_##name>(#name)
    static void check(VkResult result){if(result!=VK_SUCCESS)throw std::runtime_error("material input pipeline creation failed: "+std::to_string(result));}
    ~Impl(){if(module)MI(vkDestroyShaderModule)(device,module,nullptr);if(pipeline)MI(vkDestroyPipeline)(device,pipeline,nullptr);if(layout)MI(vkDestroyPipelineLayout)(device,layout,nullptr);if(pool)MI(vkDestroyDescriptorPool)(device,pool,nullptr);if(descriptors)MI(vkDestroyDescriptorSetLayout)(device,descriptors,nullptr);}
    void initialize(std::span<const uint32_t> shader){
        if(shader.size()<5||shader.size()>65536||shader[0]!=0x07230203)throw std::runtime_error("material input shader bounds");
        std::array<VkDescriptorSetLayoutBinding,4> bindings{};for(unsigned n=0;n<4;n++)bindings[n]={n,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};ds.bindingCount=4;ds.pBindings=bindings.data();check(MI(vkCreateDescriptorSetLayout)(device,&ds,nullptr,&descriptors));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,4};VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};dp.maxSets=1;dp.poolSizeCount=1;dp.pPoolSizes=&size;check(MI(vkCreateDescriptorPool)(device,&dp,nullptr,&pool));
        VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};allocate.descriptorPool=pool;allocate.descriptorSetCount=1;allocate.pSetLayouts=&descriptors;check(MI(vkAllocateDescriptorSets)(device,&allocate,&set));
        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(ReflectionMaterialInputParameters)};VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pl.setLayoutCount=1;pl.pSetLayouts=&descriptors;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&push;check(MI(vkCreatePipelineLayout)(device,&pl,nullptr,&layout));
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=shader.size_bytes();sm.pCode=shader.data();check(MI(vkCreateShaderModule)(device,&sm,nullptr,&module));
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};cp.layout=layout;cp.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};cp.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;cp.stage.module=module;cp.stage.pName="main";check(MI(vkCreateComputePipelines)(device,VK_NULL_HANDLE,1,&cp,nullptr,&pipeline));MI(vkDestroyShaderModule)(device,module,nullptr);module={};
    }
    bool record(VkCommandBuffer cb,const ReflectionMaterialInputParameters& p,std::array<VkDescriptorBufferInfo,4> buffers){
        if(!cb||!p.samples||p.samples>65536||!p.stride||p.stride>32||!p.triangles||p.triangles>65536||
           (p.fragcoord_slot!=UINT32_MAX&&p.fragcoord_slot>=p.stride)||p.derivative_quads>1||(p.derivative_quads&&p.samples%4))return false;
        const uint64_t needed[]={uint64_t(p.samples)*32,uint64_t(p.triangles)*3*p.stride*16,uint64_t(p.samples)*p.stride*16,uint64_t(p.samples)*4};
        // Initial adapter borrows whole buffers only. Arbitrary suballocation
        // offsets require the caller's physical-device alignment contract.
        for(unsigned n=0;n<4;n++){const auto& b=buffers[n];if(!b.buffer||b.range<needed[n]||b.range>(64ull<<20)||b.offset)return false;}
        for(unsigned a=0;a<4;a++)for(unsigned b=a+1;b<4;b++)if(buffers[a].buffer==buffers[b].buffer&&
            buffers[a].offset<buffers[b].offset+buffers[b].range&&buffers[b].offset<buffers[a].offset+buffers[a].range)return false;
        VkWriteDescriptorSet writes[4]{};for(unsigned n=0;n<4;n++){auto& w=writes[n];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=set;w.dstBinding=n;w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;w.pBufferInfo=&buffers[n];}
        MI(vkUpdateDescriptorSets)(device,4,writes,0,nullptr);
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};before.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_HOST_WRITE_BIT;before.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
        MI(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&before,0,nullptr,0,nullptr);
        MI(vkCmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);MI(vkCmdBindDescriptorSets)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);MI(vkCmdPushConstants)(cb,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof p,&p);MI(vkCmdDispatch)(cb,(p.samples+63)/64,1,1);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};after.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;after.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        MI(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&after,0,nullptr,0,nullptr);return true;
    }
#undef MI
};
ReflectionMaterialInputs::ReflectionMaterialInputs(VkDevice d,PFN_vkGetDeviceProcAddr p,std::span<const uint32_t> shader){if(!d||!p)throw std::runtime_error("material inputs device missing");impl_=std::make_unique<Impl>(d,p);impl_->initialize(shader);}
ReflectionMaterialInputs::~ReflectionMaterialInputs()=default;
bool ReflectionMaterialInputs::record(VkCommandBuffer cb,const ReflectionMaterialInputParameters& p,VkDescriptorBufferInfo h,VkDescriptorBufferInfo v,VkDescriptorBufferInfo o,VkDescriptorBufferInfo s){return impl_->record(cb,p,{h,v,o,s});}
static_assert(sizeof(ReflectionMaterialInputParameters)==20);
}
