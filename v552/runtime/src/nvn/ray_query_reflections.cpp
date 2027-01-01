#include "ray_query_reflections.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

namespace nx::nvn {
namespace {
void check(VkResult result,const char* operation) {
    if(result!=VK_SUCCESS)throw std::runtime_error(std::string("ray query: ")+operation+" ("+std::to_string(result)+")");
}
void require(bool value,const char* message) { if(!value)throw std::runtime_error(std::string("ray query: ")+message); }
}
struct RayQueryReflections::Impl {
    VkDevice device;
    PFN_vkGetDeviceProcAddr get_proc;
    VkPhysicalDeviceMemoryProperties memory;
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits;
    uint64_t allocated=0;
    uint32_t primitive_count=0,sample_count=0,vertex_capacity=0,index_capacity=0;
    bool build_recorded=false;
    template<class T> T fn(const char* name) const {
        auto value=get_proc(device,name);require(value!=nullptr,"required device function missing");return reinterpret_cast<T>(value);
    }
#define RT(name) fn<PFN_##name>(#name)
    struct Buffer { VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};uint64_t bytes{};VkDeviceAddress address{}; };
    Buffer vertices,indices,instances,scratch,blas_store,tlas_store,samples,hits,camera_buffer;
    VkAccelerationStructureKHR blas{},tlas{};
    VkDeviceAddress scratch_address{};
    VkDescriptorSetLayout descriptors{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{},color_set{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{},color_pipeline{};
    VkAccelerationStructureGeometryKHR triangle{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    VkAccelerationStructureGeometryKHR instance_geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    Impl(VkDevice d,PFN_vkGetDeviceProcAddr p,const VkPhysicalDeviceMemoryProperties& m,
         const VkPhysicalDeviceAccelerationStructurePropertiesKHR& l):device(d),get_proc(p),memory(m),limits(l) {}
    ~Impl() {
        if(color_pipeline)RT(vkDestroyPipeline)(device,color_pipeline,nullptr);
        if(pipeline)RT(vkDestroyPipeline)(device,pipeline,nullptr);
        if(layout)RT(vkDestroyPipelineLayout)(device,layout,nullptr);
        if(pool)RT(vkDestroyDescriptorPool)(device,pool,nullptr);
        if(descriptors)RT(vkDestroyDescriptorSetLayout)(device,descriptors,nullptr);
        if(tlas)RT(vkDestroyAccelerationStructureKHR)(device,tlas,nullptr);
        if(blas)RT(vkDestroyAccelerationStructureKHR)(device,blas,nullptr);
        for(auto* b:{&camera_buffer,&hits,&samples,&tlas_store,&blas_store,&scratch,&instances,&indices,&vertices}) {
            if(b->mapped)RT(vkUnmapMemory)(device,b->memory);
            if(b->buffer)RT(vkDestroyBuffer)(device,b->buffer,nullptr);
            if(b->memory)RT(vkFreeMemory)(device,b->memory,nullptr);
        }
    }
    void buffer(Buffer& out,uint64_t size,VkBufferUsageFlags usage,bool host,bool address=false) {
        require(size&&size<=memory_limit,"buffer exceeds RT budget");
        VkBufferCreateInfo create{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};create.size=size;create.usage=usage;
        if(address)create.usage|=VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        check(RT(vkCreateBuffer)(device,&create,nullptr,&out.buffer),"create buffer");
        VkMemoryRequirements needs{};RT(vkGetBufferMemoryRequirements)(device,out.buffer,&needs);
        require(needs.size<=memory_limit-allocated,"combined RT allocations exceed 64 MiB");
        VkMemoryPropertyFlags want=host?(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT):VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        uint32_t type=0;
        while(type<memory.memoryTypeCount&&(!(needs.memoryTypeBits&(1u<<type))||
              (memory.memoryTypes[type].propertyFlags&want)!=want))++type;
        require(type<memory.memoryTypeCount,"required memory type unavailable");
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};flags.flags=VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};alloc.allocationSize=needs.size;alloc.memoryTypeIndex=type;
        if(address)alloc.pNext=&flags;
        check(RT(vkAllocateMemory)(device,&alloc,nullptr,&out.memory),"allocate buffer");allocated+=needs.size;out.bytes=needs.size;
        check(RT(vkBindBufferMemory)(device,out.buffer,out.memory,0),"bind buffer");
        if(host)check(RT(vkMapMemory)(device,out.memory,0,size,0,&out.mapped),"map buffer");
        if(address) {VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};info.buffer=out.buffer;
            out.address=RT(vkGetBufferDeviceAddress)(device,&info);require(out.address!=0,"zero device address");}
    }
    VkAccelerationStructureBuildSizesInfoKHR sizes(VkAccelerationStructureGeometryKHR& geometry,
                                                   VkAccelerationStructureTypeKHR type,uint32_t count) {
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type=type;info.flags=VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.geometryCount=1;info.pGeometries=&geometry;
        VkAccelerationStructureBuildSizesInfoKHR out{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        RT(vkGetAccelerationStructureBuildSizesKHR)(device,VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,&info,&count,&out);
        require(out.accelerationStructureSize&&out.buildScratchSize,"empty acceleration structure sizes");return out;
    }
    void structure(Buffer& store,VkAccelerationStructureKHR& handle,uint64_t bytes,VkAccelerationStructureTypeKHR type) {
        buffer(store,bytes,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR,false,true);
        VkAccelerationStructureCreateInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        info.buffer=store.buffer;info.size=bytes;info.type=type;
        check(RT(vkCreateAccelerationStructureKHR)(device,&info,nullptr,&handle),"create acceleration structure");
    }
    void validate_geometry(std::span<const RayQueryVertex> v,std::span<const uint32_t> index){
        require(!v.empty()&&v.size()<=vertex_capacity,"vertex count outside reserved scene");
        require(!index.empty()&&index.size()%3==0&&index.size()<=index_capacity,"triangle count outside reserved scene");
        for(const auto& vertex:v)require(std::isfinite(vertex.x)&&std::isfinite(vertex.y)&&std::isfinite(vertex.z),"non-finite vertex");
        for(auto i:index)require(i<v.size(),"index outside vertex data");
    }
    void replace(std::span<const RayQueryVertex> v,std::span<const uint32_t> index){
        validate_geometry(v,index);
        std::memcpy(vertices.mapped,v.data(),v.size_bytes());std::memcpy(indices.mapped,index.data(),index.size_bytes());
        primitive_count=uint32_t(index.size()/3);triangle.geometry.triangles.maxVertex=uint32_t(v.size()-1);
        build_recorded=false;sample_count=0;
    }
    void initialize(std::span<const uint32_t> shader,std::span<const RayQueryVertex> v,std::span<const uint32_t> index,std::span<const uint32_t> color_shader,uint32_t reserved) {
        require(device&&get_proc,"missing Vulkan device");
        require(!v.empty()&&v.size()<=max_triangles*3ull,"vertex count outside bounded scene");
        require(!index.empty()&&index.size()%3==0&&index.size()/3<=max_triangles,"invalid triangle count");
        require(index.size()/3<=limits.maxPrimitiveCount&&limits.maxGeometryCount>=1&&limits.maxInstanceCount>=1,"device AS limits too small");
        for(const auto& vertex:v)require(std::isfinite(vertex.x)&&std::isfinite(vertex.y)&&std::isfinite(vertex.z),"non-finite vertex");
        for(auto i:index)require(i<v.size(),"index outside vertex data");
        require(reserved<=max_triangles&&(!reserved||index.size()/3<=reserved),"invalid reserved triangle count");
        vertex_capacity=reserved?reserved*3:uint32_t(v.size());index_capacity=reserved?reserved*3:uint32_t(index.size());
        validate_geometry(v,index);
        require(index_capacity/3<=limits.maxPrimitiveCount,"reserved scene exceeds device limit");
        require(shader.size()>=5&&shader[0]==0x07230203,"invalid reflection shader");
        primitive_count=uint32_t(index.size()/3);
        buffer(vertices,uint64_t(vertex_capacity)*sizeof(RayQueryVertex),VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true,true);
        buffer(indices,uint64_t(index_capacity)*4,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true,true);
        std::memcpy(vertices.mapped,v.data(),v.size_bytes());std::memcpy(indices.mapped,index.data(),index.size_bytes());
        triangle.geometryType=VK_GEOMETRY_TYPE_TRIANGLES_KHR;triangle.flags=VK_GEOMETRY_OPAQUE_BIT_KHR;
        auto& t=triangle.geometry.triangles;t.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        t.vertexFormat=VK_FORMAT_R32G32B32_SFLOAT;t.vertexData.deviceAddress=vertices.address;t.vertexStride=sizeof(RayQueryVertex);
        t.maxVertex=vertex_capacity-1;t.indexType=VK_INDEX_TYPE_UINT32;t.indexData.deviceAddress=indices.address;
        auto bs=sizes(triangle,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,index_capacity/3);
        t.maxVertex=uint32_t(v.size()-1);
        structure(blas_store,blas,bs.accelerationStructureSize,VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);
        VkAccelerationStructureDeviceAddressInfoKHR address{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};address.accelerationStructure=blas;
        VkAccelerationStructureInstanceKHR instance{};instance.transform.matrix[0][0]=instance.transform.matrix[1][1]=instance.transform.matrix[2][2]=1;
        instance.mask=0xff;instance.flags=VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        instance.accelerationStructureReference=RT(vkGetAccelerationStructureDeviceAddressKHR)(device,&address);
        require(instance.accelerationStructureReference!=0,"zero BLAS address");
        buffer(instances,sizeof instance,VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,true,true);
        std::memcpy(instances.mapped,&instance,sizeof instance);
        instance_geometry.geometryType=VK_GEOMETRY_TYPE_INSTANCES_KHR;
        instance_geometry.geometry.instances.sType=VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
        instance_geometry.geometry.instances.data.deviceAddress=instances.address;
        auto ts=sizes(instance_geometry,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,1);
        structure(tlas_store,tlas,ts.accelerationStructureSize,VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
        uint64_t align=limits.minAccelerationStructureScratchOffsetAlignment;
        require(align&&!(align&(align-1)),"invalid AS scratch alignment");
        auto scratch_bytes=std::max(bs.buildScratchSize,ts.buildScratchSize);
        require(scratch_bytes<=memory_limit&&align<=memory_limit-scratch_bytes,"scratch exceeds RT budget");
        buffer(scratch,scratch_bytes+align-1,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,false,true);
        scratch_address=(scratch.address+align-1)&~(align-1);
        buffer(samples,max_samples*sizeof(ReflectionSample),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
        buffer(hits,max_samples*sizeof(ReflectionHit),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,true);
        const unsigned binding_count=color_shader.empty()?5:9;
        VkDescriptorSetLayoutBinding binding[9]{};
        for(unsigned i=0;i<binding_count;++i){binding[i].binding=i;binding[i].descriptorCount=1;binding[i].stageFlags=VK_SHADER_STAGE_COMPUTE_BIT;
            binding[i].descriptorType=i?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;}
        if(!color_shader.empty()){
            require(color_shader.size()>=5&&color_shader[0]==0x07230203,"invalid color reflection shader");
            binding[5].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            binding[6].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            binding[7].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            binding[8].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            buffer(camera_buffer,sizeof(ReflectionCamera),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,true);
        }
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};dl.bindingCount=binding_count;dl.pBindings=binding;
        check(RT(vkCreateDescriptorSetLayout)(device,&dl,nullptr,&descriptors),"descriptor layout");
        VkDescriptorPoolSize ps[5]={{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,color_shader.empty()?1u:2u},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,color_shader.empty()?4u:8u},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1}};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pc.maxSets=color_shader.empty()?1:2;pc.poolSizeCount=color_shader.empty()?2:5;pc.pPoolSizes=ps;
        check(RT(vkCreateDescriptorPool)(device,&pc,nullptr,&pool),"descriptor pool");
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};da.descriptorPool=pool;da.descriptorSetCount=1;da.pSetLayouts=&descriptors;
        check(RT(vkAllocateDescriptorSets)(device,&da,&set),"descriptor set");
        if(!color_shader.empty())check(RT(vkAllocateDescriptorSets)(device,&da,&color_set),"color descriptor set");
        VkWriteDescriptorSetAccelerationStructureKHR as{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};as.accelerationStructureCount=1;as.pAccelerationStructures=&tlas;
        VkDescriptorBufferInfo bi[4]={{samples.buffer,0,max_samples*sizeof(ReflectionSample)},{hits.buffer,0,max_samples*sizeof(ReflectionHit)},
            {vertices.buffer,0,uint64_t(vertex_capacity)*sizeof(RayQueryVertex)},{indices.buffer,0,uint64_t(index_capacity)*4}};
        VkWriteDescriptorSet writes[5]{};
        for(unsigned i=0;i<5;++i){writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[i].dstSet=set;writes[i].dstBinding=i;writes[i].descriptorCount=1;writes[i].descriptorType=binding[i].descriptorType;
            if(i)writes[i].pBufferInfo=&bi[i-1];else writes[i].pNext=&as;}
        RT(vkUpdateDescriptorSets)(device,5,writes,0,nullptr);
        if(color_set){for(auto& write:writes)write.dstSet=color_set;RT(vkUpdateDescriptorSets)(device,5,writes,0,nullptr);}
        VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,12};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pl.setLayoutCount=1;pl.pSetLayouts=&descriptors;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&range;
        check(RT(vkCreatePipelineLayout)(device,&pl,nullptr,&layout),"pipeline layout");
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=shader.size_bytes();sm.pCode=shader.data();
        VkShaderModule module{};check(RT(vkCreateShaderModule)(device,&sm,nullptr,&module),"reflection shader module");
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};cp.layout=layout;
        cp.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;cp.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;cp.stage.module=module;cp.stage.pName="main";
        auto result=RT(vkCreateComputePipelines)(device,VK_NULL_HANDLE,1,&cp,nullptr,&pipeline);
        RT(vkDestroyShaderModule)(device,module,nullptr);check(result,"reflection compute pipeline");
        if(!color_shader.empty()){
            sm.codeSize=color_shader.size_bytes();sm.pCode=color_shader.data();module=VK_NULL_HANDLE;
            check(RT(vkCreateShaderModule)(device,&sm,nullptr,&module),"color reflection shader");
            cp.stage.module=module;result=RT(vkCreateComputePipelines)(device,VK_NULL_HANDLE,1,&cp,nullptr,&color_pipeline);
            RT(vkDestroyShaderModule)(device,module,nullptr);check(result,"color reflection pipeline");
        }
    }
    void build(VkCommandBuffer cb) {
        require(cb&&!build_recorded,"build must be recorded once for this immutable scene");
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type=VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;info.flags=VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.mode=VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;info.dstAccelerationStructure=blas;
        info.geometryCount=1;info.pGeometries=&triangle;info.scratchData.deviceAddress=scratch_address;
        VkAccelerationStructureBuildRangeInfoKHR range{};range.primitiveCount=primitive_count;auto* prange=&range;
        RT(vkCmdBuildAccelerationStructuresKHR)(cb,1,&info,&prange);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        barrier.dstAccessMask=VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR|VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        RT(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,0,1,&barrier,0,nullptr,0,nullptr);
        info.type=VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;info.dstAccelerationStructure=tlas;info.pGeometries=&instance_geometry;range.primitiveCount=1;
        RT(vkCmdBuildAccelerationStructuresKHR)(cb,1,&info,&prange);
        barrier.dstAccessMask=VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        RT(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        build_recorded=true;
    }
    void trace(VkCommandBuffer cb,std::span<const ReflectionSample> input,float epsilon,bool primary=false) {
        require(cb&&build_recorded,"build the reflection scene first");
        require(!input.empty()&&input.size()<=max_samples,"reflection sample count outside limit");
        require(std::isfinite(epsilon)&&epsilon>0,"invalid ray offset");
        for(const auto& s:input) {
            for(unsigned i=0;i<4;++i)require(std::isfinite(s.position[i]),"non-finite reflection position");
            float normal=0,direction=0;
            for(unsigned i=0;i<3;++i){require(std::isfinite(s.normal[i])&&std::isfinite(s.incoming[i]),"non-finite reflection direction");
                normal+=s.normal[i]*s.normal[i];direction+=s.incoming[i]*s.incoming[i];}
            require(std::isfinite(direction)&&direction>1e-12f&&(primary||(std::isfinite(normal)&&normal>1e-12f)),"invalid normal/direction length");
            require(s.position[3]>epsilon,"ray length below offset");
        }
        std::memcpy(samples.mapped,input.data(),input.size_bytes());sample_count=uint32_t(input.size());
        struct {uint32_t count;float offset;uint32_t primary;} push{sample_count,epsilon,uint32_t(primary)};
        RT(vkCmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
        RT(vkCmdBindDescriptorSets)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        RT(vkCmdPushConstants)(cb,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof push,&push);
        RT(vkCmdDispatch)(cb,(sample_count+63)/64,1,1);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        RT(vkCmdPipelineBarrier)(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
    }
    void color(VkCommandBuffer cb,const ReflectionCamera& camera,VkImageView source,VkSampler sampler,VkImageLayout source_layout,
               VkExtent2D source_size,VkImageView output,VkExtent2D output_size,VkImageView depth=VK_NULL_HANDLE,VkImageLayout depth_layout=VK_IMAGE_LAYOUT_GENERAL){
        require(cb&&build_recorded&&color_pipeline,"color reflection pipeline/scene not ready");
        require(source&&sampler&&output&&source!=output,"missing or aliased color images");
        require(source_layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL||source_layout==VK_IMAGE_LAYOUT_GENERAL,"source image layout must allow sampling");
        require(!depth||(depth!=source&&depth!=output&&(depth_layout==VK_IMAGE_LAYOUT_GENERAL||depth_layout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL)),"invalid/aliased raster depth");
        require(output_size.width&&output_size.height&&uint64_t(output_size.width)*output_size.height<=max_color_pixels,"color reflection grid outside limit");
        require(source_size.width<=16384&&source_size.height<=16384&&output_size.width<=16384&&output_size.height<=16384,"color image dimension outside prototype limit");
        for(unsigned i=0;i<4;++i){require(std::isfinite(camera.eye_distance[i])&&std::isfinite(camera.crop[i])&&std::isfinite(camera.controls[i]),"non-finite camera parameters");
            for(unsigned row=0;row<3;++row)require(std::isfinite(camera.view[row][i]),"non-finite view matrix");
            for(unsigned row=0;row<4;++row)require(std::isfinite(camera.projection[row][i]),"non-finite projection matrix");}
        require(camera.crop[0]>=0&&camera.crop[1]>=0&&camera.crop[2]>0&&camera.crop[3]>0&&
            camera.crop[0]+camera.crop[2]<=source_size.width&&camera.crop[1]+camera.crop[3]<=source_size.height,"camera crop outside source image");
        for(float value:camera.crop)require(value==std::floor(value),"camera crop must use whole pixels");
        require(camera.controls[0]>=0&&camera.controls[0]<=1&&camera.controls[1]>=0&&camera.controls[1]<=1&&camera.controls[2]>0&&
            camera.controls[3]>=0&&camera.eye_distance[3]>camera.controls[2],"invalid reflection controls");
        const auto* p=camera.projection;
        require(p[0][0]>0&&p[1][1]>0&&std::abs(p[0][1])+std::abs(p[0][2])+std::abs(p[0][3])+std::abs(p[1][0])+std::abs(p[1][2])+std::abs(p[1][3])<1e-6f&&
            p[3][0]==0&&p[3][1]==0&&p[3][2]==-1&&p[3][3]==0,"only symmetric perspective cameras are supported");
        for(unsigned row=0;row<3;++row)for(unsigned other=0;other<3;++other){
            float dot=0;for(unsigned k=0;k<3;++k)dot+=camera.view[row][k]*camera.view[other][k];
            require(std::abs(dot-float(row==other))<0.0001f,"view rotation is not orthonormal");}
        std::memcpy(camera_buffer.mapped,&camera,sizeof camera);
        VkDescriptorImageInfo image[3]={{sampler,source,source_layout},{VK_NULL_HANDLE,output,VK_IMAGE_LAYOUT_GENERAL},{sampler,depth?depth:source,depth?depth_layout:source_layout}};
        VkDescriptorBufferInfo buffer{camera_buffer.buffer,0,sizeof camera};
        VkWriteDescriptorSet writes[4]{};
        for(unsigned i=0;i<4;++i){writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[i].dstSet=color_set;writes[i].dstBinding=5+i;writes[i].descriptorCount=1;}
        writes[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[0].pImageInfo=&image[0];
        writes[1].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;writes[1].pImageInfo=&image[1];
        writes[2].descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;writes[2].pBufferInfo=&buffer;
        writes[3].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[3].pImageInfo=&image[2];
        RT(vkUpdateDescriptorSets)(device,4,writes,0,nullptr);
        RT(vkCmdBindPipeline)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,color_pipeline);
        RT(vkCmdBindDescriptorSets)(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&color_set,0,nullptr);
        RT(vkCmdDispatch)(cb,(output_size.width+7)/8,(output_size.height+7)/8,1);
    }
#undef RT
};
RayQueryReflections::RayQueryReflections(VkDevice device,PFN_vkGetDeviceProcAddr proc,
    const VkPhysicalDeviceMemoryProperties& memory,const VkPhysicalDeviceAccelerationStructurePropertiesKHR& limits,
    std::span<const uint32_t> shader,std::span<const RayQueryVertex> vertices,std::span<const uint32_t> indices,std::span<const uint32_t> color_shader,uint32_t reserved) {
    require(device&&proc,"missing Vulkan context");
    impl_=std::make_unique<Impl>(device,proc,memory,limits);impl_->initialize(shader,vertices,indices,color_shader,reserved);
}
RayQueryReflections::~RayQueryReflections() = default;
void RayQueryReflections::record_build(VkCommandBuffer cb){impl_->build(cb);}
void RayQueryReflections::replace_geometry(std::span<const RayQueryVertex> v,std::span<const uint32_t> i){impl_->replace(v,i);}
void RayQueryReflections::record_reflections(VkCommandBuffer cb,std::span<const ReflectionSample> s,float epsilon){impl_->trace(cb,s,epsilon);}
void RayQueryReflections::record_primary_reflections(VkCommandBuffer cb,std::span<const ReflectionSample> s,float epsilon){impl_->trace(cb,s,epsilon,true);}
void RayQueryReflections::record_color_reflections(VkCommandBuffer cb,const ReflectionCamera& camera,VkImageView source,VkSampler sampler,
    VkImageLayout layout,VkExtent2D source_size,VkImageView output,VkExtent2D output_size){impl_->color(cb,camera,source,sampler,layout,source_size,output,output_size);}
void RayQueryReflections::record_reflection_layer(VkCommandBuffer cb,const ReflectionCamera& camera,VkImageView source,VkSampler sampler,
    VkImageLayout layout,VkExtent2D source_size,VkImageView output,VkExtent2D output_size,VkImageView depth,VkImageLayout depth_layout){
    require(depth,"reflection layer needs raster depth");impl_->color(cb,camera,source,sampler,layout,source_size,output,output_size,depth,depth_layout);
}
std::vector<ReflectionHit> RayQueryReflections::read_hits()const {
    std::vector<ReflectionHit> out(impl_->sample_count);std::memcpy(out.data(),impl_->hits.mapped,out.size()*sizeof(ReflectionHit));return out;
}
uint64_t RayQueryReflections::allocated_bytes()const{return impl_->allocated;}
VkDescriptorBufferInfo RayQueryReflections::hit_buffer()const{return impl_->sample_count?VkDescriptorBufferInfo{impl_->hits.buffer,0,uint64_t(impl_->sample_count)*sizeof(ReflectionHit)}:VkDescriptorBufferInfo{};}
VkDescriptorBufferInfo RayQueryReflections::begin_gpu_geometry(){impl_->build_recorded=false;impl_->sample_count=0;return {impl_->vertices.buffer,0,uint64_t(impl_->vertex_capacity)*sizeof(RayQueryVertex)};}
std::vector<RayQueryVertex> RayQueryReflections::read_vertices()const{std::vector<RayQueryVertex> out(impl_->vertex_capacity);std::memcpy(out.data(),impl_->vertices.mapped,out.size()*sizeof(RayQueryVertex));return out;}
static_assert(sizeof(ReflectionSample)==48&&sizeof(ReflectionHit)==32&&sizeof(RayQueryVertex)==12&&sizeof(ReflectionCamera)==160);
} // namespace nx::nvn
