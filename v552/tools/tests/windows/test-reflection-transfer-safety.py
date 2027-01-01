"""Exercise production same-layout image barriers and sampler guards; no Vulkan device or game."""
from pathlib import Path
import subprocess
import uuid

root=Path(__file__).resolve().parents[3]
folder=root/'runtime/src/nvn'
copy=(folder/'nvn_copy.cpp').read_text()
vk=(folder/'nvn_vk.cpp').read_text()
image=(folder/'nvn_image.cpp').read_text()
pipeline=(folder/'nvn_pipeline.cpp').read_text()
sampler=(folder/'nvn_sampler.cpp').read_text()
def block(text,signature):
    start=text.index(signature);at=text.index('{',start)+1;end=at;depth=1
    while depth:
        depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[start:end]

source=r'''
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <atomic>
#include <mutex>
#include <vector>
struct GpuImage {VkImage image;VkImageAspectFlags aspect;VkImageLayout layout;
 bool texels=false;VkImageViewType view_type=VK_IMAGE_VIEW_TYPE_2D;uint32_t levels=1,layers=1;};
struct Texture {
 struct TexelWrite {uint32_t level,x,y,z,w,h,d;std::vector<uint8_t> data;};
 std::atomic<bool> has_writes{false};std::vector<TexelWrite> writes;
};
std::mutex& objects_lock(){static std::mutex m;return m;}
struct Upload {VkBuffer buffer;uint64_t offset;};
std::vector<std::vector<uint8_t>> uploads;
Upload upload(const uint8_t* data,size_t bytes,unsigned){uploads.emplace_back(data,data+bytes);return {(VkBuffer)1,uploads.size()-1};}
std::vector<uint8_t> texels(8);
unsigned copy_calls=0,last_copy_barrier=0;
struct SamplerInfo {uint32_t wrap[3]{};uint32_t min_filter=1,mag_filter=1,compare_func=0;
 float lod_bias=0,lod_min=0,lod_max=0,max_anisotropy=1;float border[4]{};};
template<size_t N> struct ByteKey {unsigned char b[N]{};bool operator==(const ByteKey& o)const{return std::memcmp(b,o.b,N)==0;}};
struct ByteKeyHash {template<size_t N> size_t operator()(const ByteKey<N>& k)const{size_t h=0;for(unsigned char c:k.b)h=h*131+c;return h;}};
unsigned calls=0,log_calls=0,create_calls=0;bool pass_open_value=false,mirror_capability=false;
VkImageMemoryBarrier seen{};VkSamplerCreateInfo last_create{};
bool pass_open_any(){return pass_open_value;}
void log(const char*,...){++log_calls;}
[[noreturn]] void gpu_hung(const char*){throw std::runtime_error("gpu_hung");}
bool vk_mirror_clamp_to_edge(){return mirror_capability;}
VkCompareOp vk_compare(uint32_t){return VK_COMPARE_OP_ALWAYS;}
VkDevice vk_device(){return reinterpret_cast<VkDevice>(uintptr_t(1));}
VKAPI_ATTR VkResult VKAPI_CALL fake_create_sampler(VkDevice,const VkSamplerCreateInfo* ci,const VkAllocationCallbacks*,VkSampler* out){
 ++create_calls;last_create=*ci;*out=reinterpret_cast<VkSampler>(uintptr_t(0x123));return VK_SUCCESS;
}
PFN_vkCreateSampler p_vkCreateSampler=fake_create_sampler;
void p_vkCmdPipelineBarrier(VkCommandBuffer,VkPipelineStageFlags src,VkPipelineStageFlags dst,VkDependencyFlags,
 uint32_t,const VkMemoryBarrier*,uint32_t,const VkBufferMemoryBarrier*,uint32_t n,const VkImageMemoryBarrier* b){
 assert(src==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT&&dst==VK_PIPELINE_STAGE_ALL_COMMANDS_BIT&&n==1);seen=*b;++calls;
}
'''+r'''
void p_vkCmdCopyBufferToImage(VkCommandBuffer,VkBuffer,VkImage,VkImageLayout layout,uint32_t count,const VkBufferImageCopy* r){
 assert(layout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL&&count==1);
 // The production batch must order every copy, including overlapping regions.
 assert(calls>last_copy_barrier);last_copy_barrier=calls;++copy_calls;
 const auto& bytes=uploads.at(r->bufferOffset);assert(r->imageExtent.width==bytes.size());
 assert(r->imageSubresource.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT&&r->imageSubresource.mipLevel==0);
 assert(r->imageOffset.x>=0&&size_t(r->imageOffset.x)+bytes.size()<=texels.size());
 std::copy(bytes.begin(),bytes.end(),texels.begin()+r->imageOffset.x);
}
'''+block(copy,'void general_barrier(')+block(image,'void transition(')+block(pipeline,'void apply_texel_writes(')+block(sampler,'VkSamplerAddressMode vk_wrap(')+block(sampler,'bool mirror_clamp_wrap(')+block(sampler,'VkSampler sampler_for(')+r'''
int main(){
 for(auto layout:{VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL}){
  GpuImage img{(VkImage)123,VK_IMAGE_ASPECT_COLOR_BIT,layout};calls=0;seen={};general_barrier({},img);
  assert(calls==1);
  assert(seen.oldLayout==layout&&seen.newLayout==layout&&seen.image==img.image);
  assert(seen.srcAccessMask==VK_ACCESS_MEMORY_WRITE_BIT);
  assert(seen.dstAccessMask==(VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT));
  assert(seen.srcQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED&&seen.dstQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED);
  assert(seen.subresourceRange.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT);
  assert(seen.subresourceRange.baseMipLevel==0&&seen.subresourceRange.levelCount==VK_REMAINING_MIP_LEVELS);
  assert(seen.subresourceRange.baseArrayLayer==0&&seen.subresourceRange.layerCount==VK_REMAINING_ARRAY_LAYERS);
 }
 for(auto layout:{VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL}){
  GpuImage img{(VkImage)124,VK_IMAGE_ASPECT_COLOR_BIT,layout};calls=0;seen={};transition({},img,layout);
  assert(calls==0&&img.layout==layout);
 }
 {
  GpuImage img{(VkImage)125,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
  calls=0;seen={};log_calls=0;pass_open_value=false;
  transition({},img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  assert(calls==1&&img.layout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  assert(seen.oldLayout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL&&seen.newLayout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  assert(seen.image==img.image&&seen.srcAccessMask==VK_ACCESS_MEMORY_WRITE_BIT);
  assert(seen.dstAccessMask==(VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT));
  assert(seen.srcQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED&&seen.dstQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED);
  assert(seen.subresourceRange.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT);
  assert(seen.subresourceRange.baseMipLevel==0&&seen.subresourceRange.levelCount==VK_REMAINING_MIP_LEVELS);
  assert(seen.subresourceRange.baseArrayLayer==0&&seen.subresourceRange.layerCount==VK_REMAINING_ARRAY_LAYERS);
  assert(log_calls==0);
  calls=0;log_calls=0;pass_open_value=true;
  transition({},img,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  assert(calls==1&&log_calls==1);
  pass_open_value=false;
 }
 {
  GpuImage img{(VkImage)126,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
  calls=0;seen={};transition({},img,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  assert(calls==1&&img.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  assert(seen.oldLayout==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL&&seen.newLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
 for(auto initial:{VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL}){
  GpuImage img{(VkImage)127,VK_IMAGE_ASPECT_COLOR_BIT,initial};Texture t;
  t.has_writes=true;t.writes={{0,0,0,0,4,1,1,{1,2,3,4}},
    {1,0,0,0,1,1,1,{99}}, // Invalid mip is consumed without upload/copy.
    {0,2,0,0,4,1,1,{5,6,7,8}}};
  calls=copy_calls=last_copy_barrier=0;uploads.clear();std::fill(texels.begin(),texels.end(),0);
  apply_texel_writes({},t,img);
  assert(copy_calls==2&&uploads.size()==2&&calls==3);
  assert(texels==std::vector<uint8_t>({1,2,5,6,7,8,0,0}));
  assert(img.layout==initial&&img.texels&&!t.has_writes.load()&&t.writes.empty());
  apply_texel_writes({},t,img);assert(calls==3&&copy_calls==2);
 }
 assert(vk_wrap(2)==VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE);
 assert(vk_wrap(3)==VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE);
 assert(vk_wrap(4)==VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE);
 assert(!mirror_clamp_wrap(0)&&!mirror_clamp_wrap(1)&&mirror_clamp_wrap(2)&&mirror_clamp_wrap(3)&&mirror_clamp_wrap(4)&&!mirror_clamp_wrap(5));
 {
  SamplerInfo mirror{};mirror.wrap[0]=2;
  mirror_capability=false;create_calls=0;log_calls=0;bool stopped=false;
  try{sampler_for(mirror,false);}catch(const std::runtime_error&){stopped=true;}
  assert(stopped&&create_calls==0&&log_calls==1);
  mirror_capability=true;
  VkSampler s=sampler_for(mirror,false);
  assert(s!=VK_NULL_HANDLE&&create_calls==1&&last_create.addressModeU==VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE);
  assert(sampler_for(mirror,false)==s&&create_calls==1);
  mirror_capability=false;create_calls=0;
  SamplerInfo clamp{};clamp.wrap[0]=0;
  assert(sampler_for(clamp,false)!=VK_NULL_HANDLE&&create_calls==1&&last_create.addressModeU==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
 }
  std::puts("PASS: production same-layout TRANSFER_DST barrier, overlapping queued texel writes, unchanged GENERAL/other no-ops, GENERAL barriers, mirror-clamp fail-stop/mapping; no GPU");
}
'''
source='#include <initializer_list>\n'+source
assert 'destination_unchanged' not in copy
for command in ['p_vkCmdCopyImage(cb','p_vkCmdBlitImage(cb']:
    assert copy.index('transition(cb, *src, sly);')<copy.index(command)
    assert copy.index('transition(cb, *dst, dly);')<copy.index(command)
    assert copy.index('if (same) general_barrier(cb, *src);')<copy.index(command)
