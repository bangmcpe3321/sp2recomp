#include "reflection_scene_capture.h"
#include "reflection_image_capture.h"
#include "reflection_native_vertex.h"
#include "nvn_draw_state.h"
#include "platform.h"
#include <nx/runtime.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <iomanip>
#include <unordered_map>
#include <algorithm>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif
namespace nx::nvn {
bool counter_occlusion_pass_active(VkCommandBuffer);
bool counter_samples_scope_active();
bool pass_open_any();
namespace {
struct Capture {
    struct Blob {std::string name;std::vector<uint8_t> bytes;};
    static constexpr uint64_t budget=16ull<<20;
    static constexpr uint64_t texture_budget=16ull<<20;
    std::string directory;
    uint64_t observed_frame=UINT64_MAX,frame=UINT64_MAX,bytes=0;
    bool complete=false,saved=false,present_saved=false;
    bool candidate_snapshots=false;
    uint64_t post_color=0;
    int32_t post_viewport[4]{};
    std::vector<std::string> draws;
    std::vector<Blob> blobs;
    std::vector<Blob> textures;
    uint64_t texture_bytes=0;
    struct TextureSnapshot {ReflectionTextureSource source;std::string file;};
    std::map<uint64_t,TextureSnapshot> texture_sources;
    std::unordered_map<uint64_t,std::vector<size_t>> blob_index;
    std::map<std::string,std::string> shaders;
    bool material_attempted=false;
    std::unique_ptr<ReflectionImageCapture> material_images;
    std::string material_output,material_manifest;
    std::vector<Blob> material_uniforms;
    std::string material_uniform_manifest;
    bool material_uniforms_ready=false;
    bool native_attempted=false,native_deferred=false;
    std::unique_ptr<ReflectionNativeVertex> native_vertex;
    std::vector<ReflectionNativeUniform> native_uniforms;
    std::string native_output;
    Capture(){
        const char* value=std::getenv("NX_RT_SCENE_CAPTURE_DIR");
        if(value&&*value){std::filesystem::path p=std::filesystem::u8path(value);
            bool plain=p.is_absolute();for(const auto& part:p)if(part=="..")plain=false;
            if(plain)directory=value;}
    }
    bool active(uint64_t current){
        if(directory.empty()||complete)return false;
        if(current!=observed_frame){
            observed_frame=current;
            if(frame!=UINT64_MAX&&current!=frame){complete=true;log("RT scene capture: retained %zu draws and %llu bytes; close normally to save",draws.size(),(unsigned long long)bytes);return false;}
            if(frame==UINT64_MAX){
                std::error_code error;
                if(std::filesystem::is_regular_file(std::filesystem::u8path(directory)/"capture.request",error)){
                    frame=current;log("RT scene capture: requested frame %llu; CPU inputs only, world-space semantics unverified",(unsigned long long)frame);
                }
            }
        }
        return frame==current&&draws.size()<2048;
    }
    std::string store(std::vector<uint8_t> data,const char* extension){
        if(data.empty())return "";
        uint64_t hash=14695981039346656037ull;
        for(auto byte:data)hash=(hash^byte)*1099511628211ull;
        auto found=blob_index.find(hash);
        if(found!=blob_index.end())for(auto index:found->second)
            if(blobs[index].bytes==data)return blobs[index].name;
        if(data.size()>budget-bytes)return "";
        std::string name="blob-"+std::to_string(blobs.size())+extension;bytes+=data.size();
        blob_index[hash].push_back(blobs.size());blobs.push_back({name,std::move(data)});return name;
    }
    std::string shader(const ShaderInfo* source){
        if(!source)return "";
        auto found=shaders.find(source->hash);if(found!=shaders.end())return found->second;
        if(shaders.size()>=128)return "";
        auto words=shader_words(source);std::vector<uint8_t> data(words.size()*4);
        if(!data.empty())std::memcpy(data.data(),words.data(),data.size());
        auto path=store(std::move(data),".spv");shaders.emplace(source->hash,path);return path;
    }
    void image_metadata(std::ostringstream& json,uint64_t texture){
        const auto* image=inspect_cached_image(texture);
        json<<"{\"texture\":\""<<std::hex<<texture<<"\",\"image_key\":\""<<uintptr_t(image)<<std::dec<<'\"';
        if(image)json<<",\"format\":"<<unsigned(image->format)<<",\"width\":"<<image->width<<",\"height\":"<<image->height
            <<",\"layers\":"<<image->layers<<",\"levels\":"<<image->levels<<",\"depth\":"<<image->depth<<",\"view_type\":"<<unsigned(image->view_type)<<",\"aspect\":"<<image->aspect<<",\"layout\":"<<unsigned(image->layout);
        json<<'}';
    }
    void texture_payload(std::ostringstream& json,uint64_t texture){
        ReflectionTextureSource source;
        if(!reflection_texture_source(texture,source)){json<<"{\"file\":\"\",\"reason\":\"not_readonly_cpu_backed_or_over_limit\"}";return;}
        std::string name;auto found=texture_sources.find(texture);
        if(found!=texture_sources.end()){name=found->second.file;source=found->second.source;}
        else if(texture_sources.size()<128){
            if(source.bytes&&source.bytes<=2ull<<20&&source.bytes<=texture_budget-texture_bytes&&source.address&&
               source.address<=UINT64_MAX-source.bytes&&!replay::written_overlaps(reinterpret_cast<const uint8_t*>(source.address),source.bytes)){
#ifdef _WIN32
                std::vector<uint8_t> data(size_t(source.bytes));SIZE_T copied=0;
                if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(source.address),data.data(),data.size(),&copied)&&copied==data.size()){
                    // Bounded exact-content dedup; no pointer/identity match is
                    // treated as proof of equal texture bytes.
                    for(const auto& blob:textures)if(blob.bytes==data){name=blob.name;break;}
                    if(name.empty()){name="texture-"+std::to_string(textures.size())+".bin";texture_bytes+=data.size();textures.push_back({name,std::move(data)});}
                }
#endif
            }
            texture_sources.emplace(texture,TextureSnapshot{source,name});
        }
        json<<"{\"file\":\""<<name<<"\",\"first_observation_only\":true,\"cpu_gpu_coherence_verified\":false,\"stored_bytes\":"<<source.bytes
            <<",\"format\":"<<source.format<<",\"width\":"<<source.width<<",\"height\":"<<source.height<<",\"depth\":"<<source.depth
            <<",\"levels\":"<<source.levels<<",\"target\":"<<source.target<<",\"flags\":"<<source.flags<<",\"stride\":"<<source.stride<<",\"block_height_gobs\":"<<source.block_height_gobs
            <<",\"pool_swizzle\":"<<source.pool_swizzle<<",\"swizzle\":["<<unsigned(source.swizzle[0])<<','<<unsigned(source.swizzle[1])<<','<<unsigned(source.swizzle[2])<<','<<unsigned(source.swizzle[3])<<"]}";
    }
    void before(VkCommandBuffer cb,const replay::State& state,const Targets& targets,const ShaderInfo* vertex,const ShaderInfo* fragment){
        if(!active(g_frame.load())||candidate_snapshots||!post_color||!vertex||!fragment||state.depth.depth_test||
            vertex->hash!="4740f03de1e5abdb"||fragment->hash!="1e9e134b1293ab98"||
            std::memcmp(state.viewport,post_viewport,sizeof post_viewport))return;
        if(counter_samples_scope_active()||counter_occlusion_pass_active(cb))return;
        candidate_snapshots=true;
        // These hashes describe an observed UI transition, not a general rule
        // for other stages. Save both surfaces to verify their real contents.
        draw_end_rendering(cb,6);
        unsigned copied=0;
        const uint64_t colors[]={post_color,targets.colors[0]};
        for(unsigned i=0;i<2;++i)if(colors[i]&&(i==0||colors[i]!=colors[0])){
            auto* image=const_cast<GpuImage*>(inspect_cached_image(colors[i]));
            if(!image||!image->image||image->layout==VK_IMAGE_LAYOUT_UNDEFINED||!(image->aspect&VK_IMAGE_ASPECT_COLOR_BIT)||
                uint64_t(image->width)*image->height>1920ull*1080||image->layers!=1||image->depth!=1)continue;
            const std::string name="/pre-ui-"+std::to_string(frame)+(i?"-ui-target.ppm":"-post-color.ppm");
            if(debug_snapshot_to(cb,*image,draws.size(),directory,name))++copied;
        }
        log("RT scene capture: recorded %u candidate pre-UI color surfaces; visibility/material semantics unverified",copied);
    }
    void range(std::ostringstream& json,const char* role,unsigned stage,unsigned slot,const replay::Range& range,uint64_t limit){
        const uint64_t size=std::min(range.size,limit);
        const uint8_t* source=range.address?replay::guest_bytes(range.address):nullptr;
        bool gpu=source&&size&&replay::written_overlaps(source,size);
        std::string file;
#ifdef _WIN32
        if(source&&size&&!gpu){
            std::vector<uint8_t> data(size);SIZE_T copied=0;
            if(ReadProcessMemory(GetCurrentProcess(),source,data.data(),data.size(),&copied)&&copied==data.size())file=store(std::move(data),".bin");
        }
#endif
        json<<"{\"role\":\""<<role<<"\",\"stage\":"<<stage<<",\"slot\":"<<slot
            <<",\"address\":\""<<std::hex<<range.address<<std::dec<<"\",\"declared_bytes\":"<<range.size
            <<",\"requested_bytes\":"<<size<<",\"gpu_written\":"<<(gpu?"true":"false")<<",\"file\":\""<<file<<"\"}";
    }
    void draw(const replay::State& state,const Targets& targets,uint32_t mode,bool indexed,const Cmd& command,
              const ShaderInfo* vertex,const ShaderInfo* fragment){
        const auto current=g_frame.load();
        if(!active(current)||!targets.colors[0])return;
        std::ostringstream json;json<<"{\"draw\":"<<draws.size()<<",\"frame\":"<<current<<",\"mode\":"<<mode<<",\"indexed\":"<<(indexed?"true":"false");
        json<<",\"vs\":\""<<(vertex?vertex->hash:"")<<"\",\"fs\":\""<<(fragment?fragment->hash:"")<<"\"";
        json<<",\"vs_file\":\""<<shader(vertex)<<"\",\"fs_file\":\""<<shader(fragment)<<"\"";
        auto constants=[&](const ShaderInfo* shader){return shader&&shader->constants.size()<=65536?store(shader->constants,".constants.bin"):std::string();};
        json<<",\"vs_constants_file\":\""<<constants(vertex)<<"\",\"fs_constants_file\":\""<<constants(fragment)<<'\"';
        json<<",\"color\":\""<<std::hex<<targets.colors[0]<<"\",\"depth\":\""<<targets.depth<<std::dec<<"\"";
        json<<",\"depth_test\":"<<(state.depth.depth_test?"true":"false")<<",\"depth_write\":"<<(state.depth.depth_write?"true":"false");
        json<<",\"fragment_bindings\":[";
        if(fragment)for(size_t i=0;i<fragment->refl.bindings.size();++i){
            if(i)json<<',';const auto& b=fragment->refl.bindings[i];
            json<<"{\"set\":"<<b.set<<",\"binding\":"<<b.binding<<",\"type\":"<<uint32_t(b.type)
                <<",\"source\":"<<uint32_t(b.nvn.source)<<",\"index\":"<<b.nvn.index<<",\"bank\":"<<b.nvn.bank<<",\"word\":"<<b.nvn.word<<'}';
        }
        json<<']';
        json<<",\"fragment_outputs\":[";
        if(fragment)for(size_t i=0;i<fragment->refl.outputs.size();++i){if(i)json<<',';json<<fragment->refl.outputs[i].location;}
        json<<"],\"color_targets\":[";
        for(unsigned i=0;i<targets.color_count&&i<8;++i){if(i)json<<',';json<<'\"'<<std::hex<<targets.colors[i]<<std::dec<<'\"';}
        json<<"],\"target_images\":[";
        for(unsigned i=0;i<targets.color_count&&i<8;++i){if(i)json<<',';image_metadata(json,targets.colors[i]);}
        json<<"],\"depth_image\":";image_metadata(json,targets.depth);
        bool blending=false;for(unsigned n=0;n<targets.color_count&&n<8;++n)blending|=state.color.blend_enable[n]!=0;
        json<<",\"stencil_test\":"<<(state.depth.stencil_test?"true":"false")<<",\"blending\":"<<(blending?"true":"false");
        json<<",\"alpha_test\":"<<state.color.alpha_test<<",\"alpha_to_coverage\":"<<(state.alpha_to_coverage?"true":"false")<<",\"color_mask\":"<<unsigned(state.mask.mask[0]);
        json<<",\"has_scissor\":"<<(state.has_scissor?"true":"false")<<",\"scissor\":["<<state.scissor[0]<<','<<state.scissor[1]<<','<<state.scissor[2]<<','<<state.scissor[3]<<']';
        json<<",\"textures\":[";
        for(size_t i=0;i<replay::g_textures.resolved.size()&&i<64;++i){
            if(i)json<<',';const auto& texture=replay::g_textures.resolved[i];
            json<<"{\"slot\":"<<i<<",\"texture\":\""<<std::hex<<texture.texture<<std::dec<<"\",\"format\":"<<texture.view.format
                <<",\"mip\":"<<texture.view.base_level<<",\"layer\":"<<texture.view.min_layer<<",\"shadow\":"<<(texture.shadow?"true":"false")<<",\"image\":";
            image_metadata(json,texture.texture);
            if(i<replay::g_textures.bindings.size()){const auto& [shader,binding]=replay::g_textures.bindings[i];
                if(shader&&binding)json<<",\"shader\":\""<<shader->hash<<"\",\"set\":"<<binding->set<<",\"binding\":"<<binding->binding;
            }
            const auto& sampler=texture.sampler;
            json<<",\"sampler\":{\"min_filter\":"<<sampler.min_filter<<",\"mag_filter\":"<<sampler.mag_filter<<",\"wrap\":["<<sampler.wrap[0]<<','<<sampler.wrap[1]<<','<<sampler.wrap[2]
                <<"],\"lod_min\":"<<sampler.lod_min<<",\"lod_max\":"<<sampler.lod_max<<",\"lod_bias\":"<<sampler.lod_bias<<",\"anisotropy\":"<<sampler.max_anisotropy
                <<",\"compare_mode\":"<<sampler.compare_mode<<",\"compare_func\":"<<sampler.compare_func<<",\"reduction\":"<<sampler.reduction<<",\"border\":["<<sampler.border[0]<<','<<sampler.border[1]<<','<<sampler.border[2]<<','<<sampler.border[3]<<"]}";
            json<<",\"source\":";texture_payload(json,texture.texture);json<<'}';
        }
        json<<']';
        json<<",\"command_mask\":"<<unsigned(command.mask)<<",\"command_i\":["<<command.i[0]<<','<<command.i[1]<<','<<command.i[2]<<','<<command.i[3]<<']';
        json<<",\"viewport\":["<<state.viewport[0]<<','<<state.viewport[1]<<','<<state.viewport[2]<<','<<state.viewport[3]<<']';
        json<<",\"attributes\":[";
        for(size_t n=0;n<state.attribs.size();++n){if(n)json<<',';const auto& a=state.attribs[n];json<<"{\"location\":"<<n<<",\"format\":"<<a.format<<",\"offset\":"<<a.offset<<",\"stream\":"<<a.stream<<'}';}
        json<<"],\"streams\":[";
        for(size_t n=0;n<state.streams.size();++n){if(n)json<<',';json<<"{\"slot\":"<<n<<",\"stride\":"<<state.streams[n].stride<<",\"divisor\":"<<state.streams[n].divisor<<'}';}
        json<<"],\"ranges\":[";bool comma=false;
        bool uniforms[2][18]{};uint32_t used_streams=0;
        const ShaderInfo* stages[]={vertex,fragment};
        for(unsigned stage=0;stage<2;++stage)if(stages[stage])for(const auto& b:stages[stage]->refl.bindings){
            if((b.nvn.source==NvnSource::UniformBlock||b.nvn.source==NvnSource::UniformAsStorage||b.nvn.source==NvnSource::HandleInUniform)&&b.nvn.index>=0&&b.nvn.index<18)
                uniforms[stage][b.nvn.index]=true;
        }
        if(vertex)for(const auto& in:vertex->refl.inputs)
            if(in.location<state.attribs.size()&&state.attribs[in.location].stream<15)used_streams|=1u<<state.attribs[in.location].stream;
        for(unsigned stage=0;stage<2;++stage)for(unsigned slot=0;slot<18;++slot)if(uniforms[stage][slot]&&state.uniforms[stage][slot].size){
            if(comma)json<<',';comma=true;range(json,"uniform",stage,slot,state.uniforms[stage][slot],16384);}
        for(unsigned slot=0;slot<15;++slot)if((used_streams>>slot&1)&&state.vertex_buffers[slot].size){
            if(comma)json<<',';comma=true;range(json,"vertex",0,slot,state.vertex_buffers[slot],65536);}
        if(indexed){if(comma)json<<',';const uint64_t count=uint32_t(command.i[0]);
            uint64_t size=count*index_size(command.mask);range(json,"index",0,command.mask,{command.a[0],size},65536);}
        json<<"]}";draws.push_back(json.str());
        if(vertex&&fragment&&vertex->hash=="6e6fe9d4da9d01ad"&&fragment->hash=="44d098b58b46b6a6"){
            post_color=targets.colors[0];std::memcpy(post_viewport,state.viewport,sizeof post_viewport);
        }
    }
    bool material_wanted(const ShaderInfo* shader)const{
        const char* selected=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER");
         const char* native=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");
         const bool native_on=native&&std::strcmp(native,"1")==0;
         return (native_on?!native_attempted:!counter_samples_scope_active())&&!directory.empty()&&!material_attempted&&!complete&&frame==g_frame.load()&&shader&&shader->stage==ShaderStage::Fragment&&selected&&shader->hash==selected;
    }
    void uniforms(const ShaderInfo* vertex,const ShaderInfo* fragment){
        if(!material_wanted(fragment))return;
        native_uniforms.clear();
        const char* native=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");const bool native_on=native&&std::strcmp(native,"1")==0;
        std::map<std::pair<uint32_t,uint32_t>,size_t> seen;std::vector<Blob> blobs;std::ostringstream metadata;uint64_t total=0;metadata<<'[';bool comma=false;
        for(auto* shader:{vertex,fragment})if(shader)for(const auto& binding:shader->refl.bindings){
            if(binding.type!=DescriptorType::UniformBuffer)continue;
            VkDescriptorBufferInfo info{};if(!replay::copied_buffer_observation(binding.set,binding.binding,info)||!info.range||info.range>65536||info.range>(1ull<<20)-total)
                throw std::runtime_error("material uniform descriptor absent/reused/oversized");
            auto* bytes=mapped_upload_bytes(info.buffer,info.offset,info.range);if(!bytes)throw std::runtime_error("material uniform is not a current mapped CPU upload");
            auto key=std::pair{binding.set,binding.binding};auto [at,inserted]=seen.emplace(key,blobs.size());
            if(native_on&&shader==vertex)native_uniforms.push_back({binding.set,binding.binding,binding.nvn.bank,binding.nvn.index,info,{bytes,bytes+info.range},binding.nvn.source});
            if(inserted){const auto name="uniform-"+std::to_string(binding.set)+"-"+std::to_string(binding.binding)+".bin";blobs.push_back({name,{bytes,bytes+info.range}});total+=info.range;}
            else if(blobs[at->second].bytes.size()!=info.range||std::memcmp(blobs[at->second].bytes.data(),bytes,info.range))throw std::runtime_error("shared material uniform descriptor differs");
            if(comma)metadata<<',';comma=true;metadata<<"{\"stage\":"<<(shader==vertex?0:1)<<",\"set\":"<<binding.set<<",\"binding\":"<<binding.binding<<",\"file\":\""<<blobs[at->second].name<<"\",\"bytes\":"<<info.range<<'}';
        }metadata<<']';material_uniforms=std::move(blobs);material_uniform_manifest=metadata.str();material_uniforms_ready=true;
    }
    void material(VkCommandBuffer cb,const Targets& targets,const ShaderInfo* fragment){
        const char* selected=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER");
        if(directory.empty()||material_attempted||complete||frame!=g_frame.load()||draws.empty()||!fragment||!selected||fragment->hash!=selected)return;
        if(std::strlen(selected)!=16||!std::all_of(selected,selected+16,[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');}))return;
         if(counter_samples_scope_active()||counter_occlusion_pass_active(cb)){
             log("RT material capture: skipped active samples scope; query semantics preserved");return;}
         material_attempted=true;
        if(!material_uniforms_ready)throw std::runtime_error("material uniform snapshot missing");
        for(const auto& binding:fragment->refl.bindings)if(binding.type!=DescriptorType::UniformBuffer&&binding.type!=DescriptorType::CombinedImageSampler)
            throw std::runtime_error("material storage/other resource requires a separate capture path");
        std::vector<ReflectionImageSource> sources;std::map<VkImage,size_t> distinct;
        std::ostringstream metadata;metadata<<"{\"frame\":"<<frame<<",\"draw\":"<<draws.size()-1<<",\"fs\":\""<<fragment->hash<<"\",\"captured_after_draw\":true,\"bindings\":[";bool comma=false;
        for(size_t n=0;n<replay::g_textures.bindings.size();++n){
            const auto& [shader,binding]=replay::g_textures.bindings[n];if(shader!=fragment)continue;
            if(!binding||n>=replay::g_textures.resolved.size())throw std::runtime_error("material binding metadata missing");
            GpuImage* image=nullptr;VkDescriptorImageInfo info{};
            if(!replay::bound_texture_observation(n,shader,binding->set,binding->binding,image,info))throw std::runtime_error("material descriptor observation unavailable");
            const auto& r=replay::g_textures.resolved[n];
            if(comma)metadata<<',';comma=true;metadata<<"{\"set\":"<<binding->set<<",\"binding\":"<<binding->binding<<",\"dummy\":"<<(image?"false":"true")<<",\"shadow\":"<<(r.shadow?"true":"false");
            if(image){
                if(!image->image||info.imageLayout!=image->layout||image->paging_create.sType!=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO)throw std::runtime_error("material image state unavailable");
                if(image->paging_create.imageType!=VK_IMAGE_TYPE_2D)throw std::runtime_error("material image must be two-dimensional storage");
                VkImageViewCreateInfo actual{};if(!inspect_sampled_view(*image,info.imageView,actual))throw std::runtime_error("material native view metadata unavailable");
                for(unsigned k=0;k<targets.color_count&&k<8;++k){auto* target=inspect_cached_image(targets.colors[k]);if(target&&target->image==image->image)throw std::runtime_error("material feedback image cannot be captured after draw");}
                auto* depth=inspect_cached_image(targets.depth);if(depth&&depth->image==image->image)throw std::runtime_error("material depth feedback cannot be captured after draw");
                auto [at,inserted]=distinct.emplace(image->image,sources.size());if(inserted){const auto& ci=image->paging_create;
                    sources.push_back({image->image,image->format,image->aspect,image->layout,ci.usage,ci.samples,image->width,image->height,image->depth,image->levels,image->layers});}
                metadata<<",\"image\":"<<at->second<<",\"native_swizzle\":["<<image->swizzle.r<<','<<image->swizzle.g<<','<<image->swizzle.b<<','<<image->swizzle.a<<']';
                const auto& sub=actual.subresourceRange;
                metadata<<",\"actual_view\":{\"type\":"<<actual.viewType<<",\"format\":"<<actual.format<<",\"components\":["<<actual.components.r<<','<<actual.components.g<<','<<actual.components.b<<','<<actual.components.a
                    <<"],\"aspect\":"<<sub.aspectMask<<",\"base_level\":"<<sub.baseMipLevel<<",\"levels\":"<<sub.levelCount<<",\"min_layer\":"<<sub.baseArrayLayer<<",\"layers\":"<<sub.layerCount<<'}';
            }
            metadata<<",\"view\":{\"format\":"<<r.view.format<<",\"base_level\":"<<r.view.base_level<<",\"levels\":"<<r.view.levels<<",\"min_layer\":"<<r.view.min_layer<<",\"layers\":"<<r.view.layers<<",\"swizzle\":"<<r.view.swizzle<<",\"has_swizzle\":"<<(r.view.has_swizzle?"true":"false")<<"}}";
        }metadata<<"],\"uniforms\":"<<material_uniform_manifest<<",\"samplers_in_scene_draw\":true,\"dummy_magenta\":"<<(std::getenv("NX_DUMMY_MAGENTA")?"true":"false")<<"}\n";
        VkPhysicalDeviceMemoryProperties memory{};nx::vk::p_vkGetPhysicalDeviceMemoryProperties(vk_physical(),&memory);
        auto images=std::make_unique<ReflectionImageCapture>(vk_device(),vk_device_proc(),memory);
        if(!images->prepare(sources))throw std::runtime_error("material image input/allocation rejected (64 MiB total cap)");
        material_output=(std::filesystem::u8path(directory)/("material-frame-"+std::to_string(frame)+"-draw-"+std::to_string(draws.size()-1)+"-"+std::to_string(plat::monotonic_ns()))).string();
        material_manifest=metadata.str();
        // Own before the first recorded reference, including partial failures.
        material_images=std::move(images);draw_end_rendering(cb,6);
        if(!material_images->record(cb))throw std::runtime_error("material image recording rejected");
        log("RT material capture: recorded %zu actual bound images, %llu allocated bytes; source layouts restored; awaiting full submission fence",sources.size(),(unsigned long long)material_images->allocated_bytes());
    }
     void native_write(){
         if(!native_vertex)return;
         auto owner=std::move(native_vertex); // full fence confirmed by caller, including exceptions
         native_uniforms.clear();owner->save(native_output);
         log("RT native vertex: fenced diagnostic saved at %s; independent checker still required",native_output.c_str());
     }
     void images_write(){
         if(!material_images)return;
         // Called only after the complete submission fence. Partial recording and
         // file I/O failure must release owners too, without publishing a receipt.
         struct Cleanup { Capture& c; ~Cleanup(){c.material_images.reset();c.material_uniforms.clear();c.material_uniform_manifest.clear();} } cleanup{*this};
         if(!material_images->pending())return;
        const bool saved=material_images->save_and_release(material_output);
        if(saved){for(const auto& blob:material_uniforms){std::ofstream file(std::filesystem::u8path(material_output)/blob.name,std::ios::binary);file.write(reinterpret_cast<const char*>(blob.bytes.data()),blob.bytes.size());if(!file)throw std::runtime_error("material uniform save failed");}
            std::ofstream file(std::filesystem::u8path(material_output)/"bindings.json");file<<material_manifest;
            log("RT material capture: %s at %s",file?"fenced images and binding manifest saved":"binding manifest save failed",material_output.c_str());}
        else log("RT material capture: fenced output save failed; allocations released");
        material_images.reset();material_uniforms.clear();material_uniform_manifest.clear();
    }
    void save(){
        if(saved||directory.empty()||frame==UINT64_MAX)return;saved=true;
        namespace fs=std::filesystem;auto parent=fs::u8path(directory);fs::create_directories(parent);
        for(auto at=parent;!at.empty();at=at.parent_path()){
            if(fs::is_symlink(fs::symlink_status(at)))throw std::runtime_error("linked RT capture directory");
#ifdef _WIN32
            auto attributes=GetFileAttributesW(at.c_str());if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("inaccessible/linked RT capture directory");
#endif
            if(at==at.parent_path())break;
        }
        auto output=parent/("frame-"+std::to_string(frame)+"-"+std::to_string(plat::monotonic_ns()));
        if(!fs::create_directory(output))throw std::runtime_error("RT capture output exists");
        for(const auto& blob:blobs){std::ofstream file(output/blob.name,std::ios::binary);file.write(reinterpret_cast<const char*>(blob.bytes.data()),blob.bytes.size());if(!file)throw std::runtime_error("RT blob save failed");}
        for(const auto& blob:textures){std::ofstream file(output/blob.name,std::ios::binary);file.write(reinterpret_cast<const char*>(blob.bytes.data()),blob.bytes.size());if(!file)throw std::runtime_error("RT texture save failed");}
        std::ofstream file(output/"scene.json");file<<"{\"version\":1,\"world_geometry_verified\":false,\"frame\":"<<frame<<",\"captured_bytes\":"<<bytes<<",\"texture_payload_bytes\":"<<texture_bytes<<",\"draws\":[";
        for(size_t n=0;n<draws.size();++n){if(n)file<<',';file<<draws[n];}file<<"]}\n";
        if(!file)throw std::runtime_error("RT scene metadata save failed");
        log("RT scene capture: saved %zu draws, %llu buffer/shader bytes, %llu readonly texture bytes at %s",draws.size(),(unsigned long long)bytes,(unsigned long long)texture_bytes,output.string().c_str());
        blobs.clear();blob_index.clear();draws.clear();
        textures.clear();texture_sources.clear();
    }
};
Capture& capture(){static Capture value;return value;}
}
void reflection_scene_capture(const replay::State& s,const Targets& t,uint32_t mode,bool indexed,const Cmd& c,const ShaderInfo* vs,const ShaderInfo* fs){
    static const bool on=[] {const char* p=std::getenv("NX_RT_SCENE_CAPTURE_DIR");return p&&*p;}();
    if(on)try{capture().draw(s,t,mode,indexed,c,vs,fs);}catch(const std::exception& e){log("RT scene capture: %s",e.what());}
}
void reflection_scene_capture_before(VkCommandBuffer cb,const replay::State& s,const Targets& t,const ShaderInfo* vs,const ShaderInfo* fs){
    static const bool on=[] {const char* p=std::getenv("NX_RT_SCENE_CAPTURE_DIR");return p&&*p;}();
    if(on)try{capture().before(cb,s,t,vs,fs);}catch(const std::exception& e){log("RT pre-UI capture: %s",e.what());}
}
void reflection_scene_capture_save(){try{capture().save();}catch(const std::exception& e){log("RT scene capture save failed: %s",e.what());}}
void reflection_scene_capture_material(VkCommandBuffer cb,const Targets& t,const ShaderInfo* fs){
    static const bool on=[] {const char* p=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER");return p&&*p;}();
    if(on)try{capture().material(cb,t,fs);}catch(const std::exception& e){log("RT material capture: %s",e.what());}
}
bool reflection_scene_capture_material_wanted(const ShaderInfo* shader){
    static const bool on=[] {const char* p=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER");return p&&*p;}();return on&&capture().material_wanted(shader);
}
void reflection_scene_capture_material_uniforms(const ShaderInfo* vs,const ShaderInfo* fs){
    if(!reflection_scene_capture_material_wanted(fs))return;
    try{capture().uniforms(vs,fs);}catch(const std::exception& e){capture().material_attempted=true;log("RT material uniform capture: %s",e.what());}
}
bool reflection_scene_capture_images_pending(){
    static const bool on=[] {const char* p=std::getenv("NX_RT_MATERIAL_CAPTURE_SHADER");return p&&*p;}();
    return on&&(bool(capture().material_images)||bool(capture().native_vertex));
}
void reflection_scene_capture_images_write(){if(reflection_scene_capture_images_pending()){
    try{capture().native_write();}catch(const std::exception& e){log("RT native vertex capture write: %s",e.what());}
    try{capture().images_write();}catch(const std::exception& e){log("RT material capture write: %s",e.what());}
}}
void reflection_scene_capture_images_discard(){auto& c=capture();c.native_vertex.reset();c.native_uniforms.clear();c.material_images.reset();c.material_uniforms.clear();c.material_uniform_manifest.clear();}
void reflection_scene_capture_native_vertex(VkCommandBuffer cb,const replay::State& s,uint32_t mode,bool indexed,const Cmd& command,const ShaderInfo* vs,const ShaderInfo* fs,const ProgramLayout& layout,const replay::DrawInputs& in,Upload zero){
    static const bool on=[] {const char* p=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");return p&&std::strcmp(p,"1")==0;}();
    if(!on||!reflection_scene_capture_material_wanted(fs))return;
    auto& c=capture();if(c.native_attempted||c.draws.empty())return;
    c.native_attempted=true;
    try{
        // An open samples query without an open pass has no valid natural
        // boundary; reject it before allocation or any recorded command.
        if(counter_occlusion_pass_active(cb)&&!pass_open_any())
            throw std::runtime_error("native vertex samples query is open without an open render pass");
        auto owner=std::make_unique<ReflectionNativeVertex>();
        owner->prepare(cb,s,mode,indexed,command,vs,layout,in,zero,c.native_uniforms,c.frame,c.draws.size()-1);
        c.native_output=(std::filesystem::u8path(c.directory)/("native-vertex-frame-"+std::to_string(c.frame)+"-draw-"+std::to_string(c.draws.size()-1)+"-"+std::to_string(plat::monotonic_ns()))).string();
        c.native_vertex=std::move(owner); // before any foreign GPU command, even a partial failure
        // Defer only for an actual open original pass/query, never for a
        // persistent samples scope that currently has no pass open.
        if(pass_open_any()||counter_occlusion_pass_active(cb)){
            c.native_deferred=true;
            log("RT native vertex: prepared selected draw; waiting for natural pass end without splitting samples queries");return;
        }
        // No original pass/query is open now: record immediately without splitting anything.
        struct Invalidate {~Invalidate(){pass_mark_written(0);}} invalidate;
        c.native_vertex->record();
        log("RT native vertex: one selected draw recorded, %llu allocation bytes; awaiting full submission fence",(unsigned long long)c.native_vertex->allocated_bytes());
    }catch(const std::exception& e){log("RT native vertex: skipped/failed: %s",e.what());}
}
void reflection_scene_capture_pass_ended(VkCommandBuffer cb){
    static const bool on=[] {const char* p=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");return p&&std::strcmp(p,"1")==0;}();
    if(!on)return;
    auto& c=capture();if(!c.native_vertex||!c.native_deferred)return;
    // Do not record twice when later passes end. The owner remains pending until
    // the full submission fence, including record failures.
    c.native_deferred=false;
    try{
        // Bind commands only to the prepared command buffer; a boundary for any
        // other CB/state must not execute commands on the stale prepared CB.
        if(!cb||c.native_vertex->command_buffer()!=cb)
            throw std::runtime_error("native capture pass-end command buffer does not match prepared command buffer");
        if(pass_open_any())throw std::runtime_error("native capture boundary still inside a render pass");
        if(counter_occlusion_pass_active(cb))throw std::runtime_error("native capture boundary still has an open samples query");
        struct Invalidate {~Invalidate(){pass_mark_written(0);}} invalidate;
        c.native_vertex->record();
        log("RT native vertex: recorded at natural pass end outside original samples query; awaiting full submission fence");
    }catch(const std::exception& e){log("RT native vertex: deferred recording skipped/failed: %s",e.what());}
}
const char* reflection_scene_capture_present_due(){
    static const bool on=[] {const char* p=std::getenv("NX_RT_SCENE_CAPTURE_DIR");return p&&*p;}();
    if(!on)return nullptr;
    auto& state=capture();
    return state.frame!=UINT64_MAX&&!state.present_saved?state.directory.c_str():nullptr;
}
void reflection_scene_capture_present_saved(){capture().present_saved=true;}
} // namespace nx::nvn
