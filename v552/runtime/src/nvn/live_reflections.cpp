#include "nvn_draw_state.h"
#include "live_reflections.h"
#include "reflection_geometry.h"
#include "reflection_overlay.h"
#include "reflection_shader_contract.h"
#include "reflection_scene_boundary.h"
#include "reflection_frame_resources.h"
#include "nvn_alpha_test.h"
#include "reflection_shader_words.h" // generated from project-owned shaders
#include "platform.h"
#ifdef _WIN32
#include <psapi.h>
#endif
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <map>
namespace nx::nvn {
namespace {
// ShaderInfo::hash is the existing immutable program identity. It is a memo
// key only: admission is established by parsing the shader, never a hash list.
struct Proof {bool vertex=false,fragment=false;};
std::map<std::string,Proof> program_proofs;
Proof proof(const ShaderInfo* shader){
    if(!shader||!shader->usable)return {};
    if(auto it=program_proofs.find(shader->hash);it!=program_proofs.end())return it->second;
    if(program_proofs.size()>=1024)return {};
    auto words=shader_words(shader);Proof p;
    if(shader->stage==ShaderStage::Vertex){
        p.vertex=reflection_shader_contract(words).matched;
        bool camera=false,model=false;
        for(const auto& b:shader->refl.bindings)if(b.nvn.source==NvnSource::UniformBlock||b.nvn.source==NvnSource::UniformAsStorage){
            if(b.nvn.bank==3&&b.nvn.index==0)camera=true;
            if(b.nvn.bank==4&&b.nvn.index==1)model=true;
        }
        p.vertex&=camera&&model;
    }
    if(shader->stage==ShaderStage::Fragment)p.fragment=reflection_fragment_has_full_coverage(words);
    program_proofs.emplace(shader->hash,p);return p;
}
struct LiveState {
    ReflectionGeometry geometry;
    ReflectionSceneBoundary boundary;
    ReflectionFrameResources resources;
    uint64_t frame=UINT64_MAX,depth_texture=0,scene_image=0,last_serial=0,rendered=0,skipped=0;
    VkFormat overlay_format=VK_FORMAT_UNDEFINED;
    bool applied=false,disabled=false,layer_ready=false;
    std::unique_ptr<RayQueryReflections> rays;
    std::unique_ptr<ReflectionOverlay> overlay;
    std::vector<RayQueryVertex> previous_vertices;std::vector<uint32_t> previous_indices;
    uint64_t scene_cpu_ns=0,scene_frames=0,as_builds=0,as_reuses=0;
    uint64_t last_present_ns=0,present_rendered=0,present_intervals=0,present_total_ns=0;
    std::array<uint64_t,1001> present_histogram{}; // 0.25 ms bins; final bin is >=250 ms
    uint64_t sampled_private_peak=0,sampled_working_peak=0,sampled_free_min=UINT64_MAX,memory_samples=0;
    uint64_t depth_draws=0,unsupported_vertex=0,coverage_dependent=0,unsupported_layout=0,admitted_draws=0;
    LiveState():geometry([](){const char* p=std::getenv("NX_RT_GEOMETRY_CACHE");return !(p&&p[0]=='0');}()){}
    void next_frame(){
        const auto now=g_frame.load();if(frame==now)return;
        resources.retire(frame_completed()); // nonblocking; unfinished work keeps its owners
        geometry.clear();boundary.clear();depth_texture=scene_image=0;applied=false;frame=now;
    }
};
LiveState& state(){static LiveState value;return value;}
bool dimensions(const GpuImage* image,uint32_t w,uint32_t h){return image&&image->image&&image->view&&image->width==w&&image->height==h&&image->levels==1&&image->layers==1&&image->depth==1&&image->view_type==VK_IMAGE_VIEW_TYPE_2D;}
uint64_t identity(const GpuImage* image){return image&&image->image&&!image->backing_released?uint64_t(image->image):0;}
ReflectionBoundaryImage boundary_image(const GpuImage* image){
    if(!identity(image)||!image->view||image->view_type!=VK_IMAGE_VIEW_TYPE_2D||image->aspect!=VK_IMAGE_ASPECT_COLOR_BIT)return {};
    return {identity(image),uint32_t(image->format),image->width,image->height,image->layers,image->levels,image->depth,1};
}
void fail(const std::exception& error){auto& s=state();s.disabled=true;log("RT reflections: disabled after error: %s; live resources retained until close/fence retirement",error.what());}
}
bool live_reflection_position_contract(const ShaderInfo* shader){return proof(shader).vertex;}
void live_reflections_observe(const replay::State& st,const Targets& targets,uint32_t mode,bool indexed,const Cmd& command,
    const ShaderInfo* vs,const ShaderInfo* fs,const replay::DrawInputs& uploaded,GpuImage* depth){
    if(!live_reflections_requested()||!vk_ray_queries()||async_gpu()||pipelined())return;
    auto& s=state();if(s.disabled)return;s.next_frame();
    try{
        // Unsupported geometry may still change the actual depth paired with
        // this HDR image. Invalidate that association instead of retaining an
        // earlier supported draw's depth through a later foreign pass.
        if((st.depth.depth_test||st.depth.depth_write)&&targets.color_count==1)
            s.boundary.producer(boundary_image(inspect_cached_image(targets.colors[0])),identity(depth),false);
        if(s.applied||!vs||!fs||!st.depth.depth_test||!st.depth.depth_write)return;
        ++s.depth_draws;
        if(!live_reflection_position_contract(vs)){++s.unsupported_vertex;return;}
        bool blend=false;for(unsigned i=0;i<targets.color_count&&i<8;++i)blend|=st.color.blend_enable[i]!=0;
        if(!proof(fs).fragment||alpha_function(st.color.alpha_test)!=8||st.alpha_to_coverage||blend||st.depth.stencil_test){++s.coverage_dependent;return;}
        if(mode!=4||!indexed||command.i[3]!=1||st.depth_near!=0||st.depth_far!=1||st.viewport[0]||st.viewport[1]||!st.has_viewport||st.attribs.empty()){++s.unsupported_layout;return;}
        const auto& a=st.attribs[0];if(a.format!=0x22||a.offset||a.stream>=15||a.stream>=st.streams.size()){++s.unsupported_layout;return;}
        if(st.streams[a.stream].stride!=12||st.streams[a.stream].divisor){++s.unsupported_layout;return;}
        const auto& vertex_range=st.vertex_buffers[a.stream];
        const uint32_t count=uint32_t(command.i[0]);
        if(!count||count%3||count>RayQueryReflections::max_triangles*3||vertex_range.size/12>RayQueryReflections::max_triangles*3ull)return;
        auto gpu_written=[&](const replay::Range& r){const auto* p=r.address?replay::guest_bytes(r.address):nullptr;return !p||replay::written_overlaps(p,r.size);};
        if(gpu_written(vertex_range)||gpu_written(st.uniforms[0][0])||gpu_written(st.uniforms[0][1])||
           gpu_written({command.a[0],uint64_t(count)*index_size(command.mask)}))return;
        if(st.uniforms[0][0].size<176||st.uniforms[0][1].size<48||!uploaded.vertex[a.stream].ptr||!uploaded.index.ptr)return;
        VkDescriptorBufferInfo view{},model{};
        if(!replay::copied_uniform_upload(vs,0,176,view)||!replay::copied_uniform_upload(vs,1,48,model))return;
        const auto* vbytes=mapped_upload_bytes(view.buffer,view.offset,176);const auto* mbytes=mapped_upload_bytes(model.buffer,model.offset,48);
        if(!vbytes||!mbytes)return;
        const uint32_t w=uint32_t(std::max(0,st.viewport[2])),h=uint32_t(std::max(0,st.viewport[3]));
        if(!dimensions(depth,w,h)||depth->format!=VK_FORMAT_D32_SFLOAT)return;
        const auto* color=targets.color_count==1?inspect_cached_image(targets.colors[0]):nullptr;
        const auto scene=boundary_image(color);
        if(!scene.identity||!ReflectionSceneBoundary::hdr(scene.format)||!dimensions(color,w,h))return;
        // One admitted camera/scene per frame. Do not combine another viewport's
        // geometry with this scene's depth. Native image handles survive aliases.
        if(s.scene_image&&s.scene_image!=scene.identity)return;
        const auto assembly_start=plat::monotonic_ns();
        std::vector<uint32_t> indices(count);const auto* bytes=uploaded.index.ptr;
        unsigned width=uploaded.index_type==VK_INDEX_TYPE_UINT16?2:uploaded.index_type==VK_INDEX_TYPE_UINT32?4:0;
        if(!width)return;
        for(uint32_t k=0;k<count;++k){uint32_t index=0;std::memcpy(&index,bytes+uint64_t(k)*width,width);
            const int64_t shifted=int64_t(index)+command.i[1];if(shifted<0||uint64_t(shifted)>=vertex_range.size/12)return;indices[k]=uint32_t(shifted);}
        float m[12],vp[44];std::memcpy(m,mbytes,sizeof m);std::memcpy(vp,vbytes,sizeof vp);
        const auto before=s.geometry.draws;
        const uint64_t hint=vertex_range.address*0x9e3779b97f4a7c15ull^command.a[0]^uint64_t(uint32_t(command.i[1]));
        if(s.geometry.append({reinterpret_cast<const RayQueryVertex*>(uploaded.vertex[a.stream].ptr),size_t(vertex_range.size/12)},indices,m,vp,w,h,hint)){
            s.boundary.producer(scene,identity(depth),true);s.scene_image=scene.identity;
            s.depth_texture=targets.depth;if(!before)++s.scene_frames;++s.admitted_draws;
        }
        s.scene_cpu_ns+=plat::monotonic_ns()-assembly_start;
    }catch(const std::exception& e){fail(e);}
}
void live_reflections_before(VkCommandBuffer cb,const replay::State& st,const Targets& targets,const ShaderInfo* vs,const ShaderInfo* fs){
    if(!live_reflections_requested()||!vk_ray_queries())return;
    auto& s=state();if(s.disabled)return;s.next_frame();
    if(s.applied||!vs||!fs||targets.color_count!=1||!s.depth_texture||!s.geometry.draws||s.geometry.exhausted||
        !proof(fs).fragment||alpha_function(st.color.alpha_test)!=8||st.alpha_to_coverage||(st.mask.mask[0]&7)!=7)return;
    const auto target=boundary_image(inspect_cached_image(targets.colors[0]));
    std::array<uint64_t,128> sampled{};if(replay::g_textures.resolved.size()>sampled.size())return;
    for(size_t n=0;n<replay::g_textures.resolved.size();++n)sampled[n]=identity(inspect_cached_image(replay::g_textures.resolved[n].texture));
    const bool complete=st.has_viewport&&st.viewport[0]==0&&st.viewport[1]==0&&st.viewport[2]==int32_t(target.width)&&st.viewport[3]==int32_t(target.height)&&
        (!st.has_scissor||(st.scissor[0]<=0&&st.scissor[1]<=0&&int64_t(st.scissor[0])+st.scissor[2]>=target.width&&int64_t(st.scissor[1])+st.scissor[3]>=target.height));
    auto* candidate=s.boundary.consumer(target,{sampled.data(),replay::g_textures.resolved.size()},st.depth.depth_test||st.depth.depth_write||st.depth.stencil_test,st.color.blend_enable[0]!=0,complete);
    if(!candidate||candidate->color.identity!=s.scene_image)return;
    // Resolve the source through this draw's current sampled descriptor, never a
    // stale guest attachment alias from an earlier pass or previous frame.
    uint64_t source=0;
    for(const auto& texture:replay::g_textures.resolved)if(identity(inspect_cached_image(texture.texture))==candidate->color.identity&&
        !texture.view.base_level&&!texture.view.min_layer&&texture.view.levels<=1&&texture.view.layers<=1&&!texture.shadow){source=texture.texture;break;}
    if(!source)return;
    s.applied=true;
    // The initial experiment supports the already-tested synchronous renderer.
    // Asynchronous modes need independent resource slots and remain raster-only.
    if(async_gpu()||pipelined()||(s.last_serial&&frame_completed()<s.last_serial)||!s.resources.begin(s.frame,frame_completed())){++s.skipped;return;}
    try{
        const auto w=s.geometry.width,h=s.geometry.height;
        auto* color=image_of(source);auto* depth=image_of(s.depth_texture);
        if(identity(color)!=candidate->color.identity||identity(depth)!=candidate->depth_identity||!dimensions(color,w,h)||!dimensions(depth,w,h)||!ReflectionSceneBoundary::hdr(uint32_t(color->format))||depth->format!=VK_FORMAT_D32_SFLOAT||
           color->layout==VK_IMAGE_LAYOUT_UNDEFINED||depth->layout==VK_IMAGE_LAYOUT_UNDEFINED||st.viewport[0]||st.viewport[1]||uint32_t(st.viewport[2])!=w||uint32_t(st.viewport[3])!=h){++s.skipped;return;}
        auto color_owner=reflection_image_owner(source,color),depth_owner=reflection_image_owner(s.depth_texture,depth);
        if(!s.resources.retain(identity(color),color->bytes,color_owner)||!s.resources.retain(identity(depth),depth->bytes,depth_owner)){++s.skipped;return;}
        draw_end_rendering(cb,6);
        if(s.overlay&&s.rendered){const auto passed=s.overlay->passing_samples();
            if(s.rendered<=3||s.rendered%600==0)log("RT reflections: previous fenced overlay passed %llu samples (non-precise query; not an FPS or visual-correctness result)",(unsigned long long)passed);
        }
        const char* quality=std::getenv("NX_RT_QUALITY");const bool balanced=quality&&!std::strcmp(quality,"balanced");
        const VkExtent2D layer_size=balanced?VkExtent2D{std::min(640u,w/2),std::min(360u,h/2)}:VkExtent2D{320,180};
        if(!s.rays||!s.overlay||s.overlay_format!=color->format||s.overlay->layer_size().width!=layer_size.width||s.overlay->layer_size().height!=layer_size.height){
            VkPhysicalDeviceMemoryProperties memory{};nx::vk::p_vkGetPhysicalDeviceMemoryProperties(vk_physical(),&memory);
            VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
            VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};p.pNext=&limits;nx::vk::p_vkGetPhysicalDeviceProperties2(vk_physical(),&p);
            // The preceding fence check covers the old pipeline, framebuffer,
            // descriptors and layer. Release it before allocating a replacement.
            s.overlay.reset();s.layer_ready=false;s.overlay_format=VK_FORMAT_UNDEFINED;
            s.overlay=std::make_unique<ReflectionOverlay>(vk_device(),vk_device_proc(),memory,reflection_shaders::overlay_vertex,reflection_shaders::overlay_fragment,color->format,layer_size);
            s.overlay_format=color->format;
            if(!s.rays)s.rays=std::make_unique<RayQueryReflections>(vk_device(),vk_device_proc(),memory,limits,reflection_shaders::rays,s.geometry.vertices,s.geometry.indices,reflection_shaders::layer,RayQueryReflections::max_triangles);
            if(s.rays->allocated_bytes()+s.overlay->allocated_bytes()>RayQueryReflections::memory_limit)throw std::runtime_error("combined reflection GPU memory exceeds 64 MiB");
            log("RT reflections: experimental static floors, %ux%u rays at native HDR-to-display boundary, source format %u; %llu combined GPU allocation bytes; depth-aware bilinear reconstruction, linear HDR blend; not complete material/scene coverage",layer_size.width,layer_size.height,unsigned(color->format),(unsigned long long)(s.rays->allocated_bytes()+s.overlay->allocated_bytes()));
        }
        const bool changed=s.previous_vertices.size()!=s.geometry.vertices.size()||s.previous_indices!=s.geometry.indices||
            (!s.previous_vertices.empty()&&std::memcmp(s.previous_vertices.data(),s.geometry.vertices.data(),s.geometry.vertices.size()*sizeof(RayQueryVertex)));
        s.last_serial=frame_pending_serial(); // protect every command below, including failure paths
        if(!s.resources.seal(s.last_serial))throw std::runtime_error("native reflection resource fence serial is invalid");
        if(changed){s.rays->replace_geometry(s.geometry.vertices,s.geometry.indices);s.rays->record_build(cb);s.previous_vertices=s.geometry.vertices;s.previous_indices=s.geometry.indices;++s.as_builds;}
        else ++s.as_reuses;
        transition(cb,*color,VK_IMAGE_LAYOUT_GENERAL);transition(cb,*depth,VK_IMAGE_LAYOUT_GENERAL);
        VkImageMemoryBarrier layer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};layer.srcAccessMask=s.layer_ready?VK_ACCESS_SHADER_READ_BIT:0;layer.dstAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
        layer.oldLayout=s.layer_ready?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_UNDEFINED;layer.newLayout=VK_IMAGE_LAYOUT_GENERAL;
        layer.srcQueueFamilyIndex=layer.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;layer.image=s.overlay->layer_image();layer.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        nx::vk::p_vkCmdPipelineBarrier(cb,s.layer_ready?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,0,nullptr,0,nullptr,1,&layer);s.layer_ready=true;
        s.rays->record_reflection_layer(cb,s.geometry.camera,color->view,s.overlay->sampler(),color->layout,{w,h},s.overlay->layer_view(),s.overlay->layer_size(),depth->view,depth->layout);
        s.overlay->record(cb,color->view,depth->view,depth->layout,{w,h},s.geometry.camera,s.geometry.camera.controls[0],0.0002f);
        pass_mark_written(0); // overlay changed graphics pipeline, descriptors and dynamic state
        ++s.rendered;
        if(s.rendered==1||s.rendered%600==0){
            log("RT reflections: frame %llu, %u static draws, %zu triangles, AS %s; %llu applied / %llu ineligible-busy frames",(unsigned long long)s.frame,s.geometry.draws,s.geometry.indices.size()/3,changed?"rebuilt":"reused",(unsigned long long)s.rendered,(unsigned long long)s.skipped);
            log("RT CPU assembly: %.3f ms/eligible scene frame (index decode, copied-model transforms and owned assembly); cache %llu hits / %llu misses, %zu retained bytes; AS %llu builds / %llu reused",
                s.scene_frames?double(s.scene_cpu_ns)/double(s.scene_frames)/1e6:0.,(unsigned long long)s.geometry.cache.hits,(unsigned long long)s.geometry.cache.misses,s.geometry.cache.retained_bytes,(unsigned long long)s.as_builds,(unsigned long long)s.as_reuses);
        }
    }catch(const std::exception& e){pass_mark_written(0);fail(e);}
}
void live_reflections_presented(uint64_t now){
    if(!live_reflections_requested())return;auto& s=state();
    if(s.rendered==s.present_rendered){s.last_present_ns=0;return;}s.present_rendered=s.rendered;
    if(s.last_present_ns&&now>s.last_present_ns){const auto delta=now-s.last_present_ns;
        ++s.present_intervals;s.present_total_ns+=delta;++s.present_histogram[std::min<uint64_t>(delta/250000,1000)];
    }
    s.last_present_ns=now;
#ifdef _WIN32
    if(s.rendered%60==0){
        PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof memory;
        if(K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof memory)){
            s.sampled_private_peak=std::max<uint64_t>(s.sampled_private_peak,memory.PrivateUsage);s.sampled_working_peak=std::max<uint64_t>(s.sampled_working_peak,memory.WorkingSetSize);++s.memory_samples;
        }
        MEMORYSTATUSEX system{};system.dwLength=sizeof system;
        if(GlobalMemoryStatusEx(&system))s.sampled_free_min=std::min<uint64_t>(s.sampled_free_min,system.ullAvailPhys);
    }
