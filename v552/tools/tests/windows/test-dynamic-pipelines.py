"""Production dynamic-state/key/library checks with mock Vulkan; no GPU or guest."""
from pathlib import Path
import subprocess
import sys
import uuid

root = Path(__file__).resolve().parents[3]
folder = root / 'runtime/src/nvn'
pipeline = (folder / 'nvn_pipeline.cpp').read_text()


def block(text, signature):
    start = text.index(signature)
    end = text.index('{', start) + 1
    depth = 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]


source = r'''
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <string>
#include <vector>
#include "nvn_pipeline_key.h"
#include "nvn_pipeline_dynamic.h"
#include "nvn_pipeline_library.cpp"
namespace nx::nvn {
bool on=false;
bool vk_dynamic_pipeline_state(){return on;}
VkPhysicalDeviceFeatures features{};
const VkPhysicalDeviceFeatures& vk_features(){return features;}
VkFormat vk_vertex_format(uint32_t f){return f?VK_FORMAT_R32G32B32_SFLOAT:VK_FORMAT_UNDEFINED;}
VkCompareOp vk_compare(uint32_t f){return VkCompareOp(f%8);}
VkStencilOp vk_stencil_op(uint32_t f){return VkStencilOp(f%8);}
VkCullModeFlags vk_cull(uint32_t f){return f&3;}
bool equal_slack_pass(const DepthStencilInfo& d){return d.depth_test&&!d.depth_write&&d.depth_func==3;}
PipelineDynamicCommands dynamic_commands;
'''
source += '\n'.join(block(pipeline, signature) for signature in (
    'CullDecision cull_decision(',
    'static VkPipelineDepthStencilStateCreateInfo pipeline_depth_state(',
    'static VkBool32 pipeline_depth_bias(',
    'void graphics_dynamic_state(',
))
source += r'''
}
using namespace nx::nvn;
struct Observed {VkCullModeFlags cull=0;VkFrontFace front{};VkBool32 bias=0,test=0,write=0,bounds=0,stencil=0;VkCompareOp compare{};VkStencilOpState faces[2]{};unsigned calls=0;} seen;
void VKAPI_PTR cull(VkCommandBuffer,VkCullModeFlags v){seen.cull=v;++seen.calls;}
void VKAPI_PTR front(VkCommandBuffer,VkFrontFace v){seen.front=v;++seen.calls;}
void VKAPI_PTR bias(VkCommandBuffer,VkBool32 v){seen.bias=v;++seen.calls;}
void VKAPI_PTR test(VkCommandBuffer,VkBool32 v){seen.test=v;++seen.calls;}
void VKAPI_PTR depth_write(VkCommandBuffer,VkBool32 v){seen.write=v;++seen.calls;}
void VKAPI_PTR bounds(VkCommandBuffer,VkBool32 v){seen.bounds=v;++seen.calls;}
void VKAPI_PTR stencil_test(VkCommandBuffer,VkBool32 v){seen.stencil=v;++seen.calls;}
void VKAPI_PTR compare(VkCommandBuffer,VkCompareOp v){seen.compare=v;++seen.calls;}
void VKAPI_PTR stencil_op(VkCommandBuffer,VkStencilFaceFlags f,VkStencilOp a,VkStencilOp b,VkStencilOp c,VkCompareOp d){
 auto& s=seen.faces[f==VK_STENCIL_FACE_FRONT_BIT?0:1];s.failOp=a;s.passOp=b;s.depthFailOp=c;s.compareOp=d;++seen.calls;
}
const char* missing=nullptr;
PFN_vkVoidFunction VKAPI_PTR lookup(VkDevice,const char* name){
 if(missing&&!std::strcmp(missing,name))return nullptr;
#define FN(n,f) if(!std::strcmp(name,n))return reinterpret_cast<PFN_vkVoidFunction>(f)
 FN("vkCmdSetCullMode",cull);FN("vkCmdSetFrontFace",front);FN("vkCmdSetDepthBiasEnable",bias);
 FN("vkCmdSetDepthTestEnable",test);FN("vkCmdSetDepthWriteEnable",depth_write);FN("vkCmdSetDepthBoundsTestEnable",bounds);
 FN("vkCmdSetStencilTestEnable",stencil_test);FN("vkCmdSetDepthCompareOp",compare);FN("vkCmdSetStencilOp",stencil_op);
#undef FN
 assert(false);return nullptr;
}
uintptr_t next_handle=10;unsigned creates=0,destroys=0;int fail_after=-1;
std::array<uint64_t,6> driver_calls{};
std::mutex driver_mutex;std::condition_variable driver_cv;
bool parallel_barrier=false;unsigned shader_arrivals=0,active_shader_calls=0,max_shader_calls=0;
const auto owner_thread=std::this_thread::get_id();
int fail_phase=-1;VkResult phase_failure=VK_ERROR_UNKNOWN;
int feedback_mode=0;unsigned feedback_requests=0;
bool check_stage_caches=false;
std::array<VkPipelineCache,4> stage_caches{};VkPipelineCache shared_cache{};
VkResult VKAPI_PTR create(VkDevice,VkPipelineCache cache,uint32_t count,const VkGraphicsPipelineCreateInfo* info,const VkAllocationCallbacks*,VkPipeline* out){
 std::unique_lock<std::mutex> lock(driver_mutex);
 assert(count==1);unsigned phase=5;
  const VkGraphicsPipelineLibraryCreateInfoEXT* subset=nullptr;
  const VkPipelineCreationFeedbackCreateInfo* feedback=nullptr;
  for(auto next=static_cast<const VkBaseInStructure*>(info->pNext);next;next=next->pNext){
   if(next->sType==VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT)subset=reinterpret_cast<const VkGraphicsPipelineLibraryCreateInfoEXT*>(next);
   if(next->sType==VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO){assert(!feedback);feedback=reinterpret_cast<const VkPipelineCreationFeedbackCreateInfo*>(next);}
  }
  if(info->flags&VK_PIPELINE_CREATE_LIBRARY_BIT_KHR){assert(subset);phase=subset->flags==1?0:subset->flags==2?1:subset->flags==4?2:3;if(phase==2)assert(!info->pMultisampleState);if(phase==3)assert(info->pMultisampleState&&!info->pMultisampleState->sampleShadingEnable);}
   else if(info->stageCount==0)phase=4;
   if(check_stage_caches)assert(cache==(phase<4?stage_caches[phase]:shared_cache));
  if(feedback){
   ++feedback_requests;assert(feedback->pPipelineCreationFeedback&&!feedback->pipelineStageCreationFeedbackCount&&!feedback->pPipelineStageCreationFeedbacks);
   feedback->pPipelineCreationFeedback->flags=feedback_mode?VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT:0;
   if(feedback_mode==2)feedback->pPipelineCreationFeedback->flags|=VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT;
   feedback->pPipelineCreationFeedback->duration=1234+phase;
  }
 ++driver_calls[phase];++creates;
 if(parallel_barrier&&(phase==1||phase==2)){
  assert((phase==1)==(std::this_thread::get_id()!=owner_thread));
  ++active_shader_calls;max_shader_calls=std::max(max_shader_calls,active_shader_calls);
  ++shader_arrivals;driver_cv.notify_all();
  assert(driver_cv.wait_for(lock,std::chrono::seconds(5),[]{return shader_arrivals==2;}));
  lock.unlock();std::this_thread::sleep_for(std::chrono::milliseconds(1));lock.lock();--active_shader_calls;
 }else std::this_thread::sleep_for(std::chrono::milliseconds(1));
 if(int(phase)==fail_phase){*out=nullptr;return phase_failure;}
 if(fail_after==0){*out=nullptr;return VK_ERROR_UNKNOWN;}if(fail_after>0)--fail_after;
 // Read actual subset pointers here, after Parts::prepare has returned.
 if(info->pRasterizationState)assert(info->pRasterizationState->sType==VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
 if(info->pDepthStencilState)assert(info->pDepthStencilState->sType==VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
 *out=reinterpret_cast<VkPipeline>(++next_handle);return VK_SUCCESS;
}
void VKAPI_PTR destroy(VkDevice,VkPipeline,const VkAllocationCallbacks*){assert(std::this_thread::get_id()==owner_thread);std::lock_guard<std::mutex> lock(driver_mutex);++destroys;}
namespace nx::vk {PFN_vkCreateGraphicsPipelines p_vkCreateGraphicsPipelines=create;PFN_vkDestroyPipeline p_vkDestroyPipeline=destroy;}
struct Full {
 VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
 VkPipelineShaderStageCreateInfo stages[2]{};
 VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
 VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
 VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
 VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
 VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
 VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
 VkPipelineColorBlendAttachmentState attachment{};
 VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
 VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
 VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};VkFormat format=VK_FORMAT_R8G8B8A8_UNORM;
 Full(bool dynamic){
 rendering.colorAttachmentCount=1;rendering.pColorAttachmentFormats=&format;rendering.depthAttachmentFormat=VK_FORMAT_D32_SFLOAT;
 for(unsigned n=0;n<2;++n){stages[n].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;stages[n].stage=n?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;stages[n].module=reinterpret_cast<VkShaderModule>(uintptr_t(n+1));stages[n].pName="main";}
 ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;vp.viewportCount=vp.scissorCount=1;rs.lineWidth=1;ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
 attachment.colorWriteMask=15;cb.attachmentCount=1;cb.pAttachments=&attachment;
 dy.dynamicStateCount=dynamic?std::size(pipeline_dynamic_states):7;dy.pDynamicStates=pipeline_dynamic_states;
 info.pNext=&rendering;info.stageCount=2;info.pStages=stages;info.layout=reinterpret_cast<VkPipelineLayout>(uintptr_t(3));info.pVertexInputState=&vi;info.pInputAssemblyState=&ia;info.pViewportState=&vp;info.pRasterizationState=&rs;info.pMultisampleState=&ms;info.pDepthStencilState=&ds;info.pColorBlendState=&cb;info.pDynamicState=&dy;
 }
};
int main(){
 assert(!dynamic_commands.load(nullptr,lookup,VK_API_VERSION_1_3,false));
 assert(!dynamic_commands.load(nullptr,lookup,VK_API_VERSION_1_2,true));
 assert(!dynamic_commands.load(nullptr,nullptr,VK_API_VERSION_1_3,true));
 const char* commands[]={"vkCmdSetCullMode","vkCmdSetFrontFace","vkCmdSetDepthTestEnable","vkCmdSetDepthWriteEnable","vkCmdSetDepthCompareOp","vkCmdSetDepthBoundsTestEnable","vkCmdSetStencilTestEnable","vkCmdSetStencilOp","vkCmdSetDepthBiasEnable"};
 for(auto name:commands){missing=name;assert(!dynamic_commands.load(nullptr,lookup,VK_API_VERSION_1_3,true));assert(!dynamic_commands.cull&&!dynamic_commands.stencil_op);}
 missing=nullptr;assert(dynamic_commands.load(nullptr,lookup,VK_API_VERSION_1_3,true));
 PipelineKey base{};base.depth_format=VK_FORMAT_D32_SFLOAT;base.depth.depth_test=base.depth.depth_write=base.depth.stencil_test=1;base.depth.depth_func=3;base.polygon.cull=2;base.polygon.front=1;base.polygon.offset_enables=4;base.polygon.mode=2;
 base.depth.stencil_fail[0]=1;base.depth.depth_fail[0]=2;base.depth.depth_pass[0]=3;base.depth.stencil_func[0]=4;
 base.depth.stencil_fail[1]=5;base.depth.depth_fail[1]=6;base.depth.depth_pass[1]=7;base.depth.stencil_func[1]=2;
  PipelineDynamicState bound;graphics_dynamic_state(nullptr,base,bound);assert(!seen.calls&&!bound.valid);
 on=true;auto original=base;
 for(unsigned depth=0;depth<2;++depth)for(unsigned bits=0;bits<8;++bits)for(unsigned mode=0;mode<4;++mode){
  auto k=base;k.depth_format=depth?VK_FORMAT_D32_SFLOAT:VK_FORMAT_UNDEFINED;k.depth.depth_test=bits&1;k.depth.depth_write=(bits>>1)&1;k.depth.stencil_test=(bits>>2)&1;k.polygon.mode=mode;
  const auto ds=pipeline_depth_state(k);const auto cd=cull_decision(k);
  assert(ds.depthTestEnable==bool(depth&&(bits&1))&&ds.depthWriteEnable==bool(depth&&(bits&2)));
  assert(ds.stencilTestEnable==bool(depth&&(bits&4)&&!std::getenv("NX_NO_STENCIL")));
  assert(ds.depthCompareOp==VK_COMPARE_OP_LESS_OR_EQUAL&&!ds.depthBoundsTestEnable);
  assert(ds.front.failOp==VK_STENCIL_OP_ZERO&&ds.front.depthFailOp==VK_STENCIL_OP_REPLACE&&ds.front.passOp==VK_STENCIL_OP_INCREMENT_AND_CLAMP&&ds.front.compareOp==VK_COMPARE_OP_GREATER);
   bound={};for(unsigned repeat=0;repeat<2;++repeat){seen.calls=0;graphics_dynamic_state(nullptr,k,bound);assert(seen.calls==(repeat?0:10));assert(seen.cull==cd.cull_mode&&seen.front==cd.front_face&&seen.bias==pipeline_depth_bias(k));assert(seen.test==ds.depthTestEnable&&seen.write==ds.depthWriteEnable&&seen.compare==ds.depthCompareOp&&seen.bounds==ds.depthBoundsTestEnable&&seen.stencil==ds.stencilTestEnable);
   for(unsigned f=0;f<2;++f){const auto& a=seen.faces[f];const auto& b=f?ds.back:ds.front;assert(a.failOp==b.failOp&&a.passOp==b.passOp&&a.depthFailOp==b.depthFailOp&&a.compareOp==b.compareOp);}}
 }
  assert(!std::memcmp(&base,&original,sizeof base));
  // Compare retained command state against a fresh emission through varied draws.
  bound={};unsigned retained_calls=0,fresh_calls=0;
  for(unsigned n=0;n<1000;++n){
   auto k=base;k.depth.depth_write=(n/7)&1;k.polygon.cull=(n/11)%3;k.depth.stencil_func[1]=(n/13)%8;
   if(n%97==0)bound={}; // command-buffer/foreign pipeline/slow-state invalidation
   seen.calls=0;graphics_dynamic_state(nullptr,k,bound);auto retained=seen;retained_calls+=seen.calls;
   seen={};PipelineDynamicState fresh;graphics_dynamic_state(nullptr,k,fresh);fresh_calls+=seen.calls;
   retained.calls=seen.calls=0;assert(!std::memcmp(&retained,&seen,sizeof seen));
  }
  assert(retained_calls<fresh_calls/5);
  std::printf("Differential sequence: %u retained commands versus %u fresh commands across 1000 draws (mock Vulkan, not FPS)\n",retained_calls,fresh_calls);
  bound={};seen={};graphics_dynamic_state(nullptr,base,bound);assert(seen.calls==10);
  auto front_only=base;front_only.depth.depth_pass[0]=4;seen.calls=0;graphics_dynamic_state(nullptr,front_only,bound);assert(seen.calls==1);
  bound={};seen.calls=0;graphics_dynamic_state(nullptr,front_only,bound);assert(seen.calls==10);
 auto variant=base;variant.depth={};variant.polygon.cull=1;variant.polygon.front=0;variant.polygon.offset_enables=0;
 on=false;assert(!(canonical_pipeline_key(base)==canonical_pipeline_key(variant)));
 on=true;assert(canonical_pipeline_key(base)==canonical_pipeline_key(variant));
 auto distinct=base;distinct.topology=5;assert(!(canonical_pipeline_key(base)==canonical_pipeline_key(distinct)));
 distinct=base;distinct.polygon.mode=1;assert(!(canonical_pipeline_key(base)==canonical_pipeline_key(distinct)));
 distinct=base;distinct.depth_format=VK_FORMAT_UNDEFINED;assert(!(canonical_pipeline_key(base)==canonical_pipeline_key(distinct)));
 distinct=base;distinct.color_count=1;distinct.color_formats[0]=VK_FORMAT_R8G8B8A8_UNORM;assert(!(canonical_pipeline_key(base)==canonical_pipeline_key(distinct)));
 // Optional read-only count over real historical recipes: not a timing claim.
 if(const char* file=std::getenv("NX_DYNAMIC_TEST_RECIPES")){
  FILE* f=std::fopen(file,"rb");assert(f);std::fseek(f,0,SEEK_END);long size=std::ftell(f);assert(size>=72&&size<=72+8192*816);std::rewind(f);std::vector<unsigned char> bytes(size);assert(std::fread(bytes.data(),1,bytes.size(),f)==bytes.size());std::fclose(f);
  std::unordered_map<std::string,bool> fixed_keys,dynamic_keys;
  for(size_t at=72;at<bytes.size();at+=816){PipelineKey k{};std::memcpy(&k,bytes.data()+at,sizeof k);assert(!k.vs&&!k.fs);
   // Canonical shader/attribute decisions need original ShaderInfo. Keep the
   // recorded state intact here; erase ONLY fields consumed dynamically.
   std::string original(reinterpret_cast<char*>(bytes.data()+at),816);fixed_keys[original]=true;
   k.depth={};k.polygon.cull=k.polygon.front=k.polygon.offset_enables=0;
   std::memcpy(original.data(),&k,sizeof k);dynamic_keys[original]=true;
  }
  std::printf("Historical recipes: %zu static, %zu after dynamic-field removal (offline upper bound, not live speedup)\n",fixed_keys.size(),dynamic_keys.size());
 }
  // Coverage belongs to output; never split/recompile the fragment library for it.
  for(bool dynamic_mode:{false,true}){
   Full coverage(dynamic_mode);Parts before,after;assert(before.prepare(coverage.info,nullptr));
   coverage.ms.alphaToCoverageEnable=VK_TRUE;assert(after.prepare(coverage.info,nullptr));
   assert(!before.info[2].pMultisampleState&&!after.info[2].pMultisampleState);
   assert(after.info[3].pMultisampleState==&coverage.ms&&after.info[3].pMultisampleState->alphaToCoverageEnable);
   for(unsigned n=0;n<3;++n)assert(before.key[n].bytes==after.key[n].bytes);
   assert(before.key[3].bytes!=after.key[3].bytes);
   driver_calls={};GraphicsPipelineLibraries libraries(nullptr,true);VkPipeline p{},q{};
   coverage.ms.alphaToCoverageEnable=VK_FALSE;assert(libraries.create(nullptr,coverage.info,&p)==VK_SUCCESS);
   coverage.ms.alphaToCoverageEnable=VK_TRUE;assert(libraries.create(nullptr,coverage.info,&q)==VK_SUCCESS);
   assert(driver_calls[0]==1&&driver_calls[1]==1&&driver_calls[2]==1&&driver_calls[3]==2&&driver_calls[4]==2&&!driver_calls[5]);
   libraries.destroy(p);libraries.destroy(q);
   coverage.ms.sampleShadingEnable=VK_TRUE;Parts unsupported;assert(!unsupported.prepare(coverage.info,nullptr));
   coverage.ms.sampleShadingEnable=VK_FALSE;coverage.ms.rasterizationSamples=VK_SAMPLE_COUNT_4_BIT;assert(!unsupported.prepare(coverage.info,nullptr));
   coverage.ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;coverage.info.renderPass=reinterpret_cast<VkRenderPass>(uintptr_t(7));assert(!unsupported.prepare(coverage.info,nullptr));
  }
  Full dynamic(true);Parts a,b;assert(a.prepare(dynamic.info,nullptr));
 dynamic.rs.cullMode=VK_CULL_MODE_BACK_BIT;dynamic.rs.frontFace=VK_FRONT_FACE_CLOCKWISE;dynamic.rs.depthBiasEnable=true;dynamic.ds.depthTestEnable=dynamic.ds.depthWriteEnable=dynamic.ds.stencilTestEnable=true;dynamic.ds.depthCompareOp=VK_COMPARE_OP_LESS;dynamic.ds.front.passOp=VK_STENCIL_OP_REPLACE;
 assert(b.prepare(dynamic.info,nullptr));for(unsigned n=0;n<4;++n)assert(a.key[n].bytes==b.key[n].bytes);
 assert(b.info[1].pRasterizationState==&dynamic.rs&&b.info[2].pDepthStencilState==&dynamic.ds);
 dynamic.ds.maxDepthBounds=0.75f;Parts bounds_variant;assert(bounds_variant.prepare(dynamic.info,nullptr));assert(bounds_variant.key[2].bytes!=b.key[2].bytes);dynamic.ds.maxDepthBounds=0;
 Full fixed(false);Parts s,t;assert(s.prepare(fixed.info,nullptr));fixed.rs.cullMode=VK_CULL_MODE_BACK_BIT;fixed.ds.depthTestEnable=true;fixed.ds.depthCompareOp=VK_COMPARE_OP_LESS;assert(t.prepare(fixed.info,nullptr));assert(s.key[1].bytes!=t.key[1].bytes&&s.key[2].bytes!=t.key[2].bytes);
 for(unsigned n=0;n<4;++n)assert(s.key[n].bytes!=a.key[n].bytes);
  {driver_calls={};GraphicsPipelineLibraries libraries(nullptr,true);VkPipeline p{},q{};assert(libraries.create(nullptr,dynamic.info,&p)==VK_SUCCESS);assert(libraries.stats().built==4);dynamic.rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;dynamic.ds.depthCompareOp=VK_COMPARE_OP_GREATER;assert(libraries.create(nullptr,dynamic.info,&q)==VK_SUCCESS);assert(libraries.stats().built==4&&libraries.stats().reused==4&&libraries.stats().linked==2);assert(libraries.stats().create_calls==driver_calls);for(unsigned n=0;n<4;++n)assert(driver_calls[n]==1);assert(driver_calls[4]==2&&driver_calls[5]==0);libraries.destroy(p);libraries.destroy(q);}
  {driver_calls={};Full unsupported(true);unsupported.dy.dynamicStateCount=8;GraphicsPipelineLibraries libraries(nullptr,true);VkPipeline p{};assert(libraries.create(nullptr,unsupported.info,&p)==VK_SUCCESS);assert(libraries.stats().fallback==1&&!libraries.stats().built);assert(libraries.stats().create_calls==driver_calls&&driver_calls[5]==1);libraries.destroy(p);}
  {driver_calls={};GraphicsPipelineLibraries libraries(nullptr,true);fail_after=1;VkPipeline p{};assert(libraries.create(nullptr,dynamic.info,&p)!=VK_SUCCESS);assert(libraries.stats().failed==1&&libraries.stats().fallback==1);assert(libraries.stats().create_calls==driver_calls&&driver_calls[0]==1&&driver_calls[1]==1&&driver_calls[5]==1);fail_after=-1;}
  {driver_calls={};GraphicsPipelineLibraries libraries(nullptr,true);fail_after=4;VkPipeline p{};assert(libraries.create(nullptr,dynamic.info,&p)!=VK_SUCCESS);assert(libraries.stats().failed==1&&libraries.stats().fallback==1);assert(libraries.stats().create_calls==driver_calls);for(unsigned n=0;n<6;++n){assert(driver_calls[n]==1);assert(libraries.stats().create_ns[n]>=1000000);}fail_after=-1;}
   assert(creates==destroys+4); // failed subset, link and fallback calls produced no handles
   for(int failure:{-1,1,2})for(bool lost:{false,true}){
    if(failure<0&&lost)continue;
    driver_calls={};parallel_barrier=true;shader_arrivals=active_shader_calls=max_shader_calls=0;
    fail_phase=failure;phase_failure=lost?VK_ERROR_DEVICE_LOST:VK_ERROR_UNKNOWN;
    const unsigned old_creates=creates,old_destroys=destroys;
    {
     Full full(true);GraphicsPipelineLibraries libraries(nullptr,true,nullptr,true);VkPipeline p{},q{};
     const auto result=libraries.create(nullptr,full.info,&p);
     assert(max_shader_calls==2&&active_shader_calls==0&&shader_arrivals==2);
     assert(libraries.stats().parallel_pairs==1&&libraries.stats().create_calls==driver_calls);
     if(failure<0){
      assert(result==VK_SUCCESS&&p&&libraries.stats().built==4);
      parallel_barrier=false;
      assert(libraries.create(nullptr,full.info,&q)==VK_SUCCESS);
      assert(libraries.stats().parallel_pairs==1&&driver_calls[1]==1&&driver_calls[2]==1&&driver_calls[4]==2);
      libraries.destroy(q);
     }else{
      assert(libraries.stats().failed==1&&driver_calls[4]==0);
      if(lost){assert(result==VK_ERROR_DEVICE_LOST&&!p&&driver_calls[5]==0);}
      else{assert(result==VK_SUCCESS&&p&&driver_calls[5]==1);}
     }
     libraries.destroy(p);
    }
    const unsigned failed_calls=failure<0?0:1;
    assert(creates-old_creates==destroys-old_destroys+failed_calls);
    fail_phase=-1;parallel_barrier=false;
   }
  std::puts("PASS: native shader calls overlap; joined publication, cache reuse, both failure sides and device-loss cleanup");
   {
    Full full(true);GraphicsPipelineLibraries libraries(nullptr,true,nullptr,true);VkPipeline p{},q{},s{};
    assert(libraries.create(nullptr,full.info,&p)==VK_SUCCESS&&libraries.stats().parallel_pairs==1);
    full.stages[1].module=reinterpret_cast<VkShaderModule>(uintptr_t(200));
    auto calls=libraries.stats().create_calls;
    assert(libraries.create(nullptr,full.info,&q)==VK_SUCCESS&&libraries.stats().parallel_pairs==1);
    assert(libraries.stats().create_calls[1]==calls[1]&&libraries.stats().create_calls[2]==calls[2]+1);
    full.stages[0].module=reinterpret_cast<VkShaderModule>(uintptr_t(201));calls=libraries.stats().create_calls;
    assert(libraries.create(nullptr,full.info,&s)==VK_SUCCESS&&libraries.stats().parallel_pairs==1);
    assert(libraries.stats().create_calls[1]==calls[1]+1&&libraries.stats().create_calls[2]==calls[2]);
    libraries.destroy(p);libraries.destroy(q);libraries.destroy(s);
   }
   {
     Full full(true);full.info.stageCount=1;GraphicsPipelineLibraries libraries(nullptr,true,nullptr,true);VkPipeline p{};
     assert(libraries.create(nullptr,full.info,&p)==VK_SUCCESS&&libraries.stats().parallel_pairs==0);
     libraries.destroy(p);
    }
   // Per-library feedback owns distinct result storage, including concurrent calls.
   for(bool parallel:{false,true})for(int mode:{0,1,2}){
    Full full(true);GraphicsPipelineLibraries libraries(nullptr,true,nullptr,parallel,true);VkPipeline p{},q{};
    feedback_mode=mode;feedback_requests=0;
    parallel_barrier=parallel;shader_arrivals=active_shader_calls=max_shader_calls=0;
    assert(libraries.create(nullptr,full.info,&p)==VK_SUCCESS);
    parallel_barrier=false;
    assert(feedback_requests==4);
    for(unsigned n=0;n<6;++n){
     assert(libraries.stats().feedback_valid[n]==unsigned(n<4&&mode!=0));
     assert(libraries.stats().feedback_hits[n]==unsigned(n<4&&mode==2));
     assert(libraries.stats().feedback_ns[n]==(n<4&&mode?1234+n:0));
    }
    assert(libraries.create(nullptr,full.info,&q)==VK_SUCCESS&&feedback_requests==4);
    libraries.destroy(p);libraries.destroy(q);
   }
   {
    Full full(true);GraphicsPipelineLibraries libraries(nullptr,true,nullptr,false,true);VkPipeline p{};
    feedback_mode=2;fail_phase=1;phase_failure=VK_ERROR_DEVICE_LOST;feedback_requests=0;
    assert(libraries.create(nullptr,full.info,&p)==VK_ERROR_DEVICE_LOST&&!p);
    assert(libraries.stats().feedback_valid[0]==1&&libraries.stats().feedback_hits[0]==1);
    assert(!libraries.stats().feedback_valid[1]&&!libraries.stats().feedback_hits[1]&&!libraries.stats().feedback_ns[1]);
    fail_phase=-1;
   }
   {
    Full full(true);GraphicsPipelineLibraries libraries(nullptr,true);VkPipeline p{};feedback_requests=0;
    assert(libraries.create(nullptr,full.info,&p)==VK_SUCCESS&&!feedback_requests);
    for(unsigned n=0;n<6;++n)assert(!libraries.stats().feedback_valid[n]&&!libraries.stats().feedback_hits[n]);
    libraries.destroy(p);
   }
   std::puts("PASS: optional per-library feedback preserves extension chains; valid hits/misses, unknown and failed feedback, parallel ownership and disabled path");
   shared_cache=reinterpret_cast<VkPipelineCache>(uintptr_t(100));
   for(unsigned n=0;n<4;++n)stage_caches[n]=reinterpret_cast<VkPipelineCache>(uintptr_t(200+n));
   check_stage_caches=true;
   for(bool parallel:{false,true}){
    Full full(true);GraphicsPipelineLibraries libraries(nullptr,true,nullptr,parallel,true);VkPipeline p{},q{};
    shader_arrivals=active_shader_calls=max_shader_calls=0;parallel_barrier=parallel;
    assert(libraries.create(shared_cache,full.info,&p,&stage_caches)==VK_SUCCESS);parallel_barrier=false;
    assert(libraries.create(shared_cache,full.info,&q,&stage_caches)==VK_SUCCESS);
    libraries.destroy(p);libraries.destroy(q);
   }
   {
    Full full(true);full.ms.sampleShadingEnable=VK_TRUE;
    GraphicsPipelineLibraries libraries(nullptr,true);VkPipeline p{};
    assert(libraries.create(shared_cache,full.info,&p,&stage_caches)==VK_SUCCESS);libraries.destroy(p);
   }
   {
    Full full(true);GraphicsPipelineLibraries libraries(nullptr,true);VkPipeline p{};
    fail_phase=1;phase_failure=VK_ERROR_UNKNOWN;
    assert(libraries.create(shared_cache,full.info,&p,&stage_caches)==VK_SUCCESS);fail_phase=-1;libraries.destroy(p);
   }
   check_stage_caches=false;
   std::puts("PASS: four distinct library driver caches, shared link/fallback cache, serial/parallel and retained library reuse");
 std::puts("PASS: production dynamic commands, original draw state, canonical keys, library reuse/mode isolation/failure ownership");
}
'''

