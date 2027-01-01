// Included after the independent ray/triangle reference in the GPU test TU.
struct ColorFixtureResources {
    VkDevice device;VkPhysicalDeviceMemoryProperties memory;
    struct Image {VkImage image{};VkImageView view{};VkDeviceMemory memory{};};
    struct Buffer {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};};
    Image source,output;Buffer upload,download;VkSampler sampler{};
    uint32_t type(uint32_t bits,VkMemoryPropertyFlags flags){
        for(unsigned i=0;i<memory.memoryTypeCount;++i)if((bits>>i&1)&&(memory.memoryTypes[i].propertyFlags&flags)==flags)return i;
        throw std::runtime_error("color fixture memory type");
    }
    void image(Image& out,VkExtent2D size,VkImageUsageFlags usage,VkFormat format=VK_FORMAT_R8G8B8A8_UNORM,VkImageAspectFlags aspect=VK_IMAGE_ASPECT_COLOR_BIT){
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};ci.imageType=VK_IMAGE_TYPE_2D;ci.format=format;
        ci.extent={size.width,size.height,1};ci.mipLevels=ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;ci.usage=usage;
        check(vkCreateImage(device,&ci,nullptr,&out.image),"color fixture image");
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,out.image,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkAllocateMemory(device,&ai,nullptr,&out.memory),"color fixture image memory");check(vkBindImageMemory(device,out.image,out.memory,0),"color fixture bind image");
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};vi.image=out.image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=ci.format;vi.subresourceRange={aspect,0,1,0,1};
        check(vkCreateImageView(device,&vi,nullptr,&out.view),"color fixture image view");
    }
    void buffer(Buffer& out,size_t bytes,VkBufferUsageFlags usage){
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bi.size=bytes;bi.usage=usage;check(vkCreateBuffer(device,&bi,nullptr,&out.buffer),"color fixture buffer");
        VkMemoryRequirements req{};vkGetBufferMemoryRequirements(device,out.buffer,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ai.allocationSize=req.size;ai.memoryTypeIndex=type(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkAllocateMemory(device,&ai,nullptr,&out.memory),"color fixture buffer memory");check(vkBindBufferMemory(device,out.buffer,out.memory,0),"color fixture bind buffer");
        check(vkMapMemory(device,out.memory,0,bytes,0,&out.mapped),"color fixture map");
    }
    ~ColorFixtureResources(){
        if(sampler)vkDestroySampler(device,sampler,nullptr);
        for(auto* i:{&output,&source}){if(i->view)vkDestroyImageView(device,i->view,nullptr);if(i->image)vkDestroyImage(device,i->image,nullptr);if(i->memory)vkFreeMemory(device,i->memory,nullptr);}
        for(auto* b:{&download,&upload}){if(b->mapped)vkUnmapMemory(device,b->memory);if(b->buffer)vkDestroyBuffer(device,b->buffer,nullptr);if(b->memory)vkFreeMemory(device,b->memory,nullptr);}
    }
};
static void color_fixture(VkDevice device,VkQueue queue,VkCommandPool pool,VkCommandBuffer command,VkFence fence,
    const VkPhysicalDeviceMemoryProperties& memory,const VkPhysicalDeviceAccelerationStructurePropertiesKHR& limits,
    std::span<const uint32_t> shader,const char* color_shader_path,
    std::span<const RayQueryVertex> captured_vertices={},std::span<const uint32_t> captured_indices={}){
    std::ifstream input(color_shader_path,std::ios::binary);std::vector<char> bytes{std::istreambuf_iterator<char>(input),{}};
    require(!bytes.empty()&&bytes.size()%4==0,"color shader fixture input");std::vector<uint32_t> color_shader(bytes.size()/4);std::memcpy(color_shader.data(),bytes.data(),bytes.size());
    VkExtent2D source_size{96,72},output_size{32,18};
    std::vector<RayQueryVertex> vertices{{-8,0,-8},{8,0,-8},{8,0,8},{-8,0,8},
        {-8,0,-5},{8,0,-5},{8,6,-5},{-8,6,-5}};
    std::vector<uint32_t> indices{0,1,2,0,2,3,4,5,6,4,6,7};
    float by=2/std::sqrt(68.f),bz=8/std::sqrt(68.f);
    ReflectionCamera camera{{0,3,8,100},{{1,0,0,0},{0,bz,-by,-3*bz+8*by},{0,by,bz,-3*by-8*bz}},
        {{1.3f,0,0,0},{0,1.3f*16/9,0,0},{0,0,-1.0002f,-0.20002f},{0,0,-1,0}},
        {8,4,80,45},{0,0.95f,0.001f,0.01f}};
    std::vector<uint8_t> captured_pixels;
    const bool captured=!captured_vertices.empty();
    if(captured){
        const char* path=std::getenv("SP2_RT_CAPTURED_COLOR");require(path,"captured color fixture path");
        std::ifstream file(path,std::ios::binary);char magic[8]{};uint32_t sizes[4]{};
        file.read(magic,8);file.read(reinterpret_cast<char*>(sizes),sizeof sizes);
        require(std::memcmp(magic,"S2RTCOL1",8)==0&&sizes[0]&&sizes[1]&&uint64_t(sizes[0])*sizes[1]<=4096ull*4096&&
            sizes[2]&&sizes[3]&&uint64_t(sizes[2])*sizes[3]<=RayQueryReflections::max_samples,"captured color dimensions");
        source_size={sizes[0],sizes[1]};output_size={sizes[2],sizes[3]};
        file.read(reinterpret_cast<char*>(&camera),sizeof camera);
        captured_pixels.resize(size_t(sizes[0])*sizes[1]*4);file.read(reinterpret_cast<char*>(captured_pixels.data()),captured_pixels.size());
        require(bool(file)&&file.peek()==EOF,"captured color file length");
        vertices.assign(captured_vertices.begin(),captured_vertices.end());indices.assign(captured_indices.begin(),captured_indices.end());
    }
    ColorFixtureResources resources{device,memory};
    resources.image(resources.source,source_size,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    resources.image(resources.output,output_size,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    resources.buffer(resources.upload,source_size.width*source_size.height*4,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    resources.buffer(resources.download,output_size.width*output_size.height*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    auto* pixels=static_cast<uint8_t*>(resources.upload.mapped);
    for(unsigned y=0;y<source_size.height;++y)for(unsigned x=0;x<source_size.width;++x){auto* p=pixels+(y*source_size.width+x)*4;
        p[0]=uint8_t(x*255/source_size.width);p[1]=uint8_t(y*255/source_size.height);p[2]=uint8_t((x*7+y*3)%256);p[3]=255;}
    if(captured)std::memcpy(pixels,captured_pixels.data(),captured_pixels.size());
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};si.magFilter=si.minFilter=VK_FILTER_NEAREST;si.maxLod=0;
    si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device,&si,nullptr,&resources.sampler),"color fixture sampler");
    RayQueryReflections scene(device,vkGetDeviceProcAddr,memory,limits,shader,vertices,indices,color_shader);
    auto barrier=[&](ColorFixtureResources::Image& image,VkImageLayout from,VkImageLayout to,VkAccessFlags source,VkAccessFlags destination,VkPipelineStageFlags source_stage,VkPipelineStageFlags destination_stage){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.srcAccessMask=source;b.dstAccessMask=destination;b.oldLayout=from;b.newLayout=to;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image.image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(command,source_stage,destination_stage,0,0,nullptr,0,nullptr,1,&b);
    };
    auto linear=[](float c){c/=255;return c<=0.04045f?c/12.92f:std::pow((c+0.055f)/1.055f,2.4f);};
    auto encoded=[](float c){return 255*(c<=0.0031308f?c*12.92f:1.055f*std::pow(c,1/2.4f)-0.055f);};
    unsigned compared=0,changed=0,rejected=0;
    for(unsigned run=0;run<3;++run){
        camera.controls[0]=run==0?0:run==1?0.35f:1;
        check(vkResetCommandPool(device,pool,0),"color fixture reset command");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        check(vkBeginCommandBuffer(command,&begin),"color fixture begin");
        if(run==0){
            scene.record_build(command);
            barrier(resources.source,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={source_size.width,source_size.height,1};
            vkCmdCopyBufferToImage(command,resources.upload.buffer,resources.source.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
            barrier(resources.source,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        }
        barrier(resources.output,run?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,run?VK_ACCESS_TRANSFER_READ_BIT:0,VK_ACCESS_SHADER_WRITE_BIT,run?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        auto record=[&](const ReflectionCamera& c,VkExtent2D size){scene.record_color_reflections(command,c,resources.source.view,resources.sampler,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,source_size,resources.output.view,size);};
        if(run==0){
            auto reject=[&](const ReflectionCamera& c,VkExtent2D size){bool failed=false;try{record(c,size);}catch(const std::exception&){failed=true;}require(failed,"invalid color reflection input accepted");++rejected;};
            auto bad=camera;bad.crop[2]=float(source_size.width)+1;reject(bad,output_size);
            bad=camera;bad.controls[0]=1.1f;reject(bad,output_size);
            bad=camera;bad.projection[0][2]=0.1f;reject(bad,output_size);
            bad=camera;bad.view[0][0]=2;reject(bad,output_size);
            bad=camera;bad.eye_distance[0]=std::numeric_limits<float>::quiet_NaN();reject(bad,output_size);
            bad=camera;bad.crop[0]=0.5f;reject(bad,output_size);
            reject(camera,{1024,1024});
        }
        record(camera,output_size);
        barrier(resources.output,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={output_size.width,output_size.height,1};
        vkCmdCopyImageToBuffer(command,resources.output.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,resources.download.buffer,1,&copy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(command),"color fixture end");check(vkResetFences(device,1,&fence),"color fixture reset fence");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        check(vkQueueSubmit(queue,1,&submit,fence),"color fixture submit");
        auto status=vkWaitForFences(device,1,&fence,VK_TRUE,2'000'000'000ull);if(status!=VK_SUCCESS){std::fprintf(stderr,"color fixture GPU fence %d\n",status);std::fflush(stderr);std::_Exit(1);}
        const auto* actual=static_cast<const uint8_t*>(resources.download.mapped);
        if(captured){
            const char* prefix=std::getenv("SP2_RT_CAPTURED_COLOR");
            std::ofstream image(std::string(prefix)+"."+std::to_string(run)+".ppm",std::ios::binary);
            image<<"P6\n"<<output_size.width<<" "<<output_size.height<<"\n255\n";
            for(unsigned pixel=0;pixel<output_size.width*output_size.height;++pixel)image.write(reinterpret_cast<const char*>(actual+pixel*4),3);
        }
        for(unsigned y=0;y<output_size.height;++y)for(unsigned x=0;x<output_size.width;++x){
            float u=(float(x)+0.5f)/output_size.width,v=(float(y)+0.5f)/output_size.height;
            unsigned sx=unsigned(camera.crop[0])+(uint64_t(x)*2+1)*unsigned(camera.crop[2])/(uint64_t(output_size.width)*2),
                sy=unsigned(camera.crop[1])+(uint64_t(y)*2+1)*unsigned(camera.crop[3])/(uint64_t(output_size.height)*2);
            const uint8_t* base=pixels+(sy*source_size.width+sx)*4;const uint8_t* reflected_color=nullptr;
            const uint8_t* pixel=actual+(y*output_size.width+x)*4;
            require(pixel[3]==base[3],"reflection changed alpha");
            if(std::memcmp(pixel,base,3))++changed;
            if(!run)require(std::memcmp(pixel,base,4)==0,"zero strength changed source pixels");
            // Full small synthetic reference; bounded independent sampling for
            // large private scenes. Every zero-strength/alpha pixel is checked.
            if(captured&&(y*output_size.width+x)%127)continue;
            V vr{(u*2-1)/camera.projection[0][0],(1-v*2)/camera.projection[1][1],-1};
            const auto* m=camera.view;
            V incoming=norm({m[0][0]*vr.x+m[1][0]*vr.y+m[2][0]*vr.z,m[0][1]*vr.x+m[1][1]*vr.y+m[2][1]*vr.z,m[0][2]*vr.x+m[1][2]*vr.y+m[2][2]*vr.z});
            V eye{camera.eye_distance[0],camera.eye_distance[1],camera.eye_distance[2]};
            const float epsilon=camera.controls[2],maximum=camera.eye_distance[3];
            auto primary=intersect(eye,incoming,maximum,vertices,indices,epsilon);
            if(primary.hit){
                auto vertex=[&](unsigned n){auto a=vertices[indices[primary.primitive*3+n]];return V{a.x,a.y,a.z};};
                V n=norm(cross(sub(vertex(1),vertex(0)),sub(vertex(2),vertex(0))));
                if(std::abs(n.y)>=camera.controls[1]){
                    ReflectionSample sample{{eye.x,eye.y,eye.z,maximum},{0,0,0,0},{incoming.x,incoming.y,incoming.z,0}};
                    auto reflection=reference(sample,vertices,indices,epsilon,true);
                    if(reflection.hit){
                        auto at=[&](unsigned k){return vertices[indices[reflection.primitive*3+k]];};auto a=at(0),b=at(1),c=at(2);
                        float ub=reflection.barycentric_x,vb=reflection.barycentric_y;
                        V hit{a.x*(1-ub-vb)+b.x*ub+c.x*vb,a.y*(1-ub-vb)+b.y*ub+c.y*vb,a.z*(1-ub-vb)+b.z*ub+c.z*vb};
                        float vx=m[0][0]*hit.x+m[0][1]*hit.y+m[0][2]*hit.z+m[0][3],
                            vy=m[1][0]*hit.x+m[1][1]*hit.y+m[1][2]*hit.z+m[1][3],
                            vz=m[2][0]*hit.x+m[2][1]*hit.y+m[2][2]*hit.z+m[2][3];
                        float pu=(camera.projection[0][0]*vx/-vz)*0.5f+0.5f,pv=0.5f-(camera.projection[1][1]*vy/-vz)*0.5f;
                        if(vz<0&&pu>=0&&pu<1&&pv>=0&&pv<1){
                            V towards=sub(hit,eye);float distance=std::sqrt(dot(towards,towards));auto visible=intersect(eye,scale(towards,1/distance),maximum,vertices,indices,epsilon);
                            if(visible.hit&&(visible.primitive==reflection.primitive||std::abs(visible.distance-distance)<=std::max(camera.controls[3],distance*0.0001f)))
                                reflected_color=pixels+(unsigned(camera.crop[1]+pv*camera.crop[3])*source_size.width+unsigned(camera.crop[0]+pu*camera.crop[2]))*4;
                        }
                    }
                }
            }
            for(unsigned channel=0;channel<3;++channel){float expected=base[channel];
                if(reflected_color&&run)expected=encoded(linear(base[channel])*(1-camera.controls[0])+linear(reflected_color[channel])*camera.controls[0]);
                if(std::abs(float(pixel[channel])-std::round(expected))>1)std::fprintf(stderr,"Color reference mismatch run %u pixel %u,%u channel %u GPU %u CPU %.6f\n",run,x,y,channel,pixel[channel],expected);
                require(std::abs(float(pixel[channel])-std::round(expected))<=1,"GPU reflection color differs from independent CPU reference");}
            ++compared;
        }
    }
    require(changed>20,"color reflection fixture did not reflect visible colors");
    std::printf("PASS: %u GPU color pixels checked against CPU reference, %u changed samples, %u rejected camera/grid inputs; crop, zero-strength byte preservation, visibility, alpha and sRGB blending\n",compared,changed,rejected);
    if(captured)std::printf("Captured color: %ux%u source, %ux%u output, %zu static triangles, %llu backend allocation bytes; HUD/material classification unverified\n",source_size.width,source_size.height,output_size.width,output_size.height,indices.size()/3,(unsigned long long)scene.allocated_bytes());
}
