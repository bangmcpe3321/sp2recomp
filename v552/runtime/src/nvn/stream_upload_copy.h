// Opt-in exact-bound streaming stores for large fresh upload payloads only.
#pragma once
#include "parallel_upload_prepare.h"
namespace nx::nvn {
inline bool stream_upload_copy_on(){static const bool on=[](){const char* e=std::getenv("NX_STREAM_UPLOAD_COPY");return e&&e[0]=='1';}();return on;}
inline size_t stream_upload_minimum(){static const size_t value=[](){
    const char* e=std::getenv("NX_STREAM_UPLOAD_MIN_KB");char* end=nullptr;unsigned long n=e?std::strtoul(e,&end,10):0;
    return size_t(e&&end&&!*end&&n>=4&&n<=1024?n:64)*1024;
}();return value;}
inline bool stream_copy_payload(uint8_t* dst,const uint8_t* src,size_t size){
#if defined(__SSE2__) || defined(_M_X64)
    // Prefix and tail are exact byte copies; vector loads never cross the
    // payload boundary. Streaming writes cover full, aligned cache lines.
    const size_t prefix=std::min(size,size_t((64-(reinterpret_cast<uintptr_t>(dst)&63))&63));
    if(prefix){std::memcpy(dst,src,prefix);dst+=prefix;src+=prefix;size-=prefix;}
    bool streamed=false;
    while(size>=64){
        const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
        const auto b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+16));
        const auto c=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+32));
        const auto d=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+48));
        _mm_stream_si128(reinterpret_cast<__m128i*>(dst),a);_mm_stream_si128(reinterpret_cast<__m128i*>(dst+16),b);
        _mm_stream_si128(reinterpret_cast<__m128i*>(dst+32),c);_mm_stream_si128(reinterpret_cast<__m128i*>(dst+48),d);
        src+=64;dst+=64;size-=64;streamed=true;
    }
    if(size)std::memcpy(dst,src,size);
    // Subsequent CPU reads of an upload are allowed too. Complete both store
    // and load ordering before returning, not just before Vulkan submission.
    if(streamed)_mm_mfence();
    return streamed;
#else
    if(size)std::memcpy(dst,src,size);return false;
#endif
}
struct StreamUploadCounters {uint64_t calls=0,payload=0;};
inline StreamUploadCounters g_stream_upload_counters;
inline void prepare_dedup_upload_bytes(uint8_t* dst,const uint8_t* src,size_t size,size_t padded){
    if(stream_upload_copy_on()&&!parallel_upload_prepare_on()&&src&&size>=stream_upload_minimum()&&parallel_upload_range_safe(dst,src,size,padded)){
        if(stream_copy_payload(dst,src,size)){++g_stream_upload_counters.calls;g_stream_upload_counters.payload+=size;}
        if(padded>size)std::memset(dst+size,0,padded-size);
    }else prepare_upload_bytes(dst,src,size,padded);
}
}
