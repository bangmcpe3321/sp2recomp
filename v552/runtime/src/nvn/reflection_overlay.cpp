#include "reflection_overlay.h"
#include "ray_query_reflections.h"
#include <cstring>
#include <cmath>
#include <stdexcept>
#include <string>
namespace nx::nvn {
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(std::string("reflection overlay: ")+message);}
void check(VkResult r,const char* message){require(r==VK_SUCCESS,message);}
}
struct ReflectionOverlay::Impl {
    static constexpr uint64_t layer_budget=4ull<<20;
    VkDevice device;PFN_vkGetDeviceProcAddr proc;
    VkImage image{};VkDeviceMemory memory{};VkImageView view{};VkSampler sampler{};
    VkBuffer camera_buffer{};VkDeviceMemory camera_memory{};void* camera_mapped{};
    VkDescriptorSetLayout descriptors{};VkDescriptorPool pool{};VkDescriptorSet set{};
    VkPipelineLayout layout{};VkPipeline pipeline{};VkRenderPass pass{};VkFramebuffer framebuffer{};
    VkQueryPool query{};
    VkImageView target{};VkExtent2D extent{},size{};uint64_t bytes=0;
    template<class F>F fn(const char* name){auto p=proc(device,name);require(p,"missing Vulkan function");return reinterpret_cast<F>(p);}
#define RT(name) fn<PFN_##name>(#name)
    Impl(VkDevice d,PFN_vkGetDeviceProcAddr p):device(d),proc(p){}
    ~Impl(){
        if(framebuffer)RT(vkDestroyFramebuffer)(device,framebuffer,nullptr);
        if(query)RT(vkDestroyQueryPool)(device,query,nullptr);
        if(pipeline)RT(vkDestroyPipeline)(device,pipeline,nullptr);
        if(layout)RT(vkDestroyPipelineLayout)(device,layout,nullptr);
        if(pass)RT(vkDestroyRenderPass)(device,pass,nullptr);
        if(pool)RT(vkDestroyDescriptorPool)(device,pool,nullptr);
        if(descriptors)RT(vkDestroyDescriptorSetLayout)(device,descriptors,nullptr);
        if(sampler)RT(vkDestroySampler)(device,sampler,nullptr);
        if(view)RT(vkDestroyImageView)(device,view,nullptr);
        if(image)RT(vkDestroyImage)(device,image,nullptr);
        if(memory)RT(vkFreeMemory)(device,memory,nullptr);
        if(camera_mapped)RT(vkUnmapMemory)(device,camera_memory);
        if(camera_buffer)RT(vkDestroyBuffer)(device,camera_buffer,nullptr);
        if(camera_memory)RT(vkFreeMemory)(device,camera_memory,nullptr);
    }
    void init(const VkPhysicalDeviceMemoryProperties& properties,std::span<const uint32_t> vert,
              std::span<const uint32_t> frag,VkFormat format,VkExtent2D dimensions){
        require(device&&proc&&dimensions.width&&dimensions.height&&uint64_t(dimensions.width)*dimensions.height<=RayQueryReflections::max_color_pixels,"layer dimensions");
        require(vert.size()>=5&&frag.size()>=5&&vert[0]==0x07230203&&frag[0]==0x07230203,"SPIR-V inputs");size=dimensions;
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};ii.imageType=VK_IMAGE_TYPE_2D;ii.format=VK_FORMAT_R32G32B32A32_SFLOAT;
        ii.extent={size.width,size.height,1};ii.mipLevels=ii.arrayLayers=1;ii.samples=VK_SAMPLE_COUNT_1_BIT;ii.usage=VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        check(RT(vkCreateImage)(device,&ii,nullptr,&image),"create layer image");VkMemoryRequirements needs{};RT(vkGetImageMemoryRequirements)(device,image,&needs);
        require(needs.size<=layer_budget,"layer allocation exceeds 4 MiB");unsigned type=0;
        while(type<properties.memoryTypeCount&&(!(needs.memoryTypeBits>>type&1)||!(properties.memoryTypes[type].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))++type;
        require(type<properties.memoryTypeCount,"layer memory type");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=needs.size;ai.memoryTypeIndex=type;
        check(RT(vkAllocateMemory)(device,&ai,nullptr,&memory),"allocate layer");bytes=needs.size;check(RT(vkBindImageMemory)(device,image,memory,0),"bind layer");
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ii.format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        check(RT(vkCreateImageView)(device,&vi,nullptr,&view),"layer view");
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};si.magFilter=si.minFilter=VK_FILTER_NEAREST;si.maxLod=0;
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(RT(vkCreateSampler)(device,&si,nullptr,&sampler),"layer sampler");
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bi.size=sizeof(ReflectionCamera);bi.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        check(RT(vkCreateBuffer)(device,&bi,nullptr,&camera_buffer),"camera buffer");RT(vkGetBufferMemoryRequirements)(device,camera_buffer,&needs);
        type=0;const auto flags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        while(type<properties.memoryTypeCount&&(!(needs.memoryTypeBits>>type&1)||(properties.memoryTypes[type].propertyFlags&flags)!=flags))++type;
        require(type<properties.memoryTypeCount&&needs.size<=layer_budget-bytes,"camera memory bounds/type");ai.allocationSize=needs.size;ai.memoryTypeIndex=type;
        check(RT(vkAllocateMemory)(device,&ai,nullptr,&camera_memory),"allocate camera");bytes+=needs.size;
        check(RT(vkBindBufferMemory)(device,camera_buffer,camera_memory,0),"bind camera");check(RT(vkMapMemory)(device,camera_memory,0,sizeof(ReflectionCamera),0,&camera_mapped),"map camera");
        VkDescriptorSetLayoutBinding bindings[3]{};
        for(unsigned i=0;i<2;++i)bindings[i]={i,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        bindings[2]={2,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=3;dl.pBindings=bindings;
        check(RT(vkCreateDescriptorSetLayout)(device,&dl,nullptr,&descriptors),"descriptor layout");
        VkDescriptorPoolSize ps[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1}};VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pc.maxSets=1;pc.poolSizeCount=2;pc.pPoolSizes=ps;
        check(RT(vkCreateDescriptorPool)(device,&pc,nullptr,&pool),"descriptor pool");
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};da.descriptorPool=pool;da.descriptorSetCount=1;da.pSetLayouts=&descriptors;
        check(RT(vkAllocateDescriptorSets)(device,&da,&set),"descriptor set");
        VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,16};VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;pl.pSetLayouts=&descriptors;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&push;
        check(RT(vkCreatePipelineLayout)(device,&pl,nullptr,&layout),"pipeline layout");
        VkAttachmentDescription attachment{};attachment.format=format;attachment.samples=VK_SAMPLE_COUNT_1_BIT;
        attachment.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        attachment.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;attachment.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout=attachment.finalLayout=VK_IMAGE_LAYOUT_GENERAL;
        VkAttachmentReference color{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};VkSubpassDescription sub{};sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;sub.colorAttachmentCount=1;sub.pColorAttachments=&color;
        VkSubpassDependency dependencies[2]{};
        dependencies[0]={VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,0};
        dependencies[1]={0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,0};
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};rp.attachmentCount=1;rp.pAttachments=&attachment;rp.subpassCount=1;rp.pSubpasses=&sub;rp.dependencyCount=2;rp.pDependencies=dependencies;
        check(RT(vkCreateRenderPass)(device,&rp,nullptr,&pass),"render pass");
        VkShaderModule modules[2]{};VkPipelineShaderStageCreateInfo stages[2]{};
        for(unsigned i=0;i<2;++i){auto code=i?frag:vert;VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=code.size_bytes();sm.pCode=code.data();
            VkResult result=RT(vkCreateShaderModule)(device,&sm,nullptr,&modules[i]);
            if(result!=VK_SUCCESS){if(modules[0])RT(vkDestroyShaderModule)(device,modules[0],nullptr);check(result,"overlay shader module");}
            stages[i]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT,modules[i],"main",nullptr};}
        VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};viewport.viewportCount=viewport.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo multi{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};multi.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};blend.blendEnable=VK_TRUE;blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.colorBlendOp=blend.alphaBlendOp=VK_BLEND_OP_ADD;blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ZERO;blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
        VkPipelineColorBlendStateCreateInfo blends{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};blends.attachmentCount=1;blends.pAttachments=&blend;
        VkDynamicState dynamic[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};VkPipelineDynamicStateCreateInfo dynamics{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamics.dynamicStateCount=2;dynamics.pDynamicStates=dynamic;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};gp.stageCount=2;gp.pStages=stages;gp.pVertexInputState=&vertex;gp.pInputAssemblyState=&assembly;gp.pViewportState=&viewport;
        gp.pRasterizationState=&raster;gp.pMultisampleState=&multi;gp.pColorBlendState=&blends;gp.pDynamicState=&dynamics;gp.layout=layout;gp.renderPass=pass;
        VkResult result=RT(vkCreateGraphicsPipelines)(device,VK_NULL_HANDLE,1,&gp,nullptr,&pipeline);
        for(auto module:modules)RT(vkDestroyShaderModule)(device,module,nullptr);check(result,"graphics pipeline");
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};qi.queryType=VK_QUERY_TYPE_OCCLUSION;qi.queryCount=1;
        check(RT(vkCreateQueryPool)(device,&qi,nullptr,&query),"visibility query");
    }
    void record(VkCommandBuffer cb,VkImageView color,VkImageView depth,VkImageLayout depth_layout,VkExtent2D dimensions,const ReflectionCamera& camera,float strength,float tolerance){
        require(cb&&color&&depth&&color!=depth,"missing/aliased target views");
        require(dimensions.width&&dimensions.height&&dimensions.width<=1920&&dimensions.height<=1080,"target dimensions");
        require(std::isfinite(strength)&&strength>=0&&strength<=1&&std::isfinite(tolerance)&&tolerance>=0&&tolerance<=0.01f,"composite parameters");
        require(depth_layout==VK_IMAGE_LAYOUT_GENERAL||depth_layout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,"depth layout");
        require(camera.crop[0]==0&&camera.crop[1]==0&&camera.crop[2]==dimensions.width&&camera.crop[3]==dimensions.height,"camera/target dimensions differ");
        for(unsigned row=0;row<3;++row)for(float v:camera.view[row])require(std::isfinite(v),"non-finite camera");
        std::memcpy(camera_mapped,&camera,sizeof camera);
        if(color!=target||extent.width!=dimensions.width||extent.height!=dimensions.height){
            if(framebuffer){RT(vkDestroyFramebuffer)(device,framebuffer,nullptr);framebuffer=VK_NULL_HANDLE;}
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};fb.renderPass=pass;fb.attachmentCount=1;fb.pAttachments=&color;fb.width=dimensions.width;fb.height=dimensions.height;fb.layers=1;
            check(RT(vkCreateFramebuffer)(device,&fb,nullptr,&framebuffer),"framebuffer");target=color;extent=dimensions;
        }
        VkDescriptorImageInfo images[2]={{sampler,view,VK_IMAGE_LAYOUT_GENERAL},{sampler,depth,depth_layout}};VkWriteDescriptorSet writes[3]{};
        for(unsigned i=0;i<2;++i){writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[i].dstSet=set;writes[i].dstBinding=i;writes[i].descriptorCount=1;writes[i].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[i].pImageInfo=&images[i];}
        VkDescriptorBufferInfo buffer{camera_buffer,0,sizeof camera};writes[2].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[2].dstSet=set;writes[2].dstBinding=2;writes[2].descriptorCount=1;writes[2].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;writes[2].pBufferInfo=&buffer;
        RT(vkUpdateDescriptorSets)(device,3,writes,0,nullptr);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        RT(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        RT(vkCmdResetQueryPool)(cb,query,0,1);
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};begin.renderPass=pass;begin.framebuffer=framebuffer;begin.renderArea={{0,0},dimensions};
        RT(vkCmdBeginRenderPass)(cb,&begin,VK_SUBPASS_CONTENTS_INLINE);
        RT(vkCmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);RT(vkCmdBindDescriptorSets)(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
        VkViewport vp{0,0,float(dimensions.width),float(dimensions.height),0,1};VkRect2D sc{{0,0},dimensions};
        RT(vkCmdSetViewport)(cb,0,1,&vp);RT(vkCmdSetScissor)(cb,0,1,&sc);
        const float push[]={float(dimensions.width),float(dimensions.height),strength,tolerance};
        RT(vkCmdPushConstants)(cb,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof push,push);
        RT(vkCmdBeginQuery)(cb,query,0,0);RT(vkCmdDraw)(cb,3,1,0,0);RT(vkCmdEndQuery)(cb,query,0);RT(vkCmdEndRenderPass)(cb);
    }
    uint64_t passing_samples(){uint64_t value=0;
        auto result=RT(vkGetQueryPoolResults)(device,query,0,1,sizeof value,&value,sizeof value,VK_QUERY_RESULT_64_BIT);
        return result==VK_SUCCESS?value:UINT64_MAX;
    }
#undef RT
};
ReflectionOverlay::ReflectionOverlay(VkDevice d,PFN_vkGetDeviceProcAddr p,const VkPhysicalDeviceMemoryProperties& m,std::span<const uint32_t> v,std::span<const uint32_t> f,VkFormat format,VkExtent2D size){
    require(d&&p,"missing device");impl_=std::make_unique<Impl>(d,p);impl_->init(m,v,f,format,size);
}
ReflectionOverlay::~ReflectionOverlay()=default;
VkImage ReflectionOverlay::layer_image()const{return impl_->image;}VkImageView ReflectionOverlay::layer_view()const{return impl_->view;}VkSampler ReflectionOverlay::sampler()const{return impl_->sampler;}
VkExtent2D ReflectionOverlay::layer_size()const{return impl_->size;}uint64_t ReflectionOverlay::allocated_bytes()const{return impl_->bytes;}
uint64_t ReflectionOverlay::passing_samples()const{return impl_->passing_samples();}
void ReflectionOverlay::record(VkCommandBuffer cb,VkImageView target,VkImageView depth,VkImageLayout layout,VkExtent2D size,const ReflectionCamera& camera,float strength,float tolerance){impl_->record(cb,target,depth,layout,size,camera,strength,tolerance);}
}
