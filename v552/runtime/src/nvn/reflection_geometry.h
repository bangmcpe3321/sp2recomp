#pragma once
#include "ray_query_reflections.h"
#include "reflection_transform_cache.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
namespace nx::nvn {
// Position-only shader contract. Spans are renderer-owned upload copies,
// consumed immediately; no guest/upload pointers survive append().
struct ReflectionGeometry {
    ReflectionTransformCache cache;
    std::vector<RayQueryVertex> vertices;std::vector<uint32_t> indices;
    ReflectionCamera camera{};
    uint32_t width=0,height=0,draws=0;bool exhausted=false;
    explicit ReflectionGeometry(bool reuse=true):cache(reuse){}
    void clear(){vertices.clear();indices.clear();width=height=draws=0;exhausted=false;camera={};}
    bool append(std::span<const RayQueryVertex> source,std::span<const uint32_t> input,
                std::span<const float> model,std::span<const float> vp,uint32_t w,uint32_t h,uint64_t identity_hint=0){
        if(exhausted||source.empty()||source.size()>RayQueryReflections::max_triangles*3ull||input.empty()||input.size()%3||model.size()<12||vp.size()<44||
            w<640||h<360||w>1920||h>1080||std::abs(int64_t(w)*9-int64_t(h)*16)>16)return false;
        if(input.size()>RayQueryReflections::max_triangles*3ull-indices.size()){exhausted=true;return false;}
        for(unsigned i=0;i<12;++i)if(!std::isfinite(model[i])||!std::isfinite(vp[i]))return false;
        for(unsigned i=28;i<44;++i)if(!std::isfinite(vp[i]))return false;
        const auto* p=vp.data()+28;
        if(p[0]<=0||p[5]<=0||std::abs(p[0]*w-p[5]*h)>std::max(w,h)*0.01f||
           std::abs(p[1])+std::abs(p[2])+std::abs(p[3])+std::abs(p[4])+std::abs(p[6])+std::abs(p[7])>1e-6f||
           p[12]!=0||p[13]!=0||p[14]!=-1||p[15]!=0)return false;
        for(unsigned row=0;row<3;++row)for(unsigned other=0;other<3;++other){float dot=0;
            for(unsigned k=0;k<3;++k)dot+=vp[row*4+k]*vp[other*4+k];
            if(std::abs(dot-float(row==other))>0.0001f)return false;
        }
        if(draws){
            if(w!=width||h!=height)return false;
            for(unsigned i=0;i<12;++i)if(std::abs(camera.view[i/4][i%4]-vp[i])>0.001f)return false;
            for(unsigned i=0;i<16;++i)if(std::abs(camera.projection[i/4][i%4]-p[i])>1e-6f)return false;
        }
        const auto hash=cache.enabled?cache.key(source,input,model,identity_hint):0;
        const auto* cached=cache.find(hash,source,input,model);
        std::vector<RayQueryVertex> transformed;std::vector<uint32_t> local;
        if(!cached){
          std::vector<int32_t> remap(source.size(),-1);local.reserve(input.size());
          for(auto i:input){
            if(i>=source.size())return false;
            if(remap[i]<0){
                const auto v=source[i];if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z))return false;
                float position[3];for(unsigned row=0;row<3;++row){const auto* r=model.data()+row*4;
                    position[row]=std::fma(v.z,r[2],std::fma(v.y,r[1],v.x*r[0]))+r[3];
                    if(!std::isfinite(position[row])||std::abs(position[row])>1e6f)return false;}
                remap[i]=int32_t(transformed.size());transformed.push_back({position[0],position[1],position[2]});
            }
            local.push_back(uint32_t(remap[i]));
          }
        }
        const std::span<const RayQueryVertex> world=cached?std::span(cached->world):std::span(transformed);
        const std::span<const uint32_t> compact=cached?std::span(cached->local):std::span(local);
        if(world.size()>RayQueryReflections::max_triangles*3ull-vertices.size()){exhausted=true;return false;}
        if(!cached)cache.remember(hash,source,input,model,world,compact);
        if(!draws){
            std::memcpy(camera.view,vp.data(),sizeof camera.view);std::memcpy(camera.projection,p,sizeof camera.projection);
            for(unsigned i=0;i<3;++i){camera.eye_distance[i]=0;for(unsigned row=0;row<3;++row)camera.eye_distance[i]-=camera.view[row][i]*camera.view[row][3];}
            camera.eye_distance[3]=40000;camera.crop[2]=float(w);camera.crop[3]=float(h);
            camera.controls[0]=0.15f;camera.controls[1]=0.9999f;camera.controls[2]=0.05f;camera.controls[3]=0.1f;width=w;height=h;
        }
        const uint32_t base=uint32_t(vertices.size());vertices.insert(vertices.end(),world.begin(),world.end());
        for(auto i:compact)indices.push_back(base+i);++draws;return true;
    }
};
}
