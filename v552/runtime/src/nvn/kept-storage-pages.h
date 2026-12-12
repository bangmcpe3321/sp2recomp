#pragma once
#include <array>
#include <cstdint>
namespace nx::nvn {
// One bit per 64 KiB GPU address page, wrapping every 4 GiB. A set bit
// only means "check the original map". Eviction may leave extra bits.
// The owner holds g_handles_lock for all map/filter operations.
struct KeptStoragePages {
    std::array<uint64_t,1024> bits{};
    void add(uint64_t address) {
        const auto page=uint16_t(address>>16);
        bits[page>>6] |= uint64_t{1}<<(page&63);
    }
    bool possible(uint64_t base,uint64_t size) const {
        if(!size)return false;
        // Check every touched page, including unaligned edges. Very large
        // ranges and overflowing endpoints go through the full scan.
        if(size-1>UINT64_MAX-base)return true;
        const auto last=(base+size-1)>>16;
        const auto first=base>>16;
        if(last-first>=64)return true;
        for(auto i=first;i<=last;++i){
            const auto page=uint16_t(i);
            if(bits[page>>6] & (uint64_t{1}<<(page&63)))return true;
        }
        return false;
    }
    void reset(){bits.fill(0);}
};
}