assert copy.index('if (same) general_barrier(cb, *dst);')>copy.index('p_vkCmdBlitImage(cb')
assert 'if (img.layout == to && to != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) return;' in image
assert 'const bool mirror_clamp_to_edge=has_extension(dext,VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);' in vk
assert 'if(mirror_clamp_to_edge)\n        dexts.push_back(VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);' in vk
assert 'g_mirror_clamp_to_edge=mirror_clamp_to_edge;' in vk
assert 'bool vk_mirror_clamp_to_edge()' in vk
wraps=block(sampler,'VkSamplerAddressMode vk_wrap(')
assert 'case 2:' in wraps and 'case 3:' in wraps and 'case 4: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;' in wraps
sampler_fn=block(sampler,'VkSampler sampler_for(')
assert 'VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE' not in sampler_fn
assert sampler_fn.index('!vk_mirror_clamp_to_edge()')<sampler_fn.index('p_vkCreateSampler(')
assert sampler_fn.index('gpu_hung(')<sampler_fn.index('p_vkCreateSampler(')
draw=(folder/'nvn_draw.cpp').read_text()
end=block(draw,'void pass_end_only(')
assert end.index('counter_occlusion_end_pass(cb)')<end.index('g_rendering = false')<end.index('reflection_scene_capture_pass_ended(cb)')
native=(folder/'reflection_native_vertex.cpp').read_text()
record=block(native,'    void record()')
assert record.index('validate_readonly_inputs()')<record.index('replay::rebind_draw_sets(sets)')
assert 'generation==upload_overwrite_generation()' in native
assert 'written_upload_overlaps(input.buffer,input.offset,input.range)' in native
out=root/'build/ray-query'/('transfer-safety-'+uuid.uuid4().hex[:8]);out.mkdir()
cpp=out/'test.cpp';cpp.write_text(source);exe=out/'test.exe'
def posix(p):
    p=p.resolve();return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
subprocess.run(['wsl.exe','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-I/home/hexa/vkheaders/include',posix(cpp),'-o',posix(exe)],check=True)
subprocess.run([str(exe)],check=True)
print('PASS: production barrier placement, advertised mirror-clamp extension/guard, natural query-end ordering and deferred input invalidation guards')
