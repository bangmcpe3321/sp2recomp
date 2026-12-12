// Conservative monotone source coverage. A negative answer may skip an exact
// invalidation scan; positive/unknown answers always retain the original walk.
#pragma once
#include "upload_range_filter.h"
#include <cstdlib>
namespace nx::nvn {
inline bool fine_upload_invalidation_on(){static const bool on=[](){const char* e=std::getenv("NX_FINE_UPLOAD_INVALIDATION");return e&&e[0]=='1';}();return on;}
class FineUploadInvalidationFilter {
    static constexpr unsigned shift=6,bits=1u<<18;
    std::array<uint64_t,bits/64> small_{};
    UploadRangeFilter large_;
    bool unknown_=false;
    static unsigned hash(uintptr_t line){return unsigned((line^(line>>18))*0x9e3779b97f4a7c15ull)&(bits-1);}
public:
    void reset(){small_.fill(0);large_.reset();unknown_=false;}
    void add(uintptr_t begin,uint64_t size){
        if(!size)return;
        if(size>512){large_.add(begin,size);return;}
        if(size-1>UINTPTR_MAX-begin){unknown_=true;return;}
        const auto first=begin>>shift,last=(begin+size-1)>>shift;
        for(auto line=first;;++line){const auto at=hash(line);small_[at>>6]|=uint64_t(1)<<(at&63);if(line==last)break;}
    }
    bool may_overlap(uintptr_t begin,uint64_t size)const{
        if(!size)return false;
        if(unknown_||size-1>UINTPTR_MAX-begin||large_.may_overlap(begin,size))return true;
        const auto first=begin>>shift,last=(begin+size-1)>>shift;
        if(last-first>=64)return true; // bounded query work; retain exact path
        for(auto line=first;;++line){const auto at=hash(line);if(small_[at>>6]&(uint64_t(1)<<(at&63)))return true;if(line==last)break;}
        return false;
    }
};
}
