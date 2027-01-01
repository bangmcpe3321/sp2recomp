#include "reflection_native_vertex.h"
#include "reflection_vertex_feedback.h"
#include "reflection_vertex_capture.h"
#include "reflection_geometry_inputs.h"
#include "reflection_shader_contract.h"
#include "reflection_shader_words.h"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
namespace nx::nvn {
namespace {
void require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
void checked(VkResult r){require(r==VK_SUCCESS,"native vertex Vulkan allocation failed");}
bool native_vertex_uniform_binding(const DescriptorBinding& b){
    if(b.type!=DescriptorType::UniformBuffer||b.count!=1)return false;
    if(b.nvn.source==NvnSource::SupportBuffer)
        return b.set==0&&b.binding==0&&b.name=="support_buffer"&&b.nvn.bank==-1&&b.nvn.index==-1;
    return b.nvn.source==NvnSource::UniformBlock&&b.nvn.index>=0&&b.nvn.index<18&&b.nvn.bank==b.nvn.index+3;
}
// Keep this admission deliberately aligned with the independent CPU decoder.
uint32_t format_bytes(VkFormat f){switch(f){
case VK_FORMAT_R32G32B32_SFLOAT:return 12;
case VK_FORMAT_R32G32B32A32_SFLOAT:return 16;
case VK_FORMAT_R32G32_SFLOAT:return 8;
case VK_FORMAT_R32_SFLOAT:return 4;
case VK_FORMAT_A2B10G10R10_SNORM_PACK32:case VK_FORMAT_R8G8B8A8_SNORM:
case VK_FORMAT_R8G8B8A8_UNORM:case VK_FORMAT_R16G16_SFLOAT:return 4;
default:return 0;}}
}
struct ReflectionNativeVertex::Impl {
    struct Buffer {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped=nullptr;uint64_t bytes=0,allocation=0;};
    struct Blob {std::string name;std::vector<uint8_t> bytes;};
    VkDevice device=vk_device();PFN_vkGetDeviceProcAddr proc=vk_device_proc();
    Buffer outputs,world,status;uint64_t allocation=0,generation=0,untracked_generation=0;
    std::vector<VkDescriptorBufferInfo> readonly_inputs;
    VkCommandBuffer cb{};VkShaderModule module{};
    replay::BoundDrawSets sets{};replay::DrawInputs inputs{};Upload zero{};
    std::unique_ptr<ReflectionVertexCapture> capture;
    std::unique_ptr<ReflectionGeometryInputs> geometry;
    ReflectionGeometryInputParameters parameters{};ReflectionVertexCaptureDraw draw{};
    std::vector<Blob> blobs;std::string manifest;bool recorded=false,world_recorded=false;
    PFN_vkCmdBindVertexBuffers bind_vertex{};PFN_vkCmdBindIndexBuffer bind_index{};PFN_vkCmdPipelineBarrier barrier{};
    template<class T>T fn(const char* name){auto p=proc(device,name);require(bool(p),"native vertex function unavailable");return reinterpret_cast<T>(p);}
#define NV(name) fn<PFN_##name>(#name)
    ~Impl(){
        geometry.reset();capture.reset();if(module)NV(vkDestroyShaderModule)(device,module,nullptr);
        for(auto* b:{&outputs,&world,&status}){if(b->mapped)NV(vkUnmapMemory)(device,b->memory);if(b->buffer)NV(vkDestroyBuffer)(device,b->buffer,nullptr);if(b->memory)NV(vkFreeMemory)(device,b->memory,nullptr);}
    }
    void buffer(Buffer& b,uint64_t bytes,VkBufferUsageFlags usage){
        require(bytes&&bytes<=64ull<<20,"native vertex buffer bounds");b.bytes=bytes;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};ci.size=bytes;ci.usage=usage;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        checked(NV(vkCreateBuffer)(device,&ci,nullptr,&b.buffer));VkMemoryRequirements req{};NV(vkGetBufferMemoryRequirements)(device,b.buffer,&req);
        require(req.size<=(64ull<<20)-allocation,"native vertex total allocation exceeds 64 MiB");
        VkPhysicalDeviceMemoryProperties memory{};nx::vk::p_vkGetPhysicalDeviceMemoryProperties(vk_physical(),&memory);
        uint32_t type=UINT32_MAX;for(uint32_t n=0;n<memory.memoryTypeCount;++n)if((req.memoryTypeBits>>n&1)&&
            (memory.memoryTypes[n].propertyFlags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))==(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)){type=n;break;}
        require(type!=UINT32_MAX,"native vertex coherent memory unavailable");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type;
        checked(NV(vkAllocateMemory)(device,&ai,nullptr,&b.memory));allocation+=req.size;b.allocation=req.size;
        checked(NV(vkBindBufferMemory)(device,b.buffer,b.memory,0));checked(NV(vkMapMemory)(device,b.memory,0,VK_WHOLE_SIZE,0,&b.mapped));std::memset(b.mapped,0xff,bytes);
    }
    void blob(const std::string& name,const void* data,size_t size){
        uint64_t total=size;for(const auto& b:blobs)total+=b.bytes.size();require(total<=18ull<<20,"native vertex CPU provenance exceeds 18 MiB");
        auto* p=static_cast<const uint8_t*>(data);blobs.push_back({name,{p,p+size}});
    }
    static VkDescriptorBufferInfo info(const Buffer& b){return {b.buffer,0,b.bytes};}
    void validate_readonly_inputs(){
        require(generation==upload_overwrite_generation(),"native vertex upload overwritten; no receipt");
        require(untracked_generation==replay::written_untracked_count(),"native vertex untracked graphics storage requires byte-lifetime proof; no receipt");
        // Plain-sync uploads allocate monotonically until a guarded wrap. Storage
        // writers reuse only writable regions or allocate new slices, never these
        // readonly slices. Merges also allocate fresh slices. Check actual padded
        // native destinations, not the global count of unrelated storage binds.
        for(const auto& input:readonly_inputs){
            require(mapped_upload_bytes(input.buffer,input.offset,input.range),"native vertex input upload unavailable");
            require(!replay::written_upload_overlaps(input.buffer,input.offset,input.range),"native vertex input aliases GPU writable upload; no receipt");
        }
    }
    void prepare(VkCommandBuffer command,const replay::State& s,uint32_t mode,bool indexed,const Cmd& c,const ShaderInfo* vs,
                 const ProgramLayout& layout,const replay::DrawInputs& in,Upload z,std::span<const ReflectionNativeUniform> uniforms,uint64_t frame,uint64_t ordinal){
        require(vk_native_reflection_features(),"native vertex features not enabled");
        // Plain synchronous submission is the first proven lifetime contract.
        require(!async_gpu()&&!pipelined()&&!synchronous_chunks(),"native vertex diagnostic requires plain synchronous submission");
        require(!replay::written_separate(),"native vertex diagnostic requires tracked GPU writable ranges");
        require(!replay::written_untracked_present(),"native vertex earlier graphics storage requires byte-lifetime proof");
        require(vk_native_vertex_robustness(),"native vertex diagnostic requires bounded storage robustness2");
        require(upload_submit_unwrapped(),"native vertex upload already overwritten in this submission");generation=upload_overwrite_generation();
        untracked_generation=replay::written_untracked_count();
        require(mode==4&&indexed&&c.i[0]>0&&c.i[0]%3==0&&c.i[0]<=196608&&c.i[3]==1&&c.i[2]==0,"native vertex draw/instancing unsupported");
        require(vs&&vs->usable&&vs->stage==ShaderStage::Vertex,"native vertex shader unavailable");
        require(replay::bound_draw_sets(command,layout,sets),"native vertex actual bound descriptors unavailable");
        auto original=shader_words(vs);ShaderInfo temporary=*vs;temporary.spirv=original;
        for(const auto& b:vs->refl.bindings){
            require(native_vertex_uniform_binding(b),("native vertex uniform ABI source unsupported: set="+std::to_string(b.set)+" binding="+std::to_string(b.binding)+" source="+std::to_string(int(b.nvn.source))+" bank="+std::to_string(b.nvn.bank)+" index="+std::to_string(b.nvn.index)).c_str());
            if(b.nvn.source==NvnSource::UniformBlock){
                const auto& range=s.uniforms[0][b.nvn.index];const auto* source=replay::guest_bytes(range.address);
                require(source&&!replay::written_overlaps(source,range.size),"native vertex uniform has GPU-written provenance");
            }
            auto at=std::find_if(uniforms.begin(),uniforms.end(),[&](const auto& u){return u.set==b.set&&u.binding==b.binding;});
            require(at!=uniforms.end()&&!at->bytes.empty(),"native vertex actual uniform snapshot absent");
            require(at->source==b.nvn.source&&at->bank==b.nvn.bank&&at->index==b.nvn.index,"native vertex uniform snapshot ABI mismatch");
            if(b.nvn.source==NvnSource::SupportBuffer)require(at->bytes.size()==sizeof(SupportBuffer),"native vertex support buffer size unsupported");
            const auto* mapped=mapped_upload_bytes(at->native.buffer,at->native.offset,at->native.range);
            require(mapped&&at->native.range==at->bytes.size()&&!std::memcmp(mapped,at->bytes.data(),at->bytes.size()),"native vertex uniform changed before capture");
            readonly_inputs.push_back(at->native);
        }
        for(uint32_t n=0;n<std::min<size_t>(s.attribs.size(),16);++n)require(!vertex_int_kind(s.attribs[n].format),"native vertex integer input patch unsupported");
        bool patched=false;auto normalized=patched_spirv(&temporary,nullptr,0,&patched);auto before_clip=normalized;clip_z_module(&temporary,normalized);
        const bool clip_changed=normalized!=before_clip;
        auto feedback=reflection_vertex_feedback(normalized);require(feedback.supported,feedback.reason.c_str());
        require(feedback.outputs.size()<=32,"native vertex geometry stride exceeds 32 slots");
        blob("original.spv",original.data(),original.size()*4);blob("normalized.spv",normalized.data(),normalized.size()*4);blob("feedback.spv",feedback.words.data(),feedback.words.size()*4);
        draw.indices=uint32_t(c.i[0]);draw.vertex_offset=c.i[1];cb=command;inputs=in;zero=z;
        const uint32_t width=in.index_type==VK_INDEX_TYPE_UINT16?2:in.index_type==VK_INDEX_TYPE_UINT32?4:0;
        require(width&&in.index_bytes==uint64_t(draw.indices)*width,"native vertex index slice unsupported");
         auto* ib=mapped_upload_bytes(in.index.buffer,in.index.offset,in.index_bytes);auto* guest_index=replay::guest_bytes(c.a[0]);
         require(guest_index&&ib&&ib==in.index.ptr&&!replay::written_overlaps(guest_index,uint64_t(draw.indices)*index_size(c.mask)),"native vertex indices not readonly mapped input");
         readonly_inputs.push_back({in.index.buffer,in.index.offset,in.index_bytes});
        blob("indices.bin",ib,in.index_bytes);std::vector<uint32_t> entries;entries.reserve(draw.indices);
        for(uint32_t n=0;n<draw.indices;++n){uint32_t raw=0;std::memcpy(&raw,ib+uint64_t(n)*width,width);const int64_t shifted=int64_t(raw)+c.i[1];require(shifted>=0&&shifted<=UINT32_MAX,"native vertex base index overflow");entries.push_back(uint32_t(shifted));}
        std::vector<VkVertexInputAttributeDescription> attributes;std::vector<VkVertexInputBindingDescription> bindings;uint32_t used=0;bool use_zero=false;
         const char* selected=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER");
         require(selected&&std::strlen(selected)==16&&std::all_of(selected,selected+16,[](char x){return (x>='0'&&x<='9')||(x>='a'&&x<='f');}),"native vertex selected material hash invalid");
         std::ostringstream meta;meta.precision(9);meta<<"{\"version\":1,\"live_input\":true,\"validated\":false,\"fence_retired\":true,\"frame\":"<<frame<<",\"draw\":"<<ordinal<<",\"vs\":\""<<vs->hash<<"\",\"fs\":\""<<selected<<"\",\"clip_z_applied\":"<<(clip_changed?"true":"false")
             <<",\"indices\":"<<draw.indices<<",\"index_width\":"<<width<<",\"index_buffer\":"<<uint64_t(in.index.buffer)<<",\"index_offset\":"<<in.index.offset<<",\"base_vertex\":"<<c.i[1]<<",\"first_index\":0,\"instances\":1,\"first_instance\":0,\"stride\":"<<feedback.outputs.size()*16<<",\"slots\":[";
        for(size_t n=0;n<feedback.outputs.size();++n){if(n)meta<<',';meta<<feedback.outputs[n].location;if(feedback.outputs[n].location==UINT32_MAX)parameters.position_slot=uint32_t(n);}meta<<"],\"attributes\":[";
        bool comma=false;for(const auto& input:feedback.inputs){
            VkVertexInputAttributeDescription a{input.location,15,VK_FORMAT_R32G32B32A32_SFLOAT,0};uint32_t native_format=0;
            if(input.location<std::min<size_t>(s.attribs.size(),16)){const auto& va=s.attribs[input.location];auto f=vk_vertex_format(va.format);if(f!=VK_FORMAT_UNDEFINED&&va.stream<15){a.binding=va.stream;a.format=f;a.offset=va.offset;native_format=va.format;}}
            require(a.binding==15||native_format==0x22||native_format==0x2e||native_format==0x16||native_format==0x69||native_format==0x26||native_format==0x25||native_format==0x11,"native vertex native format not independently decodable");
            const auto bytes=format_bytes(a.format);require(bytes,"native vertex format not independently decodable");
            uint32_t stride=0;if(a.binding<15){require(a.binding<std::min<size_t>(s.streams.size(),16),"native vertex stream missing");const auto& stream=s.streams[a.binding];stride=stream.stride;
                require(!stream.divisor,"native vertex instance stream unsupported");used|=1u<<a.binding;
                for(auto entry:entries)require(uint64_t(entry)*stride+a.offset+bytes<=in.vertex_bytes[a.binding],"native vertex attribute exceeds actual upload slice");
            }else use_zero=true;
            attributes.push_back(a);if(comma)meta<<',';comma=true;meta<<"{\"location\":"<<a.location<<",\"binding\":"<<a.binding<<",\"vk_format\":"<<a.format<<",\"format\":"<<native_format<<",\"offset\":"<<a.offset<<",\"stride\":"<<stride<<'}';
        }meta<<"],\"streams\":[";comma=false;
        for(uint32_t n=0;n<15;++n)if(used>>n&1){require(in.used>>n&1,"native vertex stream was not bound");const auto& range=s.vertex_buffers[n];const auto* guest=replay::guest_bytes(range.address);
            const auto* bytes=mapped_upload_bytes(in.vertex[n].buffer,in.vertex[n].offset,in.vertex_bytes[n]);
             require(guest&&!replay::written_overlaps(guest,range.size)&&bytes&&bytes==in.vertex[n].ptr,"native vertex stream not readonly mapped input");
             readonly_inputs.push_back({in.vertex[n].buffer,in.vertex[n].offset,in.vertex_bytes[n]});
            const auto name="stream-"+std::to_string(n)+".bin";blob(name,bytes,in.vertex_bytes[n]);bindings.push_back({n,s.streams[n].stride,VK_VERTEX_INPUT_RATE_VERTEX});
            if(comma)meta<<',';comma=true;meta<<"{\"binding\":"<<n<<",\"file\":\""<<name<<"\",\"buffer\":"<<uint64_t(in.vertex[n].buffer)<<",\"offset\":"<<in.vertex[n].offset<<",\"bytes\":"<<in.vertex_bytes[n]<<'}';}
        if(use_zero){require(z.buffer&&z.ptr&&mapped_upload_bytes(z.buffer,z.offset,16)==z.ptr,"native vertex zero stream missing");readonly_inputs.push_back({z.buffer,z.offset,16});blob("stream-15.bin",z.ptr,16);bindings.push_back({15,0,VK_VERTEX_INPUT_RATE_INSTANCE});if(comma)meta<<',';meta<<"{\"binding\":15,\"file\":\"stream-15.bin\",\"buffer\":"<<uint64_t(z.buffer)<<",\"offset\":"<<z.offset<<",\"bytes\":16}";}
        meta<<"],\"uniforms\":[";comma=false;for(const auto& u:uniforms){const auto name="uniform-"+std::to_string(u.set)+"-"+std::to_string(u.binding)+".bin";blob(name,u.bytes.data(),u.bytes.size());if(comma)meta<<',';comma=true;
            meta<<"{\"set\":"<<u.set<<",\"binding\":"<<u.binding<<",\"source\":\""<<(u.source==NvnSource::SupportBuffer?"support_buffer":"uniform_block")<<"\",\"bank\":"<<u.bank<<",\"index\":"<<u.index<<",\"buffer\":"<<uint64_t(u.native.buffer)<<",\"offset\":"<<u.native.offset<<",\"file\":\""<<name<<"\",\"bytes\":"<<u.bytes.size()<<'}';}
        meta<<"],\"input_lifetime\":\"plain_sync_monotonic_upload_disjoint_padded_writers\",\"descriptor_sets\":[";for(unsigned n=0;n<4;++n){if(n)meta<<',';meta<<uint64_t(sets.sets[n]);}meta<<"],\"pipeline_layout\":"<<uint64_t(sets.layout)<<",\"dynamic_offsets\":[";for(uint32_t n=0;n<sets.count;++n){if(n)meta<<',';meta<<sets.offsets[n];}meta<<']';
        parameters.vertices=draw.indices;parameters.stride=uint32_t(feedback.outputs.size());
        const auto contract=reflection_shader_contract(original);
        auto camera=std::find_if(uniforms.begin(),uniforms.end(),[](const auto& u){return u.bank==3&&u.index==0;});auto model=std::find_if(uniforms.begin(),uniforms.end(),[](const auto& u){return u.bank==4&&u.index==1;});
        bool camera_ok=contract.matched&&camera!=uniforms.end()&&model!=uniforms.end()&&camera->bytes.size()>=176&&model->bytes.size()>=48;
        float vp[44]{};if(camera_ok){std::memcpy(vp,camera->bytes.data(),sizeof vp);for(float f:vp)camera_ok&=std::isfinite(f);
            const auto* p=vp+28;camera_ok&=p[0]>1e-6f&&p[5]>1e-6f&&p[12]==0&&p[13]==0&&p[14]==-1&&p[15]==0;
            for(unsigned n:{1u,2u,3u,4u,6u,7u,8u,9u,11u})camera_ok&=std::abs(p[n])<=1e-6f;
            for(unsigned r=0;r<3;++r)for(unsigned t=0;t<3;++t){double dot=0;for(unsigned k=0;k<3;++k)dot+=double(vp[r*4+k])*vp[t*4+k];camera_ok&=std::abs(dot-double(r==t))<=1e-4;}
        }
        buffer(outputs,uint64_t(draw.indices)*parameters.stride*16,VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        if(camera_ok){std::memcpy(parameters.view,vp,sizeof parameters.view);parameters.projection[0]=vp[28];parameters.projection[1]=vp[33];
            buffer(world,uint64_t(draw.indices)*12,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR);buffer(status,uint64_t(draw.indices)*4,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            geometry=std::make_unique<ReflectionGeometryInputs>(device,proc,reflection_shaders::geometry_inputs);}
        meta<<",\"world_supported\":"<<(camera_ok?"true":"false")<<",\"world_reason\":\""<<(camera_ok?"semantic MVP and symmetric orthonormal camera":"camera semantic/ABI/projection unsupported")<<"\",\"allocation_bytes\":"<<allocation;
        if(camera_ok){meta<<",\"view\":[";for(unsigned n=0;n<12;++n){if(n)meta<<',';meta<<vp[n];}meta<<"],\"projection_xy\":["<<vp[28]<<','<<vp[33]<<']';}meta<<'}';manifest=meta.str();
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};sm.codeSize=feedback.words.size()*4;sm.pCode=feedback.words.data();checked(NV(vkCreateShaderModule)(device,&sm,nullptr,&module));
        VkPhysicalDeviceTransformFeedbackPropertiesEXT limits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT};VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};properties.pNext=&limits;nx::vk::p_vkGetPhysicalDeviceProperties2(vk_physical(),&properties);
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};vi.vertexBindingDescriptionCount=uint32_t(bindings.size());vi.pVertexBindingDescriptions=bindings.data();vi.vertexAttributeDescriptionCount=uint32_t(attributes.size());vi.pVertexAttributeDescriptions=attributes.data();
        capture=std::make_unique<ReflectionVertexCapture>(device,proc,module,layout.layout,vi,limits,parameters.stride*16,true);
        bind_vertex=NV(vkCmdBindVertexBuffers);bind_index=NV(vkCmdBindIndexBuffer);barrier=NV(vkCmdPipelineBarrier);
        validate_readonly_inputs();
    }
    void record(){
        require(!recorded,"native vertex capture already recorded");validate_readonly_inputs();
        replay::rebind_draw_sets(sets);for(uint32_t n=0;n<15;++n)if(inputs.used>>n&1)bind_vertex(cb,n,1,&inputs.vertex[n].buffer,&inputs.vertex[n].offset);
        bind_vertex(cb,15,1,&zero.buffer,&zero.offset);bind_index(cb,inputs.index.buffer,inputs.index.offset,inputs.index_type);
        require(capture->record(cb,info(outputs),draw),"native vertex recording rejected");recorded=true;
        if(geometry){require(geometry->record(cb,parameters,info(outputs),info(world),info(status)),"native world recording rejected");world_recorded=true;}
        VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};ready.srcAccessMask=VK_ACCESS_TRANSFORM_FEEDBACK_WRITE_BIT_EXT|VK_ACCESS_SHADER_WRITE_BIT;ready.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        barrier(cb,VK_PIPELINE_STAGE_TRANSFORM_FEEDBACK_BIT_EXT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&ready,0,nullptr,0,nullptr);
    }
    void save(const std::string& directory){
        require(recorded&&(!geometry||world_recorded),"native vertex partial recording discarded");
        validate_readonly_inputs();
         namespace fs=std::filesystem;auto output=fs::u8path(directory);
         require(output.is_absolute(),"absolute native vertex capture path required");
         for(const auto& part:output)require(part!="..","native vertex capture traversal");
         for(auto at=output.parent_path();!at.empty();at=at.parent_path()){
             require(!fs::is_symlink(fs::symlink_status(at)),"linked native vertex capture path");
#ifdef _WIN32
             const auto attr=GetFileAttributesW(at.c_str());require(attr!=INVALID_FILE_ATTRIBUTES&&!(attr&FILE_ATTRIBUTE_REPARSE_POINT),"inaccessible/linked native vertex capture path");
#endif
             if(at==at.parent_path())break;
         }
         require(fs::create_directory(output),"native vertex output already exists");
         auto write=[&](const std::string& name,const void* data,size_t bytes){std::ofstream f(output/name,std::ios::binary);f.write(static_cast<const char*>(data),bytes);f.close();require(bool(f),"native vertex output write failed");};
        for(const auto& b:blobs)write(b.name,b.bytes.data(),b.bytes.size());write("outputs.bin",outputs.mapped,outputs.bytes);
        if(world_recorded){write("world.bin",world.mapped,world.bytes);write("status.bin",status.mapped,status.bytes);}
        // Receipt last. An incomplete directory must never be mistaken for proof.
        write("native-vertex.json",manifest.data(),manifest.size());
    }
#undef NV
};
ReflectionNativeVertex::ReflectionNativeVertex():impl_(std::make_unique<Impl>()){}
ReflectionNativeVertex::~ReflectionNativeVertex()=default;
void ReflectionNativeVertex::prepare(VkCommandBuffer cb,const replay::State& s,uint32_t mode,bool indexed,const Cmd& c,const ShaderInfo* vs,const ProgramLayout& l,const replay::DrawInputs& in,Upload z,std::span<const ReflectionNativeUniform> u,uint64_t f,uint64_t d){impl_->prepare(cb,s,mode,indexed,c,vs,l,in,z,u,f,d);}
void ReflectionNativeVertex::record(){impl_->record();}
VkCommandBuffer ReflectionNativeVertex::command_buffer()const{return impl_->cb;}
void ReflectionNativeVertex::save(const std::string& d){impl_->save(d);}
uint64_t ReflectionNativeVertex::allocated_bytes()const{return impl_->allocation;}
}
