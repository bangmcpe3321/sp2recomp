// Optional read-only upload lookup acceleration; never cache GPU-written bytes.
#pragma once
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include "upload_range_filter.h"
namespace nx::nvn {
inline bool buffer_range_fastpath_on(){
    static const bool on=[](){const char* e=std::getenv("NX_BUFFER_RANGE_FASTPATH");return e&&e[0]=='1'&&e[1]==0;}();return on;
}
// Regions are disjoint and ordered by source address. Answer overlap without
// constructing the vector needed later for GPU composition/merging.
template<class Regions> bool written_range_overlaps(const Regions& regions,const uint8_t* p,uint64_t size){
    if(!p||!size||regions.empty())return false;
    const auto begin=reinterpret_cast<uintptr_t>(p);
    if(size-1>UINTPTR_MAX-begin)return true;
    auto next=regions.upper_bound(p);
    if(next!=regions.begin()){
        const auto previous=std::prev(next);const auto lo=reinterpret_cast<uintptr_t>(previous->first);
        if(begin>=lo&&begin-lo<previous->second.size)return true;
    }
    return next!=regions.end()&&reinterpret_cast<uintptr_t>(next->first)-begin<size;
}
}
