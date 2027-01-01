"""Emit a no-GPU differential fixture of the actual buffer builder, resolver and binder."""
import argparse
from pathlib import Path
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--emit',type=Path,required=True)
args=parser.parse_args()
root=Path(__file__).resolve().parents[3]
s=(root/'runtime/src/nvn/nvn_sets.cpp').read_text()
state=(root/'runtime/src/nvn/nvn_draw_state.cpp').read_text()
assert state.count('prepared_buffer_bind_range(')==4, 'Both direct and deferred uniform/storage commands must track revisions'
for case in ('case Cmd::BindProgram:', 'case Cmd::SetViewport:'):
    block=state[state.index(case):state.index('break;',state.index(case))]
    assert 'prepared_buffer_bindings_changed()' in block,case
dedup=(root/'runtime/src/nvn/nvn_dedup.cpp').read_text()
shaders=(root/'runtime/src/nvn/nvn_shaders.cpp').read_text()
shader_h=(root/'runtime/src/nvn/nvn_shaders.h').read_text()
draw_h=(root/'runtime/src/nvn/nvn_draw_state.h').read_text()
def function(text,anchor):
    assert text.count(anchor)==1,anchor
    a=text.index(anchor);b=text.index('{',a)+1;n=1
    while n:n+=(text[b]=='{')-(text[b]=='}');b+=1
    return text[a:b]
