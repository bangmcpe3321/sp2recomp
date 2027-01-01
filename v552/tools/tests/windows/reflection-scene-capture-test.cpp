#include "nvn/nvn_draw_state.h"
#include "nvn/reflection_scene_capture.h"
#include "nvn/reflection_native_vertex.h"
#include <nx/runtime.h>
#include <filesystem>
#include <fstream>
#include <cstdarg>
#include <cstdio>
#include <cstring>
namespace nx::vk {PFN_vkGetPhysicalDeviceMemoryProperties p_vkGetPhysicalDeviceMemoryProperties=nullptr;}
namespace nx {
std::atomic<uint64_t> g_frame{0};
void log(const char* format,...){va_list args;va_start(args,format);std::vprintf(format,args);std::puts("");va_end(args);}
namespace plat {uint64_t monotonic_ns(){return 123456789;}}
namespace nvn {
VkDevice vk_device(){std::abort();}
VkPhysicalDevice vk_physical(){std::abort();}
PFN_vkGetDeviceProcAddr vk_device_proc(){std::abort();}
const uint8_t* mapped_upload_bytes(VkBuffer,uint64_t,uint64_t){std::abort();}
bool inspect_sampled_view(const GpuImage&,VkImageView,VkImageViewCreateInfo&){std::abort();}
 unsigned snapshot_calls=0,pass_ends=0;
 bool samples_scope=false,query_open=false,pass_open_value=false;
 bool counter_samples_scope_active(){return samples_scope;}
 bool counter_occlusion_pass_active(VkCommandBuffer){return query_open;}
 bool pass_open(){return pass_open_value;}
 bool pass_open_any(){return pass_open_value;}
std::vector<uint8_t> texture_bytes(128,0x6b);
bool reflection_texture_source(uint64_t texture,ReflectionTextureSource& source){
    if(texture>=1000&&texture<1200){source={};source.bytes=texture_bytes.size();source.address=uint64_t(texture_bytes.data());source.width=1024;source.height=512;source.format=37;source.depth=1;source.levels=1;return true;}
    if(texture<100||texture>104)return false;source={};source.bytes=texture==104?3u<<20:texture_bytes.size();source.width=8;source.height=4;source.format=37;source.depth=1;source.levels=1;
    source.address=texture==102?1:texture==103?2:uint64_t(texture_bytes.data());return true;
}
const GpuImage* inspect_cached_image(uint64_t texture){
    static GpuImage images[2];auto& image=images[texture==3?1:0];
    image.image=VkImage(uintptr_t(texture));image.width=1280;image.height=720;image.format=VK_FORMAT_R8G8B8A8_UNORM;image.layout=VK_IMAGE_LAYOUT_GENERAL;
    return &image;
}
void draw_end_rendering(VkCommandBuffer,int){++pass_ends;}
unsigned native_prepares=0,native_records=0,native_invalidations=0;bool mock_native=false;
void pass_mark_written(uint32_t){if(!mock_native)std::abort();++native_invalidations;}
// Native mode mocks only the GPU component; production admission/placement runs.
struct ReflectionNativeVertex::Impl {VkCommandBuffer cb{};};
ReflectionNativeVertex::ReflectionNativeVertex(){if(!mock_native)std::abort();impl_=std::make_unique<Impl>();}
ReflectionNativeVertex::~ReflectionNativeVertex()=default;
void ReflectionNativeVertex::prepare(VkCommandBuffer cb,const replay::State&,uint32_t,bool,const Cmd&,const ShaderInfo*,const ProgramLayout&,const replay::DrawInputs&,Upload,std::span<const ReflectionNativeUniform>,uint64_t,uint64_t){impl_->cb=cb;++native_prepares;}
void ReflectionNativeVertex::record(){if(query_open||pass_open_value)std::abort();++native_records;}
VkCommandBuffer ReflectionNativeVertex::command_buffer()const{return impl_->cb;}
void ReflectionNativeVertex::save(const std::string&){std::abort();}
uint64_t ReflectionNativeVertex::allocated_bytes()const{return 0;}
bool debug_snapshot_to(VkCommandBuffer,GpuImage&,uint64_t draw,const std::string& directory,const std::string& name){
    if(draw!=2||directory.empty()||name.find("/pre-ui-1-")!=0)std::abort();++snapshot_calls;return true;
}
namespace replay {DrawTextures g_textures;
bool bound_texture_observation(size_t,const ShaderInfo*,uint32_t,uint32_t,GpuImage*&,VkDescriptorImageInfo&){std::abort();}
bool copied_buffer_observation(uint32_t,uint32_t,VkDescriptorBufferInfo&){std::abort();}
}
std::vector<uint32_t> shader_words(const ShaderInfo*){return {0x07230203,0x00010000,0,1,0};}
uint32_t index_size(uint32_t){return 4;}
namespace replay {
const uint8_t* guest_bytes(uint64_t p){return reinterpret_cast<const uint8_t*>(p);}
bool written_overlaps(const uint8_t* p,uint64_t){return uintptr_t(p)==2;}
}
}
}
int main(int argc,char** argv){
    if(argc!=3)return 2;namespace fs=std::filesystem;fs::path dir=fs::absolute(argv[1]);fs::create_directories(dir);
    _putenv_s("NX_RT_SCENE_CAPTURE_DIR",dir.string().c_str());std::ofstream(dir/"capture.request")<<"1\n";
    if(nx::nvn::reflection_scene_capture_present_due())return 3;
    nx::nvn::replay::State state;state.depth.depth_test=true;state.attribs.push_back({1,0,0});state.streams.push_back({12,0});
    nx::nvn::Targets targets;targets.color_count=1;targets.colors[0]=1;targets.depth=2;
    nx::nvn::Cmd command;command.i[0]=3;command.a[0]=1;
    std::vector<uint8_t> bytes(65536,0x5a);
    state.vertex_buffers[0]={uint64_t(bytes.data()),bytes.size()};
    state.uniforms[0][0]={uint64_t(bytes.data()),32};
    state.uniforms[0][1]={1,32}; // Unmapped address is skipped safely.
    state.uniforms[0][2]={2,32}; // GPU-written range is not misrepresented as CPU geometry.
    nx::nvn::ShaderInfo vertex,fragment;vertex.hash="0011223344556677";fragment.hash="8899aabbccddeeff";
    vertex.constants.assign(16,0x3c);
    for(unsigned i=0;i<3;++i){nx::nvn::DescriptorBinding binding;binding.nvn.source=nx::nvn::NvnSource::UniformBlock;binding.nvn.index=i;vertex.refl.bindings.push_back(binding);}
    vertex.refl.inputs.push_back({0});
    bool budget=std::string(argv[2])=="budget";
    if(!budget)for(unsigned i=100;i<105;++i){nx::nvn::replay::ResolvedTexture texture;texture.texture=i;nx::nvn::replay::g_textures.resolved.push_back(texture);}
    if(budget)for(unsigned i=0;i<15;++i){state.vertex_buffers[i]={uint64_t(bytes.data()),bytes.size()};
        if(i){state.attribs.push_back({1,0,i});vertex.refl.inputs.push_back({i});}}
    if(budget){nx::nvn::texture_bytes.resize(2u<<20,0x6b);nx::nvn::replay::g_textures.resolved.resize(1);}
    nx::g_frame=1;
    const std::string mode=argv[2];
    if(mode.rfind("native",0)==0){
        using namespace nx::nvn;mock_native=true;fragment.stage=ShaderStage::Fragment;
        _putenv_s("NX_RT_NATIVE_VERTEX_CAPTURE","1");_putenv_s("NX_RT_MATERIAL_CAPTURE_SHADER",fragment.hash.c_str());
        const VkCommandBuffer cb1=VkCommandBuffer(uintptr_t(1)),cb2=VkCommandBuffer(uintptr_t(2));
        reflection_scene_capture(state,targets,4,true,command,&vertex,&fragment);
        if(!reflection_scene_capture_material_wanted(&fragment))return 10;
        vertex.refl.bindings.clear();reflection_scene_capture_material_uniforms(&vertex,&fragment);
        ProgramLayout layout{};replay::DrawInputs inputs{};
        if(mode=="native"){
            samples_scope=query_open=pass_open_value=true;
            reflection_scene_capture_native_vertex(cb1,state,4,true,command,&vertex,&fragment,layout,inputs,{});
            if(native_prepares!=1||native_records||pass_ends||!query_open||!pass_open_value||!samples_scope)return 11;
            if(reflection_scene_capture_material_wanted(&fragment))return 12;
            // Model the renderer's natural pass end, not a diagnostic-forced split.
            query_open=false;pass_open_value=false;reflection_scene_capture_pass_ended(cb1);
            reflection_scene_capture_pass_ended(cb1);
            if(native_records!=1||native_invalidations!=1||pass_ends||!samples_scope)return 13;
            reflection_scene_capture_images_discard();
            if(reflection_scene_capture_images_pending())return 14;
            std::puts("PASS: open-pass/query native draw deferred once until natural query end; persistent scope and original pass unchanged; no GPU");return 0;
        }
        if(mode=="native-immediate"){
            samples_scope=true; // Persistent scope alone must not defer: no pass/query is open.
            reflection_scene_capture_native_vertex(cb1,state,4,true,command,&vertex,&fragment,layout,inputs,{});
            if(native_prepares!=1||native_records!=1||native_invalidations!=1||pass_ends||pass_open_value||query_open||!samples_scope)return 20;
            if(reflection_scene_capture_material_wanted(&fragment))return 21;
            // A later natural pass end must not record a second time.
            reflection_scene_capture_pass_ended(cb1);
            if(native_records!=1||native_invalidations!=1)return 22;
            reflection_scene_capture_images_discard();
            if(reflection_scene_capture_images_pending())return 23;
            std::puts("PASS: persistent samples scope without open pass records immediately outside pass; once only; no GPU");return 0;
        }
        if(mode=="native-mismatch"){
            samples_scope=query_open=pass_open_value=true;
            reflection_scene_capture_native_vertex(cb1,state,4,true,command,&vertex,&fragment,layout,inputs,{});
            if(native_prepares!=1||native_records||!reflection_scene_capture_images_pending())return 30;
            // Natural end closes query/pass, but a different command buffer must reject before commands.
            query_open=false;pass_open_value=false;reflection_scene_capture_pass_ended(cb2);
            if(native_records||native_invalidations)return 31;
            // The rejected boundary consumed the one deferred callback; it must not execute on the old CB later.
            reflection_scene_capture_pass_ended(cb1);
            if(native_records||native_invalidations)return 32;
            reflection_scene_capture_images_discard();
            if(reflection_scene_capture_images_pending())return 33;
            std::puts("PASS: mismatched pass-end CB rejected before commands; prepared CB never executed; no GPU");return 0;
        }
        if(mode=="native-inconsistent"){
            samples_scope=query_open=true;pass_open_value=false;
            reflection_scene_capture_native_vertex(cb1,state,4,true,command,&vertex,&fragment,layout,inputs,{});
            if(native_prepares||native_records||native_invalidations||pass_ends||reflection_scene_capture_images_pending())return 40;
            if(reflection_scene_capture_material_wanted(&fragment))return 41;
            std::puts("PASS: open query without open pass rejected before allocation/commands; no GPU");return 0;
        }
        return 2;
    }
    for(unsigned i=0;i<(budget?2100:3);++i){
        if(budget){std::memcpy(bytes.data(),&i,sizeof i);std::memcpy(nx::nvn::texture_bytes.data(),&i,sizeof i);nx::nvn::replay::g_textures.resolved[0].texture=1000+(i%200);}
        if(!budget){
            state.viewport[2]=1280;state.viewport[3]=720;
            if(i==1){vertex.hash="6e6fe9d4da9d01ad";fragment.hash="44d098b58b46b6a6";}
            if(i==2){vertex.hash="4740f03de1e5abdb";fragment.hash="1e9e134b1293ab98";state.depth.depth_test=false;targets.colors[0]=3;}
             if(i==2){
                 nx::nvn::samples_scope=true;
                 nx::nvn::reflection_scene_capture_before(VkCommandBuffer(uintptr_t(1)),state,targets,&vertex,&fragment);
                 nx::nvn::samples_scope=false;nx::nvn::query_open=true;
                 nx::nvn::reflection_scene_capture_before(VkCommandBuffer(uintptr_t(1)),state,targets,&vertex,&fragment);
                 nx::nvn::query_open=false;
                 if(nx::nvn::snapshot_calls||nx::nvn::pass_ends)return 7;
             }
             nx::nvn::reflection_scene_capture_before(VkCommandBuffer(uintptr_t(1)),state,targets,&vertex,&fragment);
            nx::nvn::reflection_scene_capture_before(VkCommandBuffer(uintptr_t(1)),state,targets,&vertex,&fragment);
        }
        nx::nvn::reflection_scene_capture(state,targets,3,true,command,&vertex,&fragment);
    }
    if(nx::nvn::snapshot_calls!=(budget?0u:2u)||nx::nvn::pass_ends!=(budget?0u:1u))return 6;
    nx::g_frame=2;nx::nvn::reflection_scene_capture(state,targets,3,true,command,&vertex,&fragment);
    auto present=nx::nvn::reflection_scene_capture_present_due();if(!present||std::string(present)!=dir.string())return 4;
    nx::nvn::reflection_scene_capture_present_saved();if(nx::nvn::reflection_scene_capture_present_due())return 5;
     nx::nvn::reflection_scene_capture_save();nx::nvn::reflection_scene_capture_save();
     nx::nvn::reflection_scene_capture_images_discard();
     if(nx::nvn::reflection_scene_capture_images_pending())return 8;
    std::puts("PASS: bounded CPU capture fixture; no Vulkan calls or gameplay");
}
