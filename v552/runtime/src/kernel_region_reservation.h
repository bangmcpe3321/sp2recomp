// Bounded Windows kernel-region fallback. Existing host mappings are never replaced.
#pragma once
#include <array>
#include <cstdint>
namespace nx::kernel_region {
struct Range{uint64_t base{},size{};};
constexpr bool overlaps(Range a,Range b){
    if(!a.size||!b.size)return false;
    // Callers validate the candidate; conservatively reject malformed obstacles.
    if(a.size>UINT64_MAX-a.base||b.size>UINT64_MAX-b.base)return true;
    return a.base<b.base+b.size&&b.base<a.base+a.size;
}
inline constexpr std::array<uint64_t,6> fallback_bases={
    0x5200000000ull,0x5300000000ull,0x5400000000ull,
    0x5500000000ull,0x5600000000ull,0x5700000000ull};
template<class Reserve>
uint64_t choose(uint64_t preferred,uint64_t size,uint64_t lowest,uint64_t highest,
                const std::array<Range,4>& occupied,Reserve reserve){
    auto attempt=[&](uint64_t base){
        if(!size||base<lowest||base>highest||size>highest-base)return uint64_t(0);
        for(auto obstacle:occupied)if(overlaps({base,size},obstacle))return uint64_t(0);
        return reserve(base,size)?base:uint64_t(0);
    };
    if(auto base=attempt(preferred))return base;
    for(auto candidate:fallback_bases)if(candidate!=preferred)if(auto base=attempt(candidate))return base;
    return 0;
}
}