code=r'''
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <source_location>
#include <string>
#include <utility>
#include <vector>
#include "descriptor_input_memo.h"
#include "upload_cache_epoch.h"
#include "prepared_buffer_bindings.h"
#include "buffer_range_fastpath.h"
#include "compact_uniform_upload.h"
using namespace nx::nvn;
using VkCommandBuffer=uint64_t;using VkDescriptorSet=uint64_t;using VkDescriptorSetLayout=uint64_t;
using VkDescriptorType=uint32_t;using VkPipelineBindPoint=uint32_t;using VkPipelineLayout=uint64_t;
constexpr uint32_t VK_PIPELINE_BIND_POINT_GRAPHICS=0;
constexpr uint64_t VK_NULL_HANDLE=0;
constexpr uint32_t VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET=1,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC=8;
constexpr uint32_t VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL=1,VK_IMAGE_LAYOUT_GENERAL=2,VK_IMAGE_ASPECT_COLOR_BIT=1;
struct VkDescriptorBufferInfo{uint64_t buffer=0,offset=0,range=0;};
struct VkDescriptorImageInfo{uint64_t sampler=0,imageView=0;uint32_t imageLayout=0;};
struct VkWriteDescriptorSet{uint32_t sType=0;uint64_t dstSet=0;uint32_t dstBinding=0,dstArrayElement=0,descriptorCount=0,descriptorType=0;const VkDescriptorImageInfo* pImageInfo=nullptr;const VkDescriptorBufferInfo* pBufferInfo=nullptr;};
enum class ShaderStage{Vertex,Fragment,Geometry,TessControl,TessEval,Compute};
enum class NvnSource{SupportBuffer,ConstantData,UniformBlock,UniformAsStorage,StorageBuffer,DriverConstants,ImageBinding,Other};
struct DescriptorBinding{uint32_t set=0,binding=0,count=1,type=6;struct{NvnSource source=NvnSource::UniformBlock;int index=0;} nvn;struct{bool depth=false;} image;std::string name="fixture";};
struct ShaderInfo{ShaderStage stage=ShaderStage::Vertex;std::vector<uint8_t> constants;std::string hash="fixture";uint64_t indexed=0,written_storage=0;bool masks_known=false;struct{std::vector<DescriptorBinding> bindings;}refl;};
struct DescriptorType{static constexpr uint32_t StorageBuffer=7;};
uint32_t alpha_reference_bits(){return 0;}uint64_t compact_uniform_alignment(){return 0;}
bool rt_requested=false;bool live_reflections_requested(){return rt_requested;}
bool reflection_scene_capture_material_wanted(const ShaderInfo*){return false;}
bool live_reflection_position_contract(const ShaderInfo* shader){return shader&&shader->hash=="98c7b4140a6058fe";} // fixture classification; semantic proof tested separately
using TexBindings=std::vector<std::pair<const ShaderInfo*,const DescriptorBinding*>>;
struct ProgramLayout{uint64_t layout=3,sets[4]={10,11,12,13},dynamic=0;struct{TexBindings buffers,storage_buffers,images,textures;} bindings;};
struct Range{uint64_t address=0,size=0;};
constexpr int kStages=6;
struct State{uint64_t program=1;Range uniforms[6][18]{},storage[6][16]{};bool has_viewport=true;int32_t viewport[4]={0,0,1280,720};uint64_t images[6][16]{};} g_state;
int api_stage(ShaderStage s){return int(s);}
uint64_t dynamic_uniform_bindings(const ShaderInfo* s){return s->indexed;}
uint64_t written_storage_bindings(const ShaderInfo*){return 0;}
uint64_t t_replay_mark=1,resource_epoch=1;
uint64_t current_epoch(){return resource_epoch;}
bool slow=false,pending=false;
constexpr unsigned kSlowUploads=1,kSlowScratch=2,kSlowEmptySets=4;
bool draw_slow(unsigned mask){return slow&&mask;}
bool written_ranges_present(){return pending;}
bool written_separate(){return false;}
void written_count_bind(){}
void written_count_untracked(){}
std::vector<VkDescriptorBufferInfo> graphics_storage;
void written_track_storage(VkDescriptorBufferInfo info){graphics_storage.push_back(info);}
bool written_overlaps(const uint8_t*,uint64_t){return pending;}
enum class CpuReplayStage{ConstantBlockLookup,BufferPrepare,DescriptorResolve,Descriptors,DriverCommands,DescriptorUpdate,DescriptorBind};
struct CpuReplayScope{explicit CpuReplayScope(CpuReplayStage){}};
namespace nx{struct Frame{uint64_t load(){return 1;}}g_frame;}
unsigned logs=0;template<typename... T>void log(const char*,T...){++logs;}
std::array<std::array<uint8_t,4096>,32> guest{};
unsigned mapping=0;
const uint8_t* guest_bytes(uint64_t address){return address&&address<=16?guest[(address-1+mapping)%32].data():nullptr;}
struct Upload{uint64_t buffer=0,offset=0;uint8_t* ptr=nullptr;};
struct WriteBack{uint8_t* from;uint8_t* to;uint64_t bytes;};
constexpr size_t ring_size=16<<20;
std::vector<uint8_t> ring(ring_size);
uint64_t cursor=0,original_prepares=0;
using UploadKey=std::tuple<const uint8_t*,uint64_t,uint64_t>;
std::map<UploadKey,Upload> uploads;
void clear_uploads(){uploads.clear();descriptor_input_barrier();upload_cache_barrier();}
Upload upload_alloc(uint64_t n,uint64_t align){
    uint64_t at=(cursor+align-1)&~(align-1);
    if(at+n>ring.size()){clear_uploads();at=0;}
    assert(at+n<=ring.size());cursor=at+n;return {1,at,ring.data()+at};
}
uint64_t upload_bytes_used(){return cursor;}
Upload dedup_upload(const uint8_t* p,uint64_t bytes,uint64_t padded,uint64_t align){
    UploadKey key{p,bytes,padded};auto it=uploads.find(key);if(it!=uploads.end())return it->second;
    auto u=upload_alloc(padded,align);std::memset(u.ptr,0,padded);if(p&&bytes)std::memcpy(u.ptr,p,bytes);
    uploads[key]=u;return u;
}
Upload read_upload(VkCommandBuffer,const uint8_t* p,uint64_t n,uint64_t padded,uint64_t align){++original_prepares;if(!pending)return dedup_upload(p,n,padded,align);auto u=upload_alloc(padded,align);std::memset(u.ptr,0x6d,padded);return u;}
Upload written_bind(VkCommandBuffer cb,const uint8_t* p,uint64_t n,uint64_t padded){return read_upload(cb,p,n,padded,256);}
struct SamplerInfo{uint32_t compare_mode=0,compare_func=0;};struct ViewInfo{};
struct GpuImage{uint32_t layout=1,aspect=1;};GpuImage sampled_image;
struct ResolvedTexture{uint64_t texture=1,vk_sampler=1;SamplerInfo sampler;ViewInfo view;bool shadow=false;};
struct DrawTextures{TexBindings bindings;std::vector<ResolvedTexture> resolved;} g_textures;
uint64_t texture_calls=0,storage_image_calls=0,update_calls=0,bind_calls=0,next_set=20;
bool image_invalidates=false;
uint64_t sampled_view(VkCommandBuffer,uint64_t texture,const decltype(DescriptorBinding::image)&,const ViewInfo*,uint32_t* layout,GpuImage** image){++texture_calls;if(image_invalidates){clear_uploads();image_invalidates=false;}*layout=sampled_image.layout;*image=&sampled_image;return texture+100;}
uint64_t dummy_view(VkCommandBuffer,const decltype(DescriptorBinding::image)&){++texture_calls;return 99;}
uint64_t sampler_for(const SamplerInfo&,bool){return 1;}
GpuImage* image_of(uint64_t){return &sampled_image;}
uint64_t storage_view(VkCommandBuffer,uint64_t,const decltype(DescriptorBinding::image)&,const ViewInfo*){++texture_calls;++storage_image_calls;return 88;}
void texture_for(uint64_t,uint64_t& t,SamplerInfo&,ViewInfo*){t=1;}
VkDescriptorSet descriptor_set(VkDescriptorSetLayout){return ++next_set;}
void p_vkUpdateDescriptorSets(uint64_t,uint32_t,const VkWriteDescriptorSet*,uint32_t,const void*);
void p_vkCmdBindDescriptorSets(VkCommandBuffer,VkPipelineBindPoint,uint64_t,uint32_t,uint32_t,const VkDescriptorSet*,uint32_t,const uint32_t*);
uint64_t vk_device(){return 1;}
uint64_t g_sets_skipped=0;
void handles_reset(){}
''' + function(draw_h,'struct BoundDrawSets {')+';\nBoundDrawSets g_bound_draw_sets;\n'+function(s,'void bind_descriptor_runs(')+'\n'+function(s,'bool bound_draw_sets(')+'\n'+function(s,'void rebind_draw_sets(')+'\n'+function(shader_h,'struct SupportBuffer {')+';\nvoid support_buffer_set_viewport(SupportBuffer&,float,float,bool=false);\n'+function(shaders,'SupportBuffer support_buffer_defaults()')+'\n'+function(shaders,'void support_buffer_set_viewport(')+'\n'+function(dedup,'std::array<uint8_t, 0x1000> driver_constants(')+'\n'+s[s.index('struct SupportBlock {'):s.index('// The sets being built:')]+'\n'+s[s.index('struct SetWrite {'):s.index('\n}  // namespace\n\nstd::vector<WriteBack>&')]+ '\n'+function(s,'void build_sets(')+'\n'+function(s,'bool copied_uniform_upload(')+'\n'+function(s,'bool copied_buffer_observation(')+'\n'+function(s,'bool bound_texture_observation(')+'\n'+function(s,'void bind_sets(')+'\n'+function(s,'void sets_begin_submit()')+r'''
struct BoundValue{VkDescriptorBufferInfo buffer;VkDescriptorImageInfo image;uint32_t type=0;bool is_buffer=false;};
std::map<uint64_t,std::map<uint32_t,BoundValue>> descriptors;
std::array<uint64_t,4> bound_sets{};std::array<uint32_t,64> bound_offsets{};unsigned bound_count=0;
void p_vkUpdateDescriptorSets(uint64_t,uint32_t count,const VkWriteDescriptorSet* writes,uint32_t,const void*){
    ++update_calls;for(unsigned i=0;i<count;++i){auto& o=descriptors[writes[i].dstSet][writes[i].dstBinding];o.type=writes[i].descriptorType;o.is_buffer=writes[i].pBufferInfo;
        if(o.is_buffer)o.buffer=*writes[i].pBufferInfo;else o.image=*writes[i].pImageInfo;}
}
void p_vkCmdBindDescriptorSets(VkCommandBuffer,VkPipelineBindPoint,uint64_t,uint32_t first,uint32_t count,const VkDescriptorSet* sets,uint32_t noff,const uint32_t* offsets){
    ++bind_calls;for(unsigned i=0;i<count;++i)bound_sets[first+i]=sets[i];if(first==0){bound_count=noff;std::copy_n(offsets,noff,bound_offsets.begin());}
}
uint64_t digest=1469598103934665603ull,checks=0,draws=0;
void hash(uint64_t x){for(int i=0;i<8;++i){digest=(digest^uint8_t(x))*1099511628211ull;x>>=8;}}
void check(bool ok,std::source_location where=std::source_location::current()){++checks;if(!ok){std::fprintf(stderr,"FAIL check %llu line %u\n",(unsigned long long)checks,where.line());std::abort();}}
void draw(const std::vector<const ShaderInfo*>& stages,ProgramLayout& layout){
    build_sets(1,stages,layout);
    for(auto [shader,b]:layout.bindings.buffers){VkDescriptorBufferInfo copied;check(copied_buffer_observation(b->set,b->binding,copied)==!g_sets.reused_buffer_sets);}
    {GpuImage* image=nullptr;VkDescriptorImageInfo info;check(!bound_texture_observation(0,stages.back(),2,0,image,info));}
    if(rt_requested){
        VkDescriptorBufferInfo copied;check(!g_sets.reused_buffer_sets);check(copied_uniform_upload(stages[0],0,176,copied));
        check(copied.buffer!=0&&copied.offset==g_sets.dynamic_offset[1]&&copied.range>=256);
        check(!copied_uniform_upload(stages[0],17,16,copied));check(!copied_uniform_upload(stages[0],0,UINT64_MAX,copied));
        g_sets.reused_buffer_sets=true;check(!copied_uniform_upload(stages[0],0,16,copied));g_sets.reused_buffer_sets=false;
    }
    // Model begin_rendering changing the sampled target layout after build_sets.
    sampled_image.layout=sampled_image.layout==1?2:1;
    bound_sets={};bound_offsets={};bound_count=0;
    bind_sets(1,0,layout);++draws;
    if(const char* native=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");native&&std::strcmp(native,"1")==0){
        BoundDrawSets snapshot;check(bound_draw_sets(1,layout,snapshot));check(!bound_draw_sets(2,layout,snapshot));
        auto expected_sets=bound_sets;auto expected_offsets=bound_offsets;auto expected_count=bound_count;
        bound_sets={};bound_offsets={};bound_count=0;rebind_draw_sets(snapshot);
        check(bound_sets==expected_sets&&bound_offsets==expected_offsets&&bound_count==expected_count);
    }
    {VkDescriptorBufferInfo copied;check(!copied_buffer_observation(0,0,copied));}
    for(auto [shader,b]:layout.bindings.buffers){
        const auto& value=descriptors.at(bound_sets[b->set]).at(b->binding);check(value.is_buffer);
        uint64_t offset=value.buffer.offset;
        if(b->set==0&&(layout.dynamic>>b->binding&1)){
            unsigned index=0;for(unsigned bit=0;bit<b->binding;++bit)if(layout.dynamic>>bit&1)++index;
            check(index<bound_count);offset+=bound_offsets[index];
        }
        check(offset+value.buffer.range<=ring.size());hash(value.type);hash(value.buffer.range);
        const uint8_t* p=ring.data()+offset;for(uint64_t i=0;i<value.buffer.range;++i)digest=(digest^p[i])*1099511628211ull;
    }
    size_t texture_index=0;
    for(auto [shader,b]:g_textures.bindings){
        const auto& value=descriptors.at(bound_sets[2]).at(b->binding);check(!value.is_buffer);check(value.image.imageLayout==sampled_image.layout);
        GpuImage* image=nullptr;VkDescriptorImageInfo info;check(bound_texture_observation(texture_index,shader,b->set,b->binding,image,info));
        check(info.imageView==value.image.imageView&&info.imageLayout==value.image.imageLayout&&info.sampler==value.image.sampler);
        check(image==&sampled_image);check(!bound_texture_observation(texture_index,nullptr,b->set,b->binding,image,info));
        check(!bound_texture_observation(texture_index,shader,b->set+1,b->binding,image,info));
        check(!bound_texture_observation(texture_index,shader,b->set,b->binding+1,image,info));++texture_index;
        hash(value.image.imageView);hash(value.image.imageLayout);hash(value.image.sampler);
    }
}
void reset(){clear_uploads();cursor=0;sets_begin_submit();}
int main(int argc,char** argv){
    for(size_t i=0;i<guest.size();++i)for(size_t j=0;j<guest[i].size();++j)guest[i][j]=uint8_t(i*3+j);
    ShaderInfo vs,fs;fs.stage=ShaderStage::Fragment;vs.constants={1,2,3,4};fs.constants={5,6,7};
    DescriptorBinding support,uniform,constants,driver,fragment,texture;
    support.nvn.source=NvnSource::SupportBuffer;support.binding=0;
    uniform.nvn.source=NvnSource::UniformBlock;uniform.binding=1;uniform.nvn.index=0;
    constants.nvn.source=NvnSource::ConstantData;constants.binding=2;
    driver.nvn.source=NvnSource::DriverConstants;driver.binding=3;
    fragment.nvn.source=NvnSource::UniformAsStorage;fragment.set=1;fragment.binding=0;fragment.nvn.index=0;
    texture.set=2;texture.binding=0;
    ProgramLayout layout;layout.bindings.buffers={{&vs,&support},{&vs,&uniform},{&vs,&constants},{&vs,&driver},{&fs,&fragment}};
    layout.bindings.textures={{&fs,&texture}};layout.dynamic=1ull<<1;
    g_textures.bindings=layout.bindings.textures;g_textures.resolved.resize(1);
    std::vector<const ShaderInfo*> stages{&vs,&fs};g_state.uniforms[0][0]={1,256};g_state.uniforms[1][0]={2,128};
    vs.refl.bindings.push_back(uniform);
    reset();
    if(argc>1&&std::string(argv[1]).find("--bench")==0){
        // A full builder/binder benchmark; excludes trace hashing and fake draw inspection.
        const bool miss=std::string(argv[1])=="--bench-miss",mixed=std::string(argv[1])=="--bench-mixed";
        auto start=std::chrono::steady_clock::now();
        for(unsigned i=0;i<200000;++i){
            if(miss)prepared_buffer_bind_range(g_state.uniforms[0][0],1+i%12,g_state.uniforms[0][0].size);
            else if(mixed&&i%4==0)prepared_buffer_bind_range(g_state.uniforms[0][0],1+(i/4)%12,g_state.uniforms[0][0].size);
            build_sets(1,stages,layout);bind_sets(1,0,layout);
        }
        auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        std::printf("bench %.3f ms hits=%llu prepares=%llu\n",ms,(unsigned long long)g_prepared_buffers.hits,(unsigned long long)original_prepares);return 0;
    }
    for(unsigned i=0;i<128;++i)draw(stages,layout);
    rt_requested=true;vs.hash="98c7b4140a6058fe";
    for(unsigned i=0;i<2;++i){
        draw(stages,layout);check(!g_sets.reused_buffer_sets);
        VkDescriptorBufferInfo copied;check(!copied_uniform_upload(&vs,0,16,copied));
    }
    rt_requested=false;vs.hash="fixture";draw(stages,layout);draw(stages,layout);
    const auto boundary_hits=g_prepared_buffers.hits;
    for(unsigned i=0;i<64;++i){descriptor_input_barrier();draw(stages,layout);}
    const char* reuse_option=std::getenv("NX_BUFFER_BINDING_REUSE");
    const bool reuse_enabled=!(reuse_option&&reuse_option[0]=='0');
    check(g_prepared_buffers.hits-boundary_hits==(reuse_enabled&&prepared_upload_lifetime_on()?64u:0u));
    // Each boundary or source change must preserve bytes and dynamic offsets.
    for(unsigned i=0;i<450;++i){
        switch(i%19){
          case 0:guest[0][i%256]^=0x4a;clear_uploads();break;
          case 1:prepared_buffer_bind_range(g_state.uniforms[0][0],g_state.uniforms[0][0].address,16+(i%12)*16);break;
          case 2:prepared_buffer_bind_range(g_state.uniforms[0][0],1+i%12,g_state.uniforms[0][0].size);break;
          case 3:++g_state.program;break;
          case 4:++t_replay_mark;descriptor_input_barrier();break;
          case 5:++resource_epoch;mapping=(mapping+1)%16;break;
          case 6:g_state.viewport[2]+=1;break;
          case 7:prepared_buffer_bind_range(g_state.storage[0][0],uint64_t(i+1),uint64_t(i*16));break;
          case 8:vs.indexed^=1ull<<1;break;
          case 9:++layout.sets[0];break;
          case 10:g_textures.resolved[0].texture+=1;break;
          case 11:image_invalidates=true;break;
          case 12:pending=true;break;
          case 13:pending=false;descriptor_input_barrier();break;
          case 14:reset();break;
          case 15:g_state.uniforms[0][0].address=999;break;
          case 16:slow=true;break;
          case 17:slow=false;reset();break;
          case 18:descriptor_input_barrier();break;
        }
        for(unsigned j=0;j<3;++j)draw(stages,layout);
    }
    // Exhaust immutable host blocks: fresh scratch offsets must never be reused.
    reset();for(unsigned i=0;i<145;++i){g_state.viewport[2]=1000+i;draw(stages,layout);draw(stages,layout);}
    reset();g_state.uniforms[0][0]={1,256};
    for(unsigned i=0;i<80;++i){prepared_buffer_bind_range(g_state.storage[0][0],uint64_t(i+1),uint64_t(i*32));draw(stages,layout);draw(stages,layout);}
    reset();fs.stage=ShaderStage::Compute;draw(stages,layout);draw(stages,layout);fs.stage=ShaderStage::Fragment;
    DescriptorBinding storage;storage.set=1;storage.binding=1;storage.nvn.source=NvnSource::StorageBuffer;
    layout.bindings.storage_buffers={{&vs,&storage}};layout.bindings.buffers.push_back({&vs,&storage});
    graphics_storage.clear();draw(stages,layout);draw(stages,layout);
    check(graphics_storage.size()==2);
    for(auto info:graphics_storage){check(info.buffer!=0);check(info.range>=0x10000);}
    layout.bindings.storage_buffers.clear();layout.bindings.buffers.pop_back();
    DescriptorBinding image;image.set=3;image.nvn.source=NvnSource::ImageBinding;
    layout.bindings.images={{&fs,&image}};draw(stages,layout);draw(stages,layout);layout.bindings.images.clear();
    auto saved_source=constants.nvn.source;constants.nvn.source=NvnSource::Other;
    draw(stages,layout);draw(stages,layout);constants.nvn.source=saved_source;
    g_state.has_viewport=false;layout.dynamic|=1;draw(stages,layout);draw(stages,layout);
    // Independently exercise cache policy boundaries and fail-closed validation.
    PreparedBufferBindings cache;PreparedBufferScope scope;scope.memory=1;
    Range r{1,16};auto revision=g_buffer_bindings_revision;
    prepared_buffer_bind_range(r,1,16);check(g_buffer_bindings_revision==revision);
    prepared_buffer_bind_range(r,2,32);check(g_buffer_bindings_revision==revision+1&&r.address==2&&r.size==32);
    check(!cache.admit(g_buffer_bindings_revision,1));check(cache.admit(g_buffer_bindings_revision,1));
    check(!cache.admit(g_buffer_bindings_revision,2));check(cache.admit(g_buffer_bindings_revision,2));
    PreparedBufferSource source;PreparedBufferOutputs output;output.sets={1,2};
    cache.begin(scope);check(cache.add(source));check(!cache.probe());check(cache.finish(output,scope,false));
    cache.begin(scope);check(cache.add(source));check(cache.probe());
    auto changed=output;changed.sets[0]=3;check(!cache.finish(changed,scope,true));check(cache.mismatches==1);
    cache.begin(scope);check(cache.add(source));check(!cache.probe());
    auto changed_scope=scope;++changed_scope.submit;check(cache.finish(output,changed_scope,false));check(cache.unstable==1);
    cache.begin(scope);for(unsigned i=0;i<cache.limit;++i)check(cache.add(source));check(!cache.add(source));
    cache.begin(scope);source.set=2;check(!cache.add(source));source.set=0;
    cache.begin(scope);check(cache.add(source));check(!cache.probe());
    auto null_output=output;null_output.sets[0]=0;check(cache.finish(null_output,scope,false));
    cache.begin(scope);check(cache.add(source));check(!cache.probe());
    cache.finish(output,scope,false);
    auto test_scope=[&](PreparedBufferScope changed){cache.begin(changed);check(cache.add(source));check(!cache.probe());cache.finish(output,changed,false);
        cache.begin(changed);check(cache.add(source));check(cache.probe());cache.finish_reuse(changed);};
    auto changed_key=scope;
    ++changed_key.memory;test_scope(changed_key);++changed_key.submit;test_scope(changed_key);
    ++changed_key.mark;test_scope(changed_key);++changed_key.resources;test_scope(changed_key);
    ++changed_key.program;test_scope(changed_key);++changed_key.layout;test_scope(changed_key);
    ++changed_key.command_buffer;test_scope(changed_key);changed_key.dynamic=1ull<<63;test_scope(changed_key);
    ++changed_key.revision;test_scope(changed_key);++changed_key.width;test_scope(changed_key);
    ++changed_key.height;test_scope(changed_key);++changed_key.set_layouts[0];test_scope(changed_key);
    ++changed_key.set_layouts[1];test_scope(changed_key);
    check(storage_image_calls==2);check(texture_calls==draws+storage_image_calls);check(g_prepared_buffers.mismatches==0);
    std::printf("PASS checks=%llu draws=%llu digest=%llx hits=%llu probes=%llu unstable=%llu validated=%llu mismatches=%llu bytes=%zu\n",
       (unsigned long long)checks,(unsigned long long)draws,(unsigned long long)digest,(unsigned long long)g_prepared_buffers.hits,
       (unsigned long long)g_prepared_buffers.probes,(unsigned long long)g_prepared_buffers.unstable,(unsigned long long)g_prepared_buffers.checks,
       (unsigned long long)g_prepared_buffers.mismatches,sizeof g_prepared_buffers);
}
'''
args.emit.write_text(code)
print(args.emit)
