#include "nvn/reflection_geometry.h"
#include <array>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
using namespace nx::nvn;
static void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(int argc,char** argv)try{
    ReflectionGeometry scene;std::vector<RayQueryVertex> vertices{{1,2,3},{0,0,0},{2,0,1}};std::vector<uint32_t> indices{2,0,1};
    std::array<float,12> model{0,0,1,10,0,1,0,20,-1,0,0,30};std::array<float,44> camera{};
    camera[0]=camera[5]=camera[10]=1;camera[28]=1;camera[33]=16.f/9;camera[38]=-1.0002f;camera[39]=-0.20002f;camera[42]=-1;
    require(scene.append(vertices,indices,model,camera,1280,720),"valid static draw rejected");
    require(scene.vertices[0].x==11&&scene.vertices[0].y==20&&scene.vertices[0].z==28&&scene.vertices[1].x==13&&scene.vertices[1].y==22&&scene.vertices[1].z==29,"model transform/index remap mismatch");
    require(scene.indices==std::vector<uint32_t>{0,1,2},"indices not compacted");
    unsigned rejected=0;
    auto reject=[&](const auto& v,const auto& i,const auto& m,const auto& c,unsigned w=1280,unsigned h=720){
        require(!scene.append(v,i,m,c,w,h),"invalid geometry accepted");require(scene.vertices.size()==3&&scene.indices.size()==3&&scene.draws==1,"rejected draw partially changed owned scene");++rejected;};
    reject(vertices,std::vector<uint32_t>{0,1,999},model,camera);reject(vertices,std::vector<uint32_t>{0,1},model,camera);
    auto bad_model=model;bad_model[0]=std::numeric_limits<float>::quiet_NaN();reject(vertices,indices,bad_model,camera);
    auto bad_camera=camera;bad_camera[0]=2;reject(vertices,indices,model,bad_camera);
    bad_camera=camera;bad_camera[30]=0.1f;reject(vertices,indices,model,bad_camera);
    bad_camera=camera;bad_camera[3]=1;reject(vertices,indices,model,bad_camera);
    auto bad_vertices=vertices;bad_vertices[2].z=std::numeric_limits<float>::infinity();reject(bad_vertices,indices,model,camera);
    reject(vertices,indices,std::span(model).first(11),camera);reject(vertices,indices,model,std::span(camera).first(40));
    reject(vertices,indices,model,camera,1600,1600);
    std::vector<uint32_t> too_many(RayQueryReflections::max_triangles*3,0);reject(vertices,too_many,model,camera);require(scene.exhausted,"budget exhaustion unreported");
    scene.clear();require(scene.vertices.empty()&&scene.indices.empty()&&!scene.draws&&!scene.exhausted&&!scene.width,"stage/frame reset retained geometry");
    std::printf("PASS: static transform/remap, %u invalid-input/atomicity cases, camera consistency, bounded scene and frame retirement\n",rejected);
    {
        ReflectionGeometry cached,original(false);unsigned comparisons=0;
        for(unsigned frame=0;frame<200;++frame){
            cached.clear();original.clear();auto view=camera;view[3]=float(frame)*0.01f;
            for(unsigned draw=0;draw<32;++draw){
                auto m=model;m[3]+=float(draw)*3;auto v=vertices;auto i=indices;
                if(draw==1)v[0].y+=float(frame%7)*0.125f; // same pointer/identity, changing source contents
                if(draw==2&&frame%2)std::swap(i[0],i[1]);
                if(draw==3)m[7]+=float(frame)*0.01f;
                bool a=cached.append(v,i,m,view,1280,720,draw+1),b=original.append(v,i,m,view,1280,720,draw+1);
                require(a==b&&a,"cache policy changed admission");++comparisons;
            }
            require(cached.indices==original.indices&&cached.vertices.size()==original.vertices.size()&&
                !std::memcmp(cached.vertices.data(),original.vertices.data(),cached.vertices.size()*sizeof(RayQueryVertex))&&
                !std::memcmp(&cached.camera,&original.camera,sizeof cached.camera),"cached geometry/camera differs from uncached reference");
        }
        require(cached.cache.hits>4000&&cached.cache.retained_bytes<=ReflectionTransformCache::byte_limit,"cache did not reuse bounded static inputs");
        // Entry and byte limits independently evict owned CPU snapshots.
        for(unsigned i=0;i<300;++i)for(unsigned repeat=0;repeat<2;++repeat){cached.clear();auto m=model;m[3]=float(i+1000);
            require(cached.append(vertices,indices,m,camera,1280,720,i+1000),"cache entry-pressure draw rejected");}
        require(cached.cache.entries.size()<=ReflectionTransformCache::entry_limit&&cached.cache.evictions,"cache entry bound not enforced");
        std::vector<RayQueryVertex> large(RayQueryReflections::max_triangles*3,{0,0,0});
        for(unsigned i=0;i<5;++i)for(unsigned repeat=0;repeat<2;++repeat){cached.clear();auto m=model;m[3]=float(i+2000);
            require(cached.append(large,indices,m,camera,1280,720,i+2000),"cache byte-pressure draw rejected");}
        require(cached.cache.retained_bytes<=ReflectionTransformCache::byte_limit,"cache data exceeds byte cap");
        auto hits=cached.cache.hits;cached.clear();require(cached.cache.hits==hits,"frame reset discarded reuse counters");
        cached.cache.release();require(cached.cache.entries.empty()&&!cached.cache.retained_bytes,"cache release retained source snapshots");
        std::printf("PASS: %u cached/uncached draw comparisons, camera/source/index/model changes, 8 MiB/256-entry caps, LRU eviction and explicit release\n",comparisons);
    }
    if(argc==3){
        std::ifstream input(argv[1],std::ios::binary);char magic[8];uint32_t count=0;input.read(magic,8);input.read(reinterpret_cast<char*>(&count),4);
        require(std::memcmp(magic,"S2RTGEO1",8)==0&&count<=2048,"private geometry fixture header");
        for(unsigned draw=0;draw<count;++draw){uint32_t sizes[4]{};input.read(reinterpret_cast<char*>(sizes),sizeof sizes);
            require(sizes[0]&&sizes[0]<=RayQueryReflections::max_triangles*3&&sizes[1]&&sizes[1]<=RayQueryReflections::max_triangles*3,"private draw bounds");
            std::vector<RayQueryVertex> v(sizes[0]);std::vector<uint32_t> i(sizes[1]);
            input.read(reinterpret_cast<char*>(model.data()),sizeof model);input.read(reinterpret_cast<char*>(camera.data()),sizeof camera);
            input.read(reinterpret_cast<char*>(v.data()),v.size()*sizeof(RayQueryVertex));input.read(reinterpret_cast<char*>(i.data()),i.size()*4);require(bool(input),"private draw length");
            require(scene.append(v,i,model,camera,sizes[2],sizes[3]),"captured supported draw rejected by live adapter");
        }
        require(input.peek()==EOF,"private fixture trailing bytes");
        std::ofstream out(argv[2],std::ios::binary);uint32_t sizes[]={uint32_t(scene.vertices.size()),uint32_t(scene.indices.size())};
        out.write(reinterpret_cast<const char*>(sizes),sizeof sizes);out.write(reinterpret_cast<const char*>(scene.vertices.data()),scene.vertices.size()*sizeof(RayQueryVertex));
        out.write(reinterpret_cast<const char*>(scene.indices.data()),scene.indices.size()*4);out.write(reinterpret_cast<const char*>(&scene.camera),sizeof scene.camera);require(bool(out),"private geometry output");
        std::printf("PASS: live CPU adapter assembled %u captured draws, %zu vertices, %zu triangles; no guest pointers retained\n",scene.draws,scene.vertices.size(),scene.indices.size()/3);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
