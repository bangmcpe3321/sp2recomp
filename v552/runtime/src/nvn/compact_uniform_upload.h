// Robust-buffer-access2 may replace large zero tails with GPU bounds checks.
// The device query supplies BOTH UBO/SSBO checking alignments; zero means off.
#pragma once
#include <algorithm>
#include <cstdint>
namespace nx::nvn {
inline uint64_t compact_uniform_minimum(uint64_t size,uint64_t original,uint64_t alignment){
    if(!alignment||alignment>256||(alignment&(alignment-1))||size>65536)return original;
    alignment=std::max<uint64_t>(16,alignment);
    return (std::max<uint64_t>(size,1)+alignment-1)&~(alignment-1);
}
}
