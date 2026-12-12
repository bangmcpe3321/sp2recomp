// Page collisions invalidate extra hints; they cannot preserve stale bytes.
// All epochs belong to the existing monotonically increasing upload clock.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
namespace nx::nvn {
class UploadSourceEpochs {
    static constexpr unsigned shift=12,slots=8192;
    std::array<uint64_t,slots> versions_{};
    uint64_t all_=1;
    static unsigned hash(uintptr_t page){return unsigned((page^(page>>13))*0x9e3779b97f4a7c15ull)&(slots-1);}
public:
    void reset(uint64_t epoch){all_=epoch;}
    void write(uintptr_t begin,uint64_t size,uint64_t epoch){
        if(!begin||!size||size-1>UINTPTR_MAX-begin){reset(epoch);return;}
        const auto first=begin>>shift,last=(begin+size-1)>>shift;
        if(last-first>=256){reset(epoch);return;}
        for(auto page=first;;++page){versions_[hash(page)]=epoch;if(page==last)break;}
    }
    uint64_t snapshot(uintptr_t begin,uint64_t size,uint64_t fallback)const{
        // Larger uniforms retain the original whole-cache invalidation clock.
        if(!begin||!size||size>4096||size-1>UINTPTR_MAX-begin)return fallback;
        const auto first=begin>>shift,last=(begin+size-1)>>shift;
        return std::max({all_,versions_[hash(first)],versions_[hash(last)]});
    }
};
}
