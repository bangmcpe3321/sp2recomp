// Conservative source-start bounds for upload invalidations. Collisions and
// stale entries widen the scan; no live snapshot can fall below the bound.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
namespace nx::nvn {
inline bool upload_invalidation_bounds_on(){
    static const bool on=[](){const char* e=std::getenv("NX_UPLOAD_INVALIDATION_BOUNDS");return e&&e[0]=='1';}();
    return on;
}
class UploadInvalidationBounds {
    static constexpr unsigned page_shift=12,slot_count=4096;
    struct Slot {uintptr_t minimum=0;uint64_t generation=0;};
    std::array<Slot,slot_count> slots_{};
    uint64_t generation_=1;
    bool unknown_=false;
    static unsigned hash(uintptr_t page){return unsigned((page^(page>>12))*0x9e3779b97f4a7c15ull)&(slot_count-1);}
public:
    void reset(){
        if(++generation_==0){slots_.fill({});generation_=1;}
        unknown_=false;
    }
    void add(uintptr_t begin,uint64_t size){
        if(!size||unknown_)return;
        if(size-1>UINTPTR_MAX-begin){unknown_=true;return;}
        const auto first=begin>>page_shift,last=(begin+size-1)>>page_shift;
        if(last-first>=16384){unknown_=true;return;}
        for(auto page=first;;++page){
            auto& slot=slots_[hash(page)];
            if(slot.generation!=generation_)slot={begin,generation_};
            else slot.minimum=std::min(slot.minimum,begin);
            if(page==last)break;
        }
    }
    uintptr_t first_possible(uintptr_t begin,uint64_t size,uintptr_t original)const{
        if(!size||unknown_||size-1>UINTPTR_MAX-begin)return original;
        const auto first=begin>>page_shift,last=(begin+size-1)>>page_shift;
        if(last-first>=256)return original;
        uintptr_t minimum=begin; // Keep all entries beginning inside the query.
        for(auto page=first;;++page){
            const auto& slot=slots_[hash(page)];
            if(slot.generation==generation_)minimum=std::min(minimum,slot.minimum);
            if(page==last)break;
        }
        return std::max(original,minimum);
    }
};
}
