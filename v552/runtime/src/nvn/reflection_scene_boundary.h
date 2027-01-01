#pragma once
#include <array>
#include <cstdint>
#include <span>
namespace nx::nvn {
// Native image identities, never guest texture addresses. No ownership or
// cross-frame retention: callers resolve the chosen source again at consumption.
struct ReflectionBoundaryImage {
    uint64_t identity=0;
    uint32_t format=0,width=0,height=0,layers=1,levels=1,depth=1,samples=1;
};
struct ReflectionBoundaryCandidate {
    ReflectionBoundaryImage color;
    uint64_t depth_identity=0;
    uint32_t producers=0;
};
class ReflectionSceneBoundary {
    std::array<ReflectionBoundaryCandidate,4> candidates_{};
    uint32_t count_=0;
    bool exhausted_=false;
    static bool plain(const ReflectionBoundaryImage& image){return image.identity&&image.width>=640&&image.height>=360&&image.width<=1920&&image.height<=1080&&image.layers==1&&image.levels==1&&image.depth==1&&image.samples==1;}
public:
    // Floating scene color -> normalized display color. Bloom/downsampling and
    // exposure reductions stay in the floating category and cannot trigger it.
    static bool hdr(uint32_t format){return format==97||format==109||format==122;}
    static bool display(uint32_t format){return format==37||format==43||format==64;}
    void clear(){candidates_={};count_=0;exhausted_=false;}
    bool producer(const ReflectionBoundaryImage& color,uint64_t depth_identity,bool admitted_camera_geometry){
        if(!depth_identity||!plain(color)||!hdr(color.format))return false;
        for(unsigned n=0;n<count_;n++)if(candidates_[n].color.identity==color.identity){auto& candidate=candidates_[n];
            if(!candidate.producers)return false; // inconsistent for the rest of this frame
            if(candidate.color.format!=color.format||candidate.color.width!=color.width||candidate.color.height!=color.height||candidate.depth_identity!=depth_identity){candidate.producers=0;return false;}
            if(!admitted_camera_geometry)return false;
            if(candidate.producers!=UINT32_MAX)++candidate.producers;return true;
        }
        if(!admitted_camera_geometry)return false;
        if(count_==candidates_.size()){exhausted_=true;return false;}candidates_[count_++]={color,depth_identity,1};return true;
    }
    const ReflectionBoundaryCandidate* consumer(const ReflectionBoundaryImage& target,std::span<const uint64_t> sampled_images,
                                                 bool depth_or_stencil,bool blending,bool complete_viewport)const{
        if(exhausted_||sampled_images.size()>128||depth_or_stencil||blending||!complete_viewport||!plain(target)||!display(target.format))return nullptr;
        const ReflectionBoundaryCandidate* result=nullptr;
        for(unsigned n=0;n<count_;n++){const auto& candidate=candidates_[n];if(!candidate.producers||candidate.color.identity==target.identity||candidate.color.width!=target.width||candidate.color.height!=target.height)continue;
            bool sampled=false;for(auto image:sampled_images)sampled|=image==candidate.color.identity;if(!sampled)continue;
            // Multiple independent scene inputs are ambiguous; don't guess from
            // draw counts or apply one scene's depth to another scene's color.
            if(result)return nullptr;result=&candidate;
        }
        return result;
    }
};
}
