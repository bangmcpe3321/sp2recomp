#include "reflection_image_capture.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
namespace nx::nvn {
namespace {
struct Format {uint32_t block=1,bytes=0;};
Format format_info(VkFormat f){
    switch(f){
    case VK_FORMAT_R8_UNORM:case VK_FORMAT_R8_SNORM:case VK_FORMAT_R8_UINT:case VK_FORMAT_R8_SINT:return {1,1};
    case VK_FORMAT_R8G8_UNORM:case VK_FORMAT_R8G8_SNORM:case VK_FORMAT_R8G8_UINT:case VK_FORMAT_R8G8_SINT:
    case VK_FORMAT_R16_SFLOAT:case VK_FORMAT_R16_UNORM:case VK_FORMAT_R16_SNORM:case VK_FORMAT_R16_UINT:case VK_FORMAT_R16_SINT:return {1,2};
    case VK_FORMAT_R8G8B8A8_UNORM:case VK_FORMAT_R8G8B8A8_SRGB:case VK_FORMAT_R8G8B8A8_SNORM:case VK_FORMAT_R8G8B8A8_UINT:case VK_FORMAT_R8G8B8A8_SINT:
    case VK_FORMAT_B8G8R8A8_UNORM:case VK_FORMAT_B8G8R8A8_SRGB:case VK_FORMAT_A2B10G10R10_UNORM_PACK32:case VK_FORMAT_A2B10G10R10_UINT_PACK32:
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32:case VK_FORMAT_R16G16_SFLOAT:case VK_FORMAT_R16G16_UNORM:case VK_FORMAT_R16G16_SNORM:
    case VK_FORMAT_R16G16_UINT:case VK_FORMAT_R16G16_SINT:case VK_FORMAT_R32_SFLOAT:case VK_FORMAT_R32_UINT:case VK_FORMAT_R32_SINT:case VK_FORMAT_D32_SFLOAT:return {1,4};
    case VK_FORMAT_R16G16B16A16_SFLOAT:case VK_FORMAT_R16G16B16A16_UNORM:case VK_FORMAT_R16G16B16A16_SNORM:
    case VK_FORMAT_R16G16B16A16_UINT:case VK_FORMAT_R16G16B16A16_SINT:case VK_FORMAT_R32G32_SFLOAT:return {1,8};
    case VK_FORMAT_R32G32B32A32_SFLOAT:return {1,16};
    case VK_FORMAT_BC1_RGB_UNORM_BLOCK:case VK_FORMAT_BC1_RGB_SRGB_BLOCK:case VK_FORMAT_BC1_RGBA_UNORM_BLOCK:case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
    case VK_FORMAT_BC4_UNORM_BLOCK:case VK_FORMAT_BC4_SNORM_BLOCK:return {4,8};
    case VK_FORMAT_BC2_UNORM_BLOCK:case VK_FORMAT_BC2_SRGB_BLOCK:case VK_FORMAT_BC3_UNORM_BLOCK:case VK_FORMAT_BC3_SRGB_BLOCK:
    case VK_FORMAT_BC5_UNORM_BLOCK:case VK_FORMAT_BC5_SNORM_BLOCK:case VK_FORMAT_BC6H_SFLOAT_BLOCK:case VK_FORMAT_BC6H_UFLOAT_BLOCK:
    case VK_FORMAT_BC7_UNORM_BLOCK:case VK_FORMAT_BC7_SRGB_BLOCK:return {4,16};
    default:return {};
    }
}
}
bool reflection_image_plan(const ReflectionImageSource& s,ReflectionImagePlan& result){
    auto f=format_info(s.format);
    if(!s.image||!f.bytes||!s.width||!s.height||s.width>4096||s.height>4096||s.depth!=1||!s.layers||s.layers>128||!s.levels||s.levels>13||
        s.samples!=VK_SAMPLE_COUNT_1_BIT||!(s.usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)||
        s.layout==VK_IMAGE_LAYOUT_UNDEFINED||s.layout==VK_IMAGE_LAYOUT_PREINITIALIZED||
        s.aspect!=(s.format==VK_FORMAT_D32_SFLOAT?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT))return false;
    unsigned maximum=1;for(auto n=std::max(s.width,s.height);n>1;n>>=1)++maximum;if(s.levels>maximum)return false;
    ReflectionImagePlan plan;
    for(unsigned level=0;level<s.levels;++level){
        const uint32_t w=std::max(1u,s.width>>level),h=std::max(1u,s.height>>level);
        const uint64_t size=uint64_t((w+f.block-1)/f.block)*((h+f.block-1)/f.block)*s.layers*f.bytes;
        const uint64_t alignment=std::max(4u,f.bytes);
        plan.bytes=(plan.bytes+alignment-1)&~(alignment-1);
        if(size>ReflectionImageCapture::allocation_limit-plan.bytes)return false;
        VkBufferImageCopy copy{};copy.bufferOffset=plan.bytes;copy.imageSubresource={s.aspect,level,0,s.layers};copy.imageExtent={w,h,1};
        plan.copies.push_back(copy);plan.bytes+=size;
    }
    result=std::move(plan);return true;
}
struct ReflectionImageCapture::Impl {
    VkDevice device;VkPhysicalDeviceMemoryProperties memory{};
#define DISPATCH(X) X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindBufferMemory) X(MapMemory) X(UnmapMemory) X(CmdPipelineBarrier) X(CmdCopyImageToBuffer) X(DeviceWaitIdle)
#define FIELD(n) PFN_vk##n n{};
    DISPATCH(FIELD)
#undef FIELD
    struct Item {ReflectionImageSource source;ReflectionImagePlan plan;VkBuffer buffer{};VkDeviceMemory allocation{};void* mapped{};};
    std::vector<Item> items;uint64_t bytes=0;bool recorded=false;
    Impl(VkDevice d,PFN_vkGetDeviceProcAddr proc,const VkPhysicalDeviceMemoryProperties& m):device(d),memory(m){
#define LOAD(n) n=reinterpret_cast<PFN_vk##n>(proc(d,"vk" #n));if(!n)throw std::runtime_error("missing image capture dispatch " #n);
        DISPATCH(LOAD)
#undef LOAD
#undef DISPATCH
    }
    void clear(){for(auto& i:items){if(i.mapped)UnmapMemory(device,i.allocation);if(i.buffer)DestroyBuffer(device,i.buffer,nullptr);if(i.allocation)FreeMemory(device,i.allocation,nullptr);}items.clear();bytes=0;recorded=false;}
    void barrier(VkCommandBuffer cb,const Item& i,VkImageLayout from,VkImageLayout to){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.oldLayout=from;b.newLayout=to;b.image=i.source.image;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.subresourceRange={i.source.aspect,0,i.source.levels,0,i.source.layers};
        b.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
    }
};
ReflectionImageCapture::ReflectionImageCapture(VkDevice d,PFN_vkGetDeviceProcAddr proc,const VkPhysicalDeviceMemoryProperties& m):impl(std::make_unique<Impl>(d,proc,m)){}
ReflectionImageCapture::~ReflectionImageCapture(){if(impl->recorded)impl->DeviceWaitIdle(impl->device);impl->clear();}
bool ReflectionImageCapture::prepare(std::span<const ReflectionImageSource> sources){
    auto& p=*impl;if(p.recorded||!p.items.empty()||sources.empty()||sources.size()>image_limit)return false;
    // Complete planning before any allocation.
    std::vector<ReflectionImagePlan> plans(sources.size());uint64_t payload=0;
    for(size_t n=0;n<sources.size();++n){if(!reflection_image_plan(sources[n],plans[n])||plans[n].bytes>allocation_limit-payload)return false;payload+=plans[n].bytes;}
    try{for(size_t n=0;n<sources.size();++n){
        p.items.push_back({sources[n],std::move(plans[n])});auto& i=p.items.back();
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};ci.size=i.plan.bytes;ci.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        if(p.CreateBuffer(p.device,&ci,nullptr,&i.buffer)!=VK_SUCCESS)throw std::runtime_error("capture buffer");
        VkMemoryRequirements req{};p.GetBufferMemoryRequirements(p.device,i.buffer,&req);
        if(req.size>allocation_limit-p.bytes)throw std::runtime_error("capture allocation cap");
        unsigned type=0;constexpr auto want=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        while(type<p.memory.memoryTypeCount&&(!(req.memoryTypeBits&(1u<<type))||(p.memory.memoryTypes[type].propertyFlags&want)!=want))++type;
        if(type==p.memory.memoryTypeCount)throw std::runtime_error("capture coherent memory");
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type;
        if(p.AllocateMemory(p.device,&ai,nullptr,&i.allocation)!=VK_SUCCESS)throw std::runtime_error("capture allocation");p.bytes+=req.size;
        if(p.BindBufferMemory(p.device,i.buffer,i.allocation,0)!=VK_SUCCESS||p.MapMemory(p.device,i.allocation,0,i.plan.bytes,0,&i.mapped)!=VK_SUCCESS)throw std::runtime_error("capture map");
        std::memset(i.mapped,0,size_t(i.plan.bytes));
    }}catch(...){p.clear();return false;}return true;
}
bool ReflectionImageCapture::record(VkCommandBuffer cb){
    auto& p=*impl;if(!cb||p.recorded||p.items.empty())return false;
    for(auto& i:p.items){p.barrier(cb,i,i.source.layout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);p.CmdCopyImageToBuffer(cb,i.source.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,i.buffer,uint32_t(i.plan.copies.size()),i.plan.copies.data());p.barrier(cb,i,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,i.source.layout);}
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    p.CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);p.recorded=true;return true;
}
bool ReflectionImageCapture::pending()const{return impl->recorded;}
uint64_t ReflectionImageCapture::allocated_bytes()const{return impl->bytes;}
bool ReflectionImageCapture::save_and_release(const std::string& directory){
    auto& p=*impl;if(!p.recorded)return false;bool ok=false;
    try{namespace fs=std::filesystem;auto output=fs::u8path(directory);if(!output.is_absolute())throw std::runtime_error("absolute capture path required");for(const auto& part:output)if(part=="..")throw std::runtime_error("capture traversal");
        for(auto at=output.parent_path();!at.empty();at=at.parent_path()){
            if(fs::is_symlink(fs::symlink_status(at)))throw std::runtime_error("linked capture path");
#ifdef _WIN32
            auto attr=GetFileAttributesW(at.c_str());if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_REPARSE_POINT))throw std::runtime_error("inaccessible/linked capture path");
#endif
            if(at==at.parent_path())break;
        }
        if(!fs::create_directory(output))throw std::runtime_error("capture output exists");
        std::ofstream meta(output/"images.json");meta<<"{\"version\":1,\"fence_retired\":true,\"allocated_bytes\":"<<p.bytes<<",\"images\":[";
        for(size_t n=0;n<p.items.size();++n){auto& i=p.items[n];const auto& s=i.source;const auto name="image-"+std::to_string(n)+".bin";std::ofstream file(output/name,std::ios::binary);file.write(static_cast<const char*>(i.mapped),i.plan.bytes);if(!file)throw std::runtime_error("capture write");
            if(n)meta<<',';meta<<"{\"file\":\""<<name<<"\",\"format\":"<<s.format<<",\"aspect\":"<<s.aspect<<",\"width\":"<<s.width<<",\"height\":"<<s.height<<",\"layers\":"<<s.layers<<",\"levels\":"<<s.levels<<",\"bytes\":"<<i.plan.bytes<<",\"restored_layout\":"<<s.layout<<",\"mips\":[";
            for(size_t m=0;m<i.plan.copies.size();++m){const auto& c=i.plan.copies[m];if(m)meta<<',';meta<<"{\"level\":"<<c.imageSubresource.mipLevel<<",\"offset\":"<<c.bufferOffset<<",\"width\":"<<c.imageExtent.width<<",\"height\":"<<c.imageExtent.height<<'}';}meta<<"]}";
        }meta<<"]}\n";if(!meta)throw std::runtime_error("capture metadata write");ok=true;
    }catch(...){ok=false;}p.clear();return ok;
}
}
