#include "reflection_vertex_capture.h"
#include <stdexcept>
#include <string>
namespace nx::nvn {
struct ReflectionVertexCapture::Impl {
    VkDevice device;PFN_vkGetDeviceProcAddr proc;uint32_t stride=0;uint64_t buffer_limit=0;
    VkRenderPass pass{};VkFramebuffer framebuffer{};VkPipeline pipeline{};
     PFN_vkCmdBindTransformFeedbackBuffersEXT bind{};PFN_vkCmdBeginTransformFeedbackEXT begin{};PFN_vkCmdEndTransformFeedbackEXT end{};
     PFN_vkCmdBeginRenderPass begin_pass{};PFN_vkCmdBindPipeline bind_pipeline{};
     PFN_vkCmdDrawIndexed draw_indexed{};PFN_vkCmdEndRenderPass end_pass{};PFN_vkCmdPipelineBarrier barrier{};
    Impl(VkDevice d,PFN_vkGetDeviceProcAddr p):device(d),proc(p){}
    template<class T>T fn(const char* name)const{auto p=proc(device,name);if(!p)throw std::runtime_error(std::string("native reflection vertex function unavailable: ")+name);return reinterpret_cast<T>(p);}
#define VC(name) fn<PFN_##name>(#name)
    static void check(VkResult r){if(r!=VK_SUCCESS)throw std::runtime_error("native reflection vertex creation failed: "+std::to_string(r));}
    ~Impl(){if(pipeline)VC(vkDestroyPipeline)(device,pipeline,nullptr);if(framebuffer)VC(vkDestroyFramebuffer)(device,framebuffer,nullptr);if(pass)VC(vkDestroyRenderPass)(device,pass,nullptr);}
    void initialize(VkShaderModule module,VkPipelineLayout layout,const VkPipelineVertexInputStateCreateInfo& input,
                    const VkPhysicalDeviceTransformFeedbackPropertiesEXT& limits,uint32_t bytes,bool enabled){
        if(!enabled||!module||!layout||!bytes||bytes%16||bytes>512||!limits.maxTransformFeedbackBuffers||
            bytes>limits.maxTransformFeedbackBufferDataStride||bytes>limits.maxTransformFeedbackBufferDataSize||bytes>limits.maxTransformFeedbackStreamDataSize||uint64_t(bytes)*3>limits.maxTransformFeedbackBufferSize||
            input.pNext||input.vertexBindingDescriptionCount>16||input.vertexAttributeDescriptionCount>32||
            (input.vertexBindingDescriptionCount&&!input.pVertexBindingDescriptions)||(input.vertexAttributeDescriptionCount&&!input.pVertexAttributeDescriptions))
            throw std::runtime_error("native reflection vertex feature/layout/stride unsupported");
         stride=bytes;buffer_limit=limits.maxTransformFeedbackBufferSize;bind=VC(vkCmdBindTransformFeedbackBuffersEXT);begin=VC(vkCmdBeginTransformFeedbackEXT);end=VC(vkCmdEndTransformFeedbackEXT);
         // Resolve before recording: a missing function must never leave an open
         // render pass or transform-feedback scope in the caller's command buffer.
         begin_pass=VC(vkCmdBeginRenderPass);bind_pipeline=VC(vkCmdBindPipeline);
         draw_indexed=VC(vkCmdDrawIndexed);end_pass=VC(vkCmdEndRenderPass);barrier=VC(vkCmdPipelineBarrier);
        VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};rp.subpassCount=1;rp.pSubpasses=&subpass;check(VC(vkCreateRenderPass)(device,&rp,nullptr,&pass));
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};fb.renderPass=pass;fb.width=fb.height=fb.layers=1;check(VC(vkCreateFramebuffer)(device,&fb,nullptr,&framebuffer));
        VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};stage.stage=VK_SHADER_STAGE_VERTEX_BIT;stage.module=module;stage.pName="main";
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.rasterizerDiscardEnable=VK_TRUE;raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
        VkGraphicsPipelineCreateInfo cp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};cp.stageCount=1;cp.pStages=&stage;cp.pVertexInputState=&input;cp.pInputAssemblyState=&assembly;cp.pRasterizationState=&raster;cp.layout=layout;cp.renderPass=pass;check(VC(vkCreateGraphicsPipelines)(device,VK_NULL_HANDLE,1,&cp,nullptr,&pipeline));
    }
    bool record(VkCommandBuffer cb,VkDescriptorBufferInfo output,const ReflectionVertexCaptureDraw& draw){
        const uint64_t count=uint64_t(draw.indices)*draw.instances;
        if(!cb||!output.buffer||output.offset||output.range>(64ull<<20)||!draw.indices||draw.indices%3||!draw.instances||draw.instances>1024||count>196608||output.range<count*stride||count*stride>buffer_limit||uint64_t(draw.first_index)+draw.indices>UINT32_MAX||uint64_t(draw.first_instance)+draw.instances>UINT32_MAX)return false;
        VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};rp.renderPass=pass;rp.framebuffer=framebuffer;rp.renderArea={{0,0},{1,1}};
         begin_pass(cb,&rp,VK_SUBPASS_CONTENTS_INLINE);bind_pipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        VkDeviceSize offset=0,size=count*stride;bind(cb,0,1,&output.buffer,&offset,&size);begin(cb,0,0,nullptr,nullptr);
         draw_indexed(cb,draw.indices,draw.instances,draw.first_index,draw.vertex_offset,draw.first_instance);end(cb,0,0,nullptr,nullptr);end_pass(cb);
        VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};ready.srcAccessMask=VK_ACCESS_TRANSFORM_FEEDBACK_WRITE_BIT_EXT;ready.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
         barrier(cb,VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&ready,0,nullptr,0,nullptr);return true;
    }
#undef VC
};
ReflectionVertexCapture::ReflectionVertexCapture(VkDevice d,PFN_vkGetDeviceProcAddr p,VkShaderModule module,VkPipelineLayout layout,const VkPipelineVertexInputStateCreateInfo& input,const VkPhysicalDeviceTransformFeedbackPropertiesEXT& limits,uint32_t stride,bool enabled){if(!d||!p)throw std::runtime_error("native reflection vertex device missing");impl_=std::make_unique<Impl>(d,p);impl_->initialize(module,layout,input,limits,stride,enabled);}
ReflectionVertexCapture::~ReflectionVertexCapture()=default;
bool ReflectionVertexCapture::record(VkCommandBuffer cb,VkDescriptorBufferInfo output,const ReflectionVertexCaptureDraw& draw){return impl_->record(cb,output,draw);}
}