#endif
}
void live_reflections_shutdown(){
    if(!live_reflections_requested())return;auto& s=state();
    if(s.rays||s.overlay||s.resources.count()){
        s.disabled=true; // queued work after close must not recreate retired resources
        frame_wait_all();if(nx::vk::p_vkDeviceWaitIdle(vk_device())!=VK_SUCCESS)gpu_hung("reflection shutdown wait");
        log("RT reflections: close, %llu applied frames / %llu ineligible-busy; releasing fenced GPU resources",(unsigned long long)s.rendered,(unsigned long long)s.skipped);
        if(s.present_intervals&&s.present_total_ns){uint64_t seen=0,p95_bin=0,target=s.present_intervals-s.present_intervals/20;
            for(;p95_bin<s.present_histogram.size();++p95_bin){seen+=s.present_histogram[p95_bin];if(seen>=target)break;}
            log("RT stage presents: %llu consecutive applied-frame intervals, %.2f aggregate FPS, %.3f ms mean, p95 bin %.2f ms (0.25 ms bins; final bin >=250 ms); includes pause/camera variation, not simulation FPS or controlled A/B",
                (unsigned long long)s.present_intervals,1e9*double(s.present_intervals)/double(s.present_total_ns),double(s.present_total_ns)/double(s.present_intervals)/1e6,double(p95_bin)*0.25);
        }
        if(s.memory_samples)log("RT memory samples: %llu, sampled private commit peak %.3f GiB, sampled working-set peak %.3f GiB, sampled system-free minimum %.3f GiB; 60-applied-frame sampling may miss spikes",
            (unsigned long long)s.memory_samples,double(s.sampled_private_peak)/(1ull<<30),double(s.sampled_working_peak)/(1ull<<30),s.sampled_free_min==UINT64_MAX?-1.:double(s.sampled_free_min)/(1ull<<30));
        log("RT CPU assembly close: %.3f ms/eligible scene frame; cache %llu hits / %llu misses, %zu bytes, %llu evictions; AS %llu builds / %llu reused",
            s.scene_frames?double(s.scene_cpu_ns)/double(s.scene_frames)/1e6:0.,(unsigned long long)s.geometry.cache.hits,(unsigned long long)s.geometry.cache.misses,s.geometry.cache.retained_bytes,(unsigned long long)s.geometry.cache.evictions,(unsigned long long)s.as_builds,(unsigned long long)s.as_reuses);
        log("RT geometry coverage: %llu depth-writing draws, %llu admitted, %llu unsupported vertex contracts, %llu coverage-dependent/native-alpha/blended/stencil draws, %llu unsupported layouts; other camera/input/budget exclusions remain; this is not gamewide coverage",
            (unsigned long long)s.depth_draws,(unsigned long long)s.admitted_draws,(unsigned long long)s.unsupported_vertex,(unsigned long long)s.coverage_dependent,(unsigned long long)s.unsupported_layout);
        s.rays.reset();s.overlay.reset();s.previous_vertices.clear();s.previous_indices.clear();s.geometry.clear();s.geometry.cache.release();
        if(!s.resources.retire(frame_completed()))gpu_hung("reflection native image ownership retirement");
        program_proofs.clear();
    }
}
}