draw = (folder / 'nvn_draw.cpp').read_text()
call = 'graphics_dynamic_state(cb,key,g_bound.pipeline_dynamic)'
assert draw.index(call) < draw.index('live_reflections_observe(', draw.index(call))
assert 'PipelineDynamicState pipeline_dynamic;' in draw
assert 'g_bound.cb != cb || draw_slow(kSlowState)' in draw
assert 'g_bound = Bound{}' in block(draw, 'void pass_mark_written(')
assert 'g_bound = Bound{}' in block(draw, 'void draw_begin_submit(')
vk = (folder / 'nvn_vk.cpp').read_text()
assert 'configure_pipeline_dynamic_state' in vk and 'NX_DYNAMIC_PIPELINE_STATE' in vk
preparation = (folder / 'nvn_pipeline_preparation.cpp').read_text()
assert 'dynamic-raster-depth-stencil-v1' in preparation
assert 'NX_PARALLEL_PIPELINE_LIBRARIES' in pipeline
assert 'NX_PIPELINE_LIBRARY_FEEDBACK' in pipeline and 'properties.apiVersion>=VK_API_VERSION_1_3' in pipeline
cache = (folder / 'nvn_pipeline_cache.cpp').read_text()
assert 'VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};' in cache
assert 'ci.flags' not in cache  # native creates share an internally synchronized driver cache
out = root / 'build/ai-hooks' / ('dynamic-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)
(out / 'test.cpp').write_text(source)


def wsl(path):
    value = path.resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O1', '-static',
                '-I/home/hexa/vkheaders/include', '-I' + wsl(root / 'runtime/include'),
                '-I' + wsl(root / 'runtime/src'), '-I' + wsl(folder), wsl(out / 'test.cpp'), '-o', wsl(out / 'test.exe')], check=True)
subprocess.run([str(out / 'test.exe')], check=True)
if len(sys.argv) > 1:
    import os
    import runpy
    recipes = Path(sys.argv[1]).resolve()
    runpy.run_path(str(root / 'tools/select-resident-route.py'))['read_recipes'](recipes)
    env = os.environ.copy()
    env['NX_DYNAMIC_TEST_RECIPES'] = str(recipes)
    subprocess.run([str(out / 'test.exe')], check=True, env=env)
print(out)
