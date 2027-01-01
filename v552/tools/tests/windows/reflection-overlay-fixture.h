// Uses the independent CPU ray/triangle reference from the containing GPU TU.
#include "nvn/reflection_overlay.h"
#include "nvn/reflection_shader_words.h"
static void overlay_fixture(VkDevice device,VkQueue queue,VkCommandPool pool,VkCommandBuffer command,VkFence fence,
    const VkPhysicalDeviceMemoryProperties& memory,const VkPhysicalDeviceAccelerationStructurePropertiesKHR& limits){
    using namespace nx::nvn::reflection_shaders;
    const VkExtent2D size{64,36},grid{16,9};const unsigned pixels=size.width*size.height;
    ColorFixtureResources resources{device,memory};
    resources.image(resources.source,size,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,VK_FORMAT_A2B10G10R10_UNORM_PACK32);
    resources.image(resources.output,size,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_FORMAT_D32_SFLOAT,VK_IMAGE_ASPECT_DEPTH_BIT);
    resources.buffer(resources.upload,pixels*8+grid.width*grid.height*16,VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    resources.buffer(resources.download,pixels*4+grid.width*grid.height*16,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    ReflectionOverlay overlay(device,vkGetDeviceProcAddr,memory,overlay_vertex,overlay_fragment,VK_FORMAT_A2B10G10R10_UNORM_PACK32,grid);
    std::vector<RayQueryVertex> vertices{{-8,0,-8},{8,0,-8},{8,0,8},{-8,0,8},{-8,0,-5},{8,0,-5},{8,6,-5},{-8,6,-5}};
    std::vector<uint32_t> indices{0,1,2,0,2,3,4,5,6,4,6,7};
    RayQueryReflections scene(device,vkGetDeviceProcAddr,memory,limits,rays,vertices,indices,layer,8);
    const auto allocated=scene.allocated_bytes()+overlay.allocated_bytes();
    require(allocated<=RayQueryReflections::memory_limit,"combined overlay budget");
    float by=2/std::sqrt(68.f),bz=8/std::sqrt(68.f);
    ReflectionCamera camera{{0,3,8,100},{{1,0,0,0},{0,bz,-by,-3*bz+8*by},{0,by,bz,-3*by-8*bz}},
        {{1.3f,0,0,0},{0,1.3f*16/9,0,0},{0,0,-1.0002f,-0.20002f},{0,0,-1,0}},
        {0,0,64,36},{1,0.95f,0.001f,0.01f}};
    auto* original=static_cast<uint32_t*>(resources.upload.mapped);auto* depth=static_cast<float*>(resources.upload.mapped)+pixels;
    for(unsigned y=0;y<size.height;++y)for(unsigned x=0;x<size.width;++x){
        unsigned i=y*size.width+x;original[i]=(x%2?900u:100u)|((y%2?800u:150u)<<10)|(((x*11+y*3)%1024)<<20)|((i%4)<<30);
    }
    auto incoming=[&](float u,float v){V ray{(u*2-1)/camera.projection[0][0],(1-v*2)/camera.projection[1][1],-1};return norm(V{ray.x,ray.y*bz+ray.z*by,-ray.y*by+ray.z*bz});};
    auto depth_at=[&](float distance,V ray){V p{ray.x*distance,3+ray.y*distance,8+ray.z*distance};
        float z=by*p.y+bz*p.z+camera.view[2][3];return (camera.projection[2][2]*z+camera.projection[2][3])/-z*0.5f+0.5f;};
    auto barrier=[&](VkImage image,VkImageAspectFlags aspect,VkImageLayout old,VkImageLayout next,VkAccessFlags from,VkAccessFlags to,VkPipelineStageFlags source,VkPipelineStageFlags destination){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.srcAccessMask=from;b.dstAccessMask=to;b.oldLayout=old;b.newLayout=next;b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.image=image;b.subresourceRange={aspect,0,1,0,1};
        vkCmdPipelineBarrier(command,source,destination,0,0,nullptr,0,nullptr,1,&b);
    };
    unsigned compared=0,changed=0,rejected_depth=0,untouched=0,checked_layers=0,partial_coverage=0,mixed_samples=0;
    for(unsigned run=0;run<6;++run){
        if(run==5){camera.projection[2][2]=-1.0000002f;camera.projection[2][3]=-0.0020000002f;}
        // Rebuild the same persistent AS allocation with changed geometry after
        // the preceding fence, exercising changed inputs without pipeline churn.
        if(run==2){vertices[6].y=4;vertices[7].y=4;}
        scene.replace_geometry(vertices,indices);
        require(scene.allocated_bytes()+overlay.allocated_bytes()==allocated,"geometry replacement reallocated resources");
        bool invalid=false;try{scene.replace_geometry(vertices,std::vector<uint32_t>{0,1,999});}catch(const std::exception&){invalid=true;}
        require(invalid,"invalid geometry replacement accepted");
        for(unsigned y=0;y<size.height;++y)for(unsigned x=0;x<size.width;++x){auto ray=incoming((x+0.5f)/size.width,(y+0.5f)/size.height);
            auto p=intersect({0,3,8},ray,100,vertices,indices,0.001f);
            float d=p.hit?depth_at(p.distance,ray):1.f;
            if(run>=3){float height=x>=size.width/2?1.f:0.f;float t=(height-3)/ray.y;d=t>0?depth_at(t,ray):1.f;}
            depth[y*size.width+x]=x<16?0.f:d;}
        // Independent reference layer: real ray intersections, visible color
        // lookup and predicted raster depth, before the full-resolution blend.
        std::vector<std::array<float,4>> expected_layer(grid.width*grid.height,{0,0,0,1e20f});
        for(unsigned y=0;y<grid.height;++y)for(unsigned x=0;x<grid.width;++x){
            auto ray=incoming((x+0.5f)/grid.width,(y+0.5f)/grid.height);auto p=intersect({0,3,8},ray,100,vertices,indices,0.001f);if(!p.hit)continue;
            auto at=[&](unsigned n){auto v=vertices[indices[p.primitive*3+n]];return V{v.x,v.y,v.z};};V n=norm(cross(sub(at(1),at(0)),sub(at(2),at(0))));if(std::abs(n.y)<0.95f)continue;
            ReflectionSample sample{{0,3,8,100},{0,0,0,0},{ray.x,ray.y,ray.z,0}};auto r=reference(sample,vertices,indices,0.001f,true);if(!r.hit)continue;
            auto a=vertices[indices[r.primitive*3]],b=vertices[indices[r.primitive*3+1]],c=vertices[indices[r.primitive*3+2]];float u=r.barycentric_x,v=r.barycentric_y;
            V hit{a.x*(1-u-v)+b.x*u+c.x*v,a.y*(1-u-v)+b.y*u+c.y*v,a.z*(1-u-v)+b.z*u+c.z*v};
            float vy=bz*hit.y-by*hit.z+camera.view[1][3],vz=by*hit.y+bz*hit.z+camera.view[2][3];
            float pu=camera.projection[0][0]*hit.x/-vz*0.5f+0.5f,pv=0.5f-camera.projection[1][1]*vy/-vz*0.5f;
            if(vz>=0||pu<0||pv<0||pu>=1||pv>=1)continue;
            unsigned sx=unsigned(pu*size.width),sy=unsigned(pv*size.height);V sample_ray=incoming((sx+0.5f)/size.width,(sy+0.5f)/size.height);
            auto visibility=intersect({0,3,8},sample_ray,100,vertices,indices,0.001f);
            if(!visibility.hit||visibility.primitive!=r.primitive||std::abs(depth[sy*size.width+sx]-depth_at(visibility.distance,sample_ray))>0.0002f)continue;
            auto packed=original[sy*size.width+sx];
            expected_layer[y*grid.width+x]={float(packed&1023)/1023,float((packed>>10)&1023)/1023,float((packed>>20)&1023)/1023,3+ray.y*p.distance};
        }
        if(run>=3)for(unsigned y=0;y<grid.height;++y)for(unsigned x=0;x<grid.width;++x){
            // A sharp signal, an empty column and a one-unit floor-height step:
            // smooth color/coverage without interpolating between floor levels.
            expected_layer[y*grid.width+x]=run==4||x==7?std::array<float,4>{0,0,0,1e20f}:
                std::array<float,4>{x%2?0.9f:0.1f,float(y)/float(grid.height-1),0.25f,x>=grid.width/2?1.f:0.f};
        }
        if(run>=3)std::memcpy(static_cast<uint8_t*>(resources.upload.mapped)+pixels*8,expected_layer.data(),expected_layer.size()*sizeof(expected_layer[0]));
        check(vkResetCommandPool(device,pool,0),"overlay reset");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};check(vkBeginCommandBuffer(command,&begin),"overlay begin");
        scene.record_build(command);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,run?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,run?VK_ACCESS_TRANSFER_READ_BIT:0,VK_ACCESS_TRANSFER_WRITE_BIT,run?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy color{};color.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};color.imageExtent={size.width,size.height,1};vkCmdCopyBufferToImage(command,resources.upload.buffer,resources.source.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&color);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        barrier(resources.output.image,VK_IMAGE_ASPECT_DEPTH_BIT,run?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,run?VK_ACCESS_SHADER_READ_BIT:0,VK_ACCESS_TRANSFER_WRITE_BIT,run?VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        auto dcopy=color;dcopy.bufferOffset=pixels*4;dcopy.imageSubresource.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;vkCmdCopyBufferToImage(command,resources.upload.buffer,resources.output.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&dcopy);
        barrier(resources.output.image,VK_IMAGE_ASPECT_DEPTH_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        barrier(overlay.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,run?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,run?VK_ACCESS_TRANSFER_READ_BIT:0,VK_ACCESS_SHADER_WRITE_BIT,run?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        scene.record_reflection_layer(command,camera,resources.source.view,overlay.sampler(),VK_IMAGE_LAYOUT_GENERAL,size,overlay.layer_view(),grid,resources.output.view,VK_IMAGE_LAYOUT_GENERAL);
        if(run>=3){
            barrier(overlay.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy injection{};injection.bufferOffset=pixels*8;injection.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};injection.imageExtent={grid.width,grid.height,1};
            vkCmdCopyBufferToImage(command,resources.upload.buffer,overlay.layer_image(),VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&injection);
            barrier(overlay.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }
        const float strength=run==0?0:run==1?0.35f:1;constexpr float tolerance=0.0002f;
        overlay.record(command,resources.source.view,resources.output.view,VK_IMAGE_LAYOUT_GENERAL,size,camera,strength,tolerance);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdCopyImageToBuffer(command,resources.source.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,resources.download.buffer,1,&color);
        barrier(overlay.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy layer_copy{};layer_copy.bufferOffset=pixels*4;layer_copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};layer_copy.imageExtent={grid.width,grid.height,1};
        vkCmdCopyImageToBuffer(command,overlay.layer_image(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,resources.download.buffer,1,&layer_copy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(command),"overlay end");check(vkResetFences(device,1,&fence),"overlay fence reset");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        check(vkQueueSubmit(queue,1,&submit,fence),"overlay submit");auto result=vkWaitForFences(device,1,&fence,VK_TRUE,2'000'000'000ull);if(result!=VK_SUCCESS)std::_Exit(1);
        const auto* actual=static_cast<const uint32_t*>(resources.download.mapped);const auto* actual_layer=reinterpret_cast<const float*>(actual+pixels);
        if(run==3)if(const char* prefix=std::getenv("SP2_RT_OVERLAY_PREVIEW")){
            std::ofstream before(std::string(prefix)+"-nearest.ppm",std::ios::binary),after(std::string(prefix)+"-smooth.ppm",std::ios::binary);
            before<<"P6\n"<<size.width<<" "<<size.height<<"\n255\n";after<<"P6\n"<<size.width<<" "<<size.height<<"\n255\n";
            auto encode=[](float c){return uint8_t(std::clamp(std::round(255*(c<=0.0031308f?c*12.92f:1.055f*std::pow(c,1/2.4f)-0.055f)),0.f,255.f));};
            for(unsigned y=0;y<size.height;++y)for(unsigned x=0;x<size.width;++x){unsigned i=y*size.width+x;
                const auto& nearest=expected_layer[(y/4)*grid.width+x/4];auto ray=incoming((x+0.5f)/size.width,(y+0.5f)/size.height);float t=(nearest[3]-3)/ray.y;
                bool visible=nearest[3]<=1e6f&&t>0&&depth[i]>0&&depth[i]<1&&std::abs(depth[i]-depth_at(t,ray))<=tolerance;
                for(unsigned k=0;k<3;++k){uint8_t a=encode(visible?nearest[k]:float((original[i]>>(k*10))&1023)/1023),b=encode(float((actual[i]>>(k*10))&1023)/1023);
                    before.write(reinterpret_cast<const char*>(&a),1);after.write(reinterpret_cast<const char*>(&b),1);}
            }
        }
        for(unsigned i=0;i<expected_layer.size();++i){
            require((actual_layer[i*4+3]>1e6f)==(expected_layer[i][3]>1e6f),"layer visibility mismatch");
            if(expected_layer[i][3]<=1e6f)for(unsigned k=0;k<4;++k)require(std::abs(actual_layer[i*4+k]-expected_layer[i][k])<1e-5f,"layer radiance/height differs from CPU reference");++checked_layers;
        }
        for(unsigned y=0;y<size.height;++y)for(unsigned x=0;x<size.width;++x){unsigned i=y*size.width+x;
            auto ray=incoming((x+0.5f)/size.width,(y+0.5f)/size.height);
            float lx=(x+0.5f)*grid.width/size.width-0.5f,ly=(y+0.5f)*grid.height/size.height-0.5f;
            int bx=int(std::floor(lx)),by_index=int(std::floor(ly));float fx=lx-bx,fy=ly-by_index,coverage=0;float radiance[3]{};unsigned contributors=0;
            float direction_z=by*ray.y+bz*ray.z,ray_y=ray.y/-direction_z;
            float denominator=depth[i]*2-1+camera.projection[2][2],view_distance=camera.projection[2][3]/denominator;
            float actual_height=3+ray_y*view_distance,height_tolerance=0.05f+std::abs(ray_y)*2*view_distance*view_distance*2.5e-7f/std::abs(camera.projection[2][3]);
            std::array<const std::array<float,4>*,4> selected{};float weights[4]{},anchor_height=0,anchor_error=1e30f,anchor_weight=-1;
            for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx){
                const auto& reflected=expected_layer[std::clamp(by_index+dy,0,int(grid.height)-1)*grid.width+std::clamp(bx+dx,0,int(grid.width)-1)];
                float weight=(dx?fx:1-fx)*(dy?fy:1-fy),distance=(reflected[3]-3)/ray.y;
                if(reflected[3]>1e6f||weight<=0||depth[i]<=0||depth[i]>=1)continue;
                float height_error=std::abs(reflected[3]-actual_height);
                if(height_error>height_tolerance){++rejected_depth;continue;}
                float predicted=depth_at(distance,ray);
                if(distance<=0||predicted<0||predicted>1||std::abs(depth[i]-predicted)>tolerance){++rejected_depth;continue;}
                unsigned at=dy*2+dx;selected[at]=&reflected;weights[at]=weight;
                if(height_error<anchor_error||(height_error==anchor_error&&weight>anchor_weight)){anchor_height=reflected[3];anchor_error=height_error;anchor_weight=weight;}
            }
            for(unsigned n=0;n<4;++n)if(selected[n]&&std::abs((*selected[n])[3]-anchor_height)<=0.05f){
                coverage+=weights[n];for(unsigned k=0;k<3;++k)radiance[k]+=(*selected[n])[k]*weights[n];++contributors;
                if(run==5)require((*selected[n])[3]==(x>=size.width/2?1.f:0.f),"normalized-depth bias mixed distinct floor levels");
            }
            bool visible=coverage>1e-6f;
            if(visible&&coverage<0.999f)++partial_coverage;
            if(contributors>1)++mixed_samples;
            require((actual[i]>>30)==(original[i]>>30),"overlay changed target alpha");
            if(!visible||!run){require(actual[i]==original[i],"overlay altered untouched high-resolution texel");++untouched;}
            if(run==4)require(actual[i]==original[i],"empty reflection layer changed scene");
            if(actual[i]!=original[i])++changed;
            for(unsigned k=0;k<3;++k){unsigned base=(original[i]>>(k*10))&1023;float expected=visible?base*(1-strength*coverage)+radiance[k]*1023*strength:float(base);
                require(std::abs(float((actual[i]>>(k*10))&1023)-std::round(expected))<=1,"RGB10A2 blend differs from independent CPU reference");}
            ++compared;
        }
    }
    require(changed>20&&rejected_depth>20&&untouched>pixels&&partial_coverage>20&&mixed_samples>20,"overlay fixture failed to exercise filtering/depth/preservation");
    std::printf("PASS: %u full-resolution RGB10A2 overlay pixels, %u CPU-checked ray-layer samples, %u changed, %u depth-rejected taps, %u exact untouched, %u partial-coverage pixels, %u mixed samples; bilinear depth-aware reconstruction, floor-step/empty-layer rejection, alpha/detail preservation; %llu combined allocation bytes\n",compared,checked_layers,changed,rejected_depth,untouched,partial_coverage,mixed_samples,(unsigned long long)allocated);
    {
        ReflectionOverlay high(device,vkGetDeviceProcAddr,memory,overlay_vertex,overlay_fragment,VK_FORMAT_A2B10G10R10_UNORM_PACK32,{640,360});
        require(high.allocated_bytes()<=(4ull<<20)&&allocated+high.allocated_bytes()<=RayQueryReflections::memory_limit,"high-quality layer budget");
        scene.replace_geometry(vertices,indices);check(vkResetCommandPool(device,pool,0),"max-grid reset");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};check(vkBeginCommandBuffer(command,&begin),"max-grid begin");scene.record_build(command);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        barrier(high.layer_image(),VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL,0,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        scene.record_reflection_layer(command,camera,resources.source.view,high.sampler(),VK_IMAGE_LAYOUT_GENERAL,size,high.layer_view(),high.layer_size(),resources.output.view,VK_IMAGE_LAYOUT_GENERAL);
        high.record(command,resources.source.view,resources.output.view,VK_IMAGE_LAYOUT_GENERAL,size,camera,0.35f,0.0002f);
        barrier(resources.source.image,VK_IMAGE_ASPECT_COLOR_BIT,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={size.width,size.height,1};
        vkCmdCopyImageToBuffer(command,resources.source.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,resources.download.buffer,1,&copy);
        VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(command),"max-grid end");check(vkResetFences(device,1,&fence),"max-grid fence");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        check(vkQueueSubmit(queue,1,&submit,fence),"max-grid submit");if(vkWaitForFences(device,1,&fence,VK_TRUE,2'000'000'000ull)!=VK_SUCCESS)std::_Exit(1);
        const auto* result=static_cast<const uint32_t*>(resources.download.mapped);
        for(unsigned i=0;i<pixels;++i)require((result[i]>>30)==(original[i]>>30),"max-grid changed target alpha");
        require(high.passing_samples()!=UINT64_MAX,"fenced visibility query unavailable");
        std::printf("PASS: 640x360 hardware layer dispatch, reconstruction and %u target alpha checks; %llu layer allocation bytes; no gameplay FPS claim\n",pixels,(unsigned long long)high.allocated_bytes());
    }
}
