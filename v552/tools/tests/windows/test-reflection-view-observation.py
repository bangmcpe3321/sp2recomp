"""Exercise the production native-view observation against its actual cache key shape."""
from pathlib import Path
import subprocess
root=Path(__file__).resolve().parents[3]
source=(root/'runtime/src/nvn/nvn_pipeline.cpp').read_text()
start=source.index('bool inspect_sampled_view(')
end=source.index('{',start)+1
depth=1
while depth:
    depth+=(source[end]=='{')-(source[end]=='}')
    end+=1
fixture=r'''
#include "nvn/nvn_pipeline.h"
#include <map>
#include <tuple>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
namespace nx::nvn {
using SampledKey=std::tuple<VkImage,VkImageViewType,uint32_t,uint64_t,uint64_t,VkImageUsageFlags>;
std::map<SampledKey,VkImageView> g_sampled_views;
'''+source[start:end]+r'''
}
using namespace nx::nvn;
unsigned checks=0;
void check(bool value){++checks;if(!value)std::abort();}
int main(){
    GpuImage image;image.image=VkImage(uintptr_t(1));image.view=VkImageView(uintptr_t(2));image.width=image.height=256;image.levels=6;image.layers=84;image.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;image.aspect=VK_IMAGE_ASPECT_COLOR_BIT;image.view_type=VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    image.swizzle={VK_COMPONENT_SWIZZLE_G,VK_COMPONENT_SWIZZLE_R,VK_COMPONENT_SWIZZLE_ONE,VK_COMPONENT_SWIZZLE_ZERO};
    VkImageViewCreateInfo native{};check(inspect_sampled_view(image,image.view,native));check(native.components.r==VK_COMPONENT_SWIZZLE_IDENTITY&&native.components.g==VK_COMPONENT_SWIZZLE_IDENTITY);check(native.format==image.format&&native.viewType==image.view_type);check(native.subresourceRange.layerCount==84&&native.subresourceRange.levelCount==6);
    const auto before=native;check(!inspect_sampled_view(image,VK_NULL_HANDLE,native)&&!std::memcmp(&before,&native,sizeof native));
    check(!inspect_sampled_view(image,VkImageView(uintptr_t(3)),native)&&!std::memcmp(&before,&native,sizeof native));
    const uint32_t mapping=VK_COMPONENT_SWIZZLE_G|(VK_COMPONENT_SWIZZLE_R<<8)|(VK_COMPONENT_SWIZZLE_ONE<<16)|(VK_COMPONENT_SWIZZLE_ZERO<<24);
    auto range=[](unsigned base,unsigned levels,unsigned layer,unsigned layers){return uint64_t(base)|uint64_t(levels)<<16|uint64_t(layer)<<32|uint64_t(layers)<<48;};
    for(auto type:{VK_IMAGE_VIEW_TYPE_2D,VK_IMAGE_VIEW_TYPE_2D_ARRAY,VK_IMAGE_VIEW_TYPE_CUBE,VK_IMAGE_VIEW_TYPE_CUBE_ARRAY}){
        g_sampled_views.clear();g_sampled_views[{image.image,type,mapping,range(1,3,6,13),image.format,VK_IMAGE_USAGE_SAMPLED_BIT}]=VkImageView(uintptr_t(3));
        VkImageViewCreateInfo view{};check(inspect_sampled_view(image,VkImageView(uintptr_t(3)),view));check(view.components.r==VK_COMPONENT_SWIZZLE_G&&view.components.g==VK_COMPONENT_SWIZZLE_R&&view.components.b==VK_COMPONENT_SWIZZLE_ONE&&view.components.a==VK_COMPONENT_SWIZZLE_ZERO);
        check(view.subresourceRange.baseMipLevel==1&&view.subresourceRange.levelCount==3&&view.subresourceRange.baseArrayLayer==6);check(view.subresourceRange.layerCount==(type==VK_IMAGE_VIEW_TYPE_2D?1:type==VK_IMAGE_VIEW_TYPE_2D_ARRAY?13:type==VK_IMAGE_VIEW_TYPE_CUBE?6:12));
    }
    g_sampled_views.clear();g_sampled_views[{image.image,VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,mapping,range(0,6,6,0),image.format,VK_IMAGE_USAGE_SAMPLED_BIT}]=VkImageView(uintptr_t(3));check(inspect_sampled_view(image,VkImageView(uintptr_t(3)),native)&&native.subresourceRange.layerCount==78);
    for(auto invalid:{range(6,1,0,1),range(0,0,0,1),range(0,7,0,1),range(0,1,84,1),range(0,1,83,1)}){
        g_sampled_views.clear();g_sampled_views[{image.image,VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,mapping,invalid,image.format,VK_IMAGE_USAGE_SAMPLED_BIT}]=VkImageView(uintptr_t(3));auto value=before;check(!inspect_sampled_view(image,VkImageView(uintptr_t(3)),value)&&!std::memcmp(&value,&before,sizeof value));
    }
    // A failed alternate-view creation aliases the native view. Observe the
    // native identity, rather than the failed requested key's channel mapping.
    g_sampled_views.clear();g_sampled_views[{image.image,VK_IMAGE_VIEW_TYPE_2D,mapping,range(0,6,0,1),VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_USAGE_SAMPLED_BIT}]=image.view;check(inspect_sampled_view(image,image.view,native)&&native.components.r==VK_COMPONENT_SWIZZLE_IDENTITY&&native.format==image.format);
    std::printf("PASS: %u exact native-view/default/fallback, mip/layer/cube-range and atomic rejection checks; no Vulkan calls\n",checks);
}
'''
out=root/'build/ray-query'
out.mkdir(exist_ok=True,parents=True)
cpp=out/'reflection-view-observation-test.cpp'
cpp.write_text(fixture)
def posix(p):
    p=p.resolve()
    return '/mnt/'+p.drive[0].lower()+'/'+p.as_posix()[3:]
exe=out/'reflection-view-observation-test.exe'
subprocess.run(['wsl','-d','Ubuntu','--','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++','-std=c++20','-O1','-static','-DVK_USE_PLATFORM_WIN32_KHR','-I'+posix(root/'runtime/src'),'-I'+posix(root/'runtime/include'),'-I/home/hexa/vkheaders/include',posix(cpp),'-o',posix(exe)],check=True)
subprocess.run([str(exe)],check=True)
