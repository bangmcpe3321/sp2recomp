// Independent constant-radiance check for each admitted HDR attachment format.
// Values exceed 1.0 so accidental display clipping or gamma conversion fails.
static void hdr_overlay_fixture(VkDevice device,VkQueue queue,VkCommandPool pool,VkCommandBuffer command,VkFence fence,
    const VkPhysicalDeviceMemoryProperties& memory){
    using namespace nx::nvn::reflection_shaders;
    const VkExtent2D size{64,36},grid{16,9};const unsigned pixels=size.width*size.height;
    float by=2/std::sqrt(68.f),bz=8/std::sqrt(68.f);
    ReflectionCamera camera{{0,3,8,100},{{1,0,0,0},{0,bz,-by,-3*bz+8*by},{0,by,bz,-3*by-8*bz}},
        {{1.3f,0,0,0},{0,1.3f*16/9,0,0},{0,0,-1.0002f,-0.20002f},{0,0,-1,0}},
        {0,0,64,36},{1,0.95f,0.001f,0.01f}};
    for(auto format:{VK_FORMAT_B10G11R11_UFLOAT_PACK32,VK_FORMAT_R16G16B16A16_SFLOAT,VK_FORMAT_R32G32B32A32_SFLOAT}){
        ColorFixtureResources resources{device,memory};
        const unsigned pixel_bytes=format==VK_FORMAT_B10G11R11_UFLOAT_PACK32?4:format==VK_FORMAT_R16G16B16A16_SFLOAT?8:16;
        resources.image(resources.source,size,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,format);
        resources.image(resources.output,size,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_FORMAT_D32_SFLOAT,VK_IMAGE_ASPECT_DEPTH_BIT);
        resources.buffer(resources.upload,pixels*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        resources.buffer(resources.download,pixels*pixel_bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        ReflectionOverlay overlay(device,vkGetDeviceProcAddr,memory,overlay_vertex,overlay_fragment,format,grid);
        auto* depths=static_cast<float*>(resources.upload.mapped);std::vector<bool> reflected(pixels);
        for(unsigned y=0;y<size.height;++y)for(unsigned x=0;x<size.width;++x){const unsigned i=y*size.width+x;
            float view_y=(1-2*(y+0.5f)/size.height)/camera.projection[1][1],ray_y=bz*view_y-by;
            float distance=-3/ray_y;float d=(camera.projection[2][2]*-distance+camera.projection[2][3])/distance*0.5f+0.5f;
            reflected[i]=ray_y<0&&distance<100&&d>0&&d<1;depths[i]=reflected[i]?d:1.f;
        }
        auto barrier=[&](VkImage image,VkImageAspectFlags aspect,VkImageLayout from,VkImageLayout to,VkAccessFlags source,VkAccessFlags dest,VkPipelineStageFlags source_stage,VkPipelineStageFlags dest_stage){
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.srcAccessMask=source;b.dstAccessMask=dest;b.oldLayout=from;b.newLayout=to;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={aspect,0,1,0,1};
            vkCmdPipelineBarrier(command,source_stage,dest_stage,0,0,nullptr,0,nullptr,1,&b);
        };
        check(vkResetCommandPool(device,pool,0),"HDR overlay reset");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};check(vkBeginCommandBuffer(command,&begin),"HDR overlay begin");
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkClearColorValue base{{2,4,1,0.375f}},radiance{{4,8,2,0}};VkImageSubresourceRange color{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdClearColorImage(command,resources.source.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&base,1,&color);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        barrier(overlay.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdClearColorImage(command,overlay.layer_image(),VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&radiance,1,&color);
        barrier(overlay.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        barrier(resources.output.image,VK_IMAGE_ASPECT_DEPTH_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy depth_copy{};depth_copy.imageSubresource={VK_IMAGE_ASPECT_DEPTH_BIT,0,0,1};depth_copy.imageExtent={size.width,size.height,1};
        vkCmdCopyBufferToImage(command,resources.upload.buffer,resources.output.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&depth_copy);
        barrier(resources.output.image,VK_IMAGE_ASPECT_DEPTH_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        overlay.record(command,resources.source.view,resources.output.view,VK_IMAGE_LAYOUT_GENERAL,size,camera,0.25f,0.0002f);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        auto copy=depth_copy;copy.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;vkCmdCopyImageToBuffer(command,resources.source.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,resources.download.buffer,1,&copy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(command),"HDR overlay end");check(vkResetFences(device,1,&fence),"HDR overlay reset fence");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        check(vkQueueSubmit(queue,1,&submit,fence),"HDR overlay submit");if(vkWaitForFences(device,1,&fence,VK_TRUE,2'000'000'000ull)!=VK_SUCCESS)std::_Exit(1);
        auto decode_unsigned=[](unsigned code,unsigned mantissa){unsigned exponent=code>>mantissa,fraction=code&((1u<<mantissa)-1);return exponent?std::ldexp(1.f+float(fraction)/(1u<<mantissa),int(exponent)-15):std::ldexp(float(fraction),-14-int(mantissa));};
        unsigned changed=0,untouched=0;
        for(unsigned i=0;i<pixels;++i){float actual[4]{};
            if(pixel_bytes==4){uint32_t bits=static_cast<const uint32_t*>(resources.download.mapped)[i];actual[0]=decode_unsigned(bits&2047,6);actual[1]=decode_unsigned(bits>>11&2047,6);actual[2]=decode_unsigned(bits>>22,5);}
            else if(pixel_bytes==8){auto* values=static_cast<const uint16_t*>(resources.download.mapped)+i*4;for(unsigned k=0;k<4;++k)actual[k]=decode_unsigned(values[k]&32767,10)*(values[k]&32768?-1.f:1.f);}
            else std::memcpy(actual,static_cast<const float*>(resources.download.mapped)+i*4,sizeof actual);
            for(unsigned k=0;k<3;++k){const float expected=base.float32[k]*(reflected[i]?1.25f:1.f);require(std::isfinite(actual[k])&&std::abs(actual[k]-expected)<1e-5f,"HDR linear blend clipped or converted gamma");}
            if(pixel_bytes!=4)require(actual[3]==base.float32[3],"HDR overlay changed alpha");
            if(reflected[i])++changed;else ++untouched;
        }
        require(changed>100&&untouched>100,"HDR fixture lacks depth-rejected and reflected pixels");
        std::printf("PASS: HDR format %u, %u linear above-one pixels and %u untouched pixels; alpha retained where present\n",unsigned(format),changed,untouched);
    }
}
