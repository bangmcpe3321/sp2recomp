#include "nvn/reflection_image_capture.h"
#include <filesystem>
static void image_capture_fixture(VkDevice device,VkQueue queue,VkCommandBuffer cb,VkFence fence,const VkPhysicalDeviceMemoryProperties& memory){
    using namespace nx::nvn;namespace fs=std::filesystem;
    struct Image {ReflectionImageSource source;ReflectionImagePlan plan;VkDeviceMemory memory{};};
    std::vector<Image> images;
    unsigned checks=0;
    auto expect=[&](bool result,const char* text){++checks;require(result,text);};
    auto type_for=[&](uint32_t mask,VkMemoryPropertyFlags want){unsigned n=0;while(n<memory.memoryTypeCount&&(!(mask&(1u<<n))||(memory.memoryTypes[n].propertyFlags&want)!=want))++n;require(n<memory.memoryTypeCount,"capture fixture memory type");return n;};
    const VkFormat formats[]={VK_FORMAT_A2B10G10R10_UNORM_PACK32,VK_FORMAT_R16G16_SFLOAT,VK_FORMAT_R8_UNORM,VK_FORMAT_BC5_SNORM_BLOCK,VK_FORMAT_D32_SFLOAT};
    for(unsigned n=0;n<5;++n){Image image;auto& s=image.source;s.format=formats[n];s.width=n?7:128;s.height=n?5:72;s.layers=n==4?1:2;s.levels=3;s.samples=VK_SAMPLE_COUNT_1_BIT;s.aspect=n==4?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT;s.layout=n==1?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;s.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};ci.imageType=VK_IMAGE_TYPE_2D;ci.format=s.format;ci.extent={s.width,s.height,1};ci.mipLevels=s.levels;ci.arrayLayers=s.layers;ci.samples=s.samples;ci.tiling=VK_IMAGE_TILING_OPTIMAL;ci.usage=s.usage;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
        check(vkCreateImage(device,&ci,nullptr,&s.image),"capture fixture image");VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,s.image,&req);VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type_for(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);check(vkAllocateMemory(device,&ai,nullptr,&image.memory),"capture fixture image memory");check(vkBindImageMemory(device,s.image,image.memory,0),"capture fixture image bind");
        expect(reflection_image_plan(s,image.plan),"valid capture plan rejected");images.push_back(image);
    }
    ReflectionImagePlan unchanged;unchanged.bytes=42;
    for(unsigned mutation=0;mutation<13;++mutation){auto s=images[0].source;
        switch(mutation){case 0:s.image={};break;case 1:s.width=0;break;case 2:s.width=4097;break;case 3:s.layers=129;break;case 4:s.depth=2;break;case 5:s.levels=14;break;case 6:s.levels=12;break;case 7:s.samples=VK_SAMPLE_COUNT_4_BIT;break;case 8:s.usage=VK_IMAGE_USAGE_SAMPLED_BIT;break;case 9:s.layout=VK_IMAGE_LAYOUT_UNDEFINED;break;case 10:s.aspect=VK_IMAGE_ASPECT_STENCIL_BIT;break;case 11:s.format=VK_FORMAT_UNDEFINED;break;case 12:s.width=s.height=4096;s.layers=128;break;}
        expect(!reflection_image_plan(s,unchanged)&&unchanged.bytes==42&&unchanged.copies.empty(),"invalid plan mutated/accepted");
    }
    // A full 84-layer light-probe atlas with all six observed mips is bounded.
    auto atlas=images[0].source;atlas.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;atlas.width=atlas.height=256;atlas.layers=84;atlas.levels=6;
    ReflectionImagePlan atlas_plan;expect(reflection_image_plan(atlas,atlas_plan)&&atlas_plan.bytes==29352960,"light probe atlas plan");
    struct Buffer {VkBuffer buffer;VkDeviceMemory memory;void* ptr;};
    auto buffer=[&](uint64_t bytes,VkBufferUsageFlags usage){Buffer b{};VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};ci.size=bytes;ci.usage=usage;ci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;check(vkCreateBuffer(device,&ci,nullptr,&b.buffer),"fixture buffer");VkMemoryRequirements req{};vkGetBufferMemoryRequirements(device,b.buffer,&req);VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type_for(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);check(vkAllocateMemory(device,&ai,nullptr,&b.memory),"fixture buffer memory");check(vkBindBufferMemory(device,b.buffer,b.memory,0),"fixture buffer bind");check(vkMapMemory(device,b.memory,0,bytes,0,&b.ptr),"fixture buffer map");return b;};
    std::vector<Buffer> upload,after;
    for(unsigned n=0;n<images.size();++n){auto bytes=images[n].plan.bytes;upload.push_back(buffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT));after.push_back(buffer(bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT));std::memset(after.back().ptr,0,bytes);for(uint64_t p=0;p<bytes;++p)static_cast<uint8_t*>(upload.back().ptr)[p]=uint8_t(p*17+n*39+3);}
    auto barrier=[&](Image& i,VkImageLayout from,VkImageLayout to){VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.image=i.source.image;b.oldLayout=from;b.newLayout=to;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.subresourceRange={i.source.aspect,0,i.source.levels,0,i.source.layers};b.srcAccessMask=from==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;vkCmdPipelineBarrier(cb,from==VK_IMAGE_LAYOUT_UNDEFINED?VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT:VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);};
    std::vector<ReflectionImageSource> sources;for(const auto& i:images)sources.push_back(i.source);
    ReflectionImageCapture capture(device,vkGetDeviceProcAddr,memory);
    auto invalid=sources;invalid.back().levels=13;expect(!capture.prepare(invalid)&&capture.allocated_bytes()==0,"atomic prepare rejection");
    expect(capture.prepare(sources)&&capture.allocated_bytes()<=ReflectionImageCapture::allocation_limit,"prepare/cap");
    expect(!capture.prepare(sources)&&!capture.pending(),"duplicate prepare");
    check(vkResetCommandBuffer(cb,0),"capture fixture reset");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};check(vkBeginCommandBuffer(cb,&begin),"capture fixture begin");
    for(unsigned n=0;n<images.size();++n){auto& i=images[n];barrier(i,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);vkCmdCopyBufferToImage(cb,upload[n].buffer,i.source.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,i.plan.copies.size(),i.plan.copies.data());barrier(i,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,i.source.layout);}
    expect(capture.record(cb)&&capture.pending(),"record capture");expect(!capture.record(cb),"duplicate record");
    for(unsigned n=0;n<images.size();++n){auto& i=images[n];barrier(i,i.source.layout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);vkCmdCopyImageToBuffer(cb,i.source.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,after[n].buffer,i.plan.copies.size(),i.plan.copies.data());barrier(i,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,i.source.layout);}
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);check(vkEndCommandBuffer(cb),"capture fixture end");check(vkResetFences(device,1,&fence),"capture fixture reset fence");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cb;check(vkQueueSubmit(queue,1,&submit,fence),"capture fixture submit");check(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull),"capture fixture fence");
    auto output=fs::absolute(fs::path(std::getenv("SP2_RT_IMAGE_CAPTURE_OUTPUT")));expect(capture.save_and_release(output.string()),"fenced capture save");expect(!capture.pending()&&capture.allocated_bytes()==0,"fenced allocation release");
    unsigned compared=0;
    for(unsigned n=0;n<images.size();++n){auto& i=images[n];std::ifstream input(output/("image-"+std::to_string(n)+".bin"),std::ios::binary);std::vector<char> disk{std::istreambuf_iterator<char>(input),{}};expect(disk.size()==i.plan.bytes,"capture byte size");
        for(size_t m=0;m<i.plan.copies.size();++m){auto start=i.plan.copies[m].bufferOffset;auto end=m+1<i.plan.copies.size()?i.plan.copies[m+1].bufferOffset:i.plan.bytes;
            // Padding is not image data: compare only tightly packed mip texels.
            auto s=i.source;s.width=i.plan.copies[m].imageExtent.width;s.height=i.plan.copies[m].imageExtent.height;s.levels=1;ReflectionImagePlan mip;expect(reflection_image_plan(s,mip),"mip plan");end=start+mip.bytes;
            expect(!std::memcmp(disk.data()+start,static_cast<uint8_t*>(upload[n].ptr)+start,end-start),"GPU capture bytes differ");expect(!std::memcmp(static_cast<uint8_t*>(after[n].ptr)+start,static_cast<uint8_t*>(upload[n].ptr)+start,end-start),"capture changed source bytes/layout");compared+=end-start;
        }
        vkDestroyImage(device,i.source.image,nullptr);vkFreeMemory(device,i.memory,nullptr);
    }
    for(auto b:upload){vkUnmapMemory(device,b.memory);vkDestroyBuffer(device,b.buffer,nullptr);vkFreeMemory(device,b.memory,nullptr);}for(auto b:after){vkUnmapMemory(device,b.memory);vkDestroyBuffer(device,b.buffer,nullptr);vkFreeMemory(device,b.memory,nullptr);}
    std::printf("PASS: image capture %u checks, %u exact bytes, 5 formats, 3 mips, arrays/BC/depth, restored source layouts, fenced release; 64 MiB cap\n",checks,compared);
}
