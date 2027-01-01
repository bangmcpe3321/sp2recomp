// Used only by the exact-body-checked SDK 003969C4 experiment.
#pragma once
#include <nx/cpu.h>
#include <atomic>
#include <cstdio>

namespace nx::sdk_bulk {
struct Counts { std::atomic<uint64_t> calls[5]{}, bytes[5]{}; };
inline Counts counts;
// Windows WM_CLOSE uses ExitProcess and must call this explicitly from the
// existing normal-close save hook. atexit is only a fallback for other exits.
inline void report() {
    const char* path=std::getenv("NX_SDK_BULK_COPY_REPORT");
    if(!path || !*path)return;
    if(FILE* f=std::fopen(path,"w")) {
        std::fprintf(f,"path,calls,bytes\n");
        for(unsigned i=0;i<5;++i)std::fprintf(f,"%u,%llu,%llu\n",i,
            (unsigned long long)counts.calls[i].load(std::memory_order_relaxed),
            (unsigned long long)counts.bytes[i].load(std::memory_order_relaxed));
        std::fclose(f);
    }
}
inline bool enabled() {
    static const bool on=[] {
        const char* e=std::getenv("NX_SDK_BULK_COPY");
        const bool value=e && e[0]=='1' && e[1]==0 && !std::getenv("NX_GUEST_LOWGUARD");
        if(value)std::atexit(report);
        return value;
    }();
    return on;
}
inline bool eligible(uint64_t dst,uint64_t src,uint64_t size) {
    // Preserve the original for small, low, wrapped, identical or overlapping ranges.
    if(!enabled() || size<65536 || dst<0x10000 || src<0x10000)return false;
    if(size>UINT64_MAX-dst || size>UINT64_MAX-src)return false;
    return dst+size<=src || src+size<=dst;
}
inline void copy(uint64_t dst,uint64_t src,uint64_t bytes,unsigned path) {
    // Same ordinary RAM stores as nx::st; no NVN flush/tracking calls are removed.
    std::memcpy(reinterpret_cast<void*>(dst),reinterpret_cast<const void*>(src),size_t(bytes));
    counts.calls[path].fetch_add(1,std::memory_order_relaxed);
    counts.bytes[path].fetch_add(bytes,std::memory_order_relaxed);
}
inline void aligned32(CPU& c) {
    const uint64_t skip=(c.x[2]-64)&~uint64_t(31);
    copy(c.x[8],c.x[1],skip,0);
    c.x[8]+=skip;c.x[1]+=skip;c.x[2]-=skip;
}
inline void aligned16(CPU& c) {
    const uint64_t skip=(c.x[2]-64)&~uint64_t(15);
    copy(c.x[8],c.x[13],skip,1);
    c.x[8]+=skip;c.x[13]+=skip;c.x[2]-=skip;
}
inline void shifted16(CPU& c,unsigned prefix) {
    const uint64_t skip=(c.x[10]-64)&~uint64_t(15);
    copy(c.x[9],c.x[16]-16+prefix,skip,1+prefix);
    c.x[9]+=skip;c.x[16]+=skip;c.x[10]-=skip;
    c.x[12]=nx::ld<uint32_t>(c.x[16]-16);
}
} // namespace nx::sdk_bulk
