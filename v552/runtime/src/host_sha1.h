// Feature-gated x64 SHA instructions, then the Windows system SHA-1 provider.
// Cache digests stay identical; callers retain their scalar fallback.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#define NX_SHA1_TARGET
#else
#include <cpuid.h>
#define NX_SHA1_TARGET __attribute__((target("sha,ssse3,sse2")))
#endif
#define NX_SHA1_X64 1
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <limits>
#endif
namespace nx {
inline bool host_sha1_supported(){
#ifdef NX_SHA1_X64
#ifdef _MSC_VER
    int regs[4]{};__cpuid(regs,0);if(regs[0]<7)return false;
    __cpuidex(regs,7,0);if(!(uint32_t(regs[1])&(1u<<29)))return false;
    __cpuid(regs,1);return (uint32_t(regs[2])&(1u<<9))!=0;
#else
    unsigned a=0,b=0,c=0,d=0;
    return __get_cpuid_max(0,nullptr)>=7&&__get_cpuid_count(7,0,&a,&b,&c,&d)&&(b&(1u<<29))&&__get_cpuid(1,&a,&b,&c,&d)&&(c&(1u<<9));
#endif
#else
    return false;
#endif
}
#ifdef NX_SHA1_X64
NX_SHA1_TARGET inline void host_sha1_blocks(const uint8_t* data,size_t blocks,__m128i& abcd,__m128i& e){
    const auto reverse=_mm_set_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
    while(blocks--){
        const auto saved_abcd=abcd,saved_e=e;__m128i previous=abcd,words[4];
        for(unsigned group=0;group<20;++group){
            const unsigned at=group%4;
            if(group<4)words[at]=_mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(data+group*16)),reverse);
            else words[at]=_mm_sha1msg2_epu32(_mm_xor_si128(_mm_sha1msg1_epu32(words[at],words[(at+1)%4]),words[(at+2)%4]),words[(at+3)%4]);
            const auto message=group?_mm_sha1nexte_epu32(previous,words[at]):_mm_add_epi32(e,words[at]);
            previous=abcd;
            if(group<5)abcd=_mm_sha1rnds4_epu32(abcd,message,0);
            else if(group<10)abcd=_mm_sha1rnds4_epu32(abcd,message,1);
            else if(group<15)abcd=_mm_sha1rnds4_epu32(abcd,message,2);
            else abcd=_mm_sha1rnds4_epu32(abcd,message,3);
        }
        e=_mm_sha1nexte_epu32(previous,saved_e);abcd=_mm_add_epi32(abcd,saved_abcd);data+=64;
    }
}
NX_SHA1_TARGET inline void host_sha1_intrinsic(const void* input,size_t size,uint8_t (&out)[20]){
    auto abcd=_mm_set_epi32(0x67452301,0xefcdab89,0x98badcfe,0x10325476),e=_mm_set_epi32(0xc3d2e1f0,0,0,0);
    const auto* data=static_cast<const uint8_t*>(input);const auto full=size/64;
    if(full)host_sha1_blocks(data,full,abcd,e);
    uint8_t tail[128]{};const size_t rem=size%64;
    if(rem)std::memcpy(tail,data+full*64,rem);tail[rem]=0x80;
    const size_t bytes=rem<56?64:128;const uint64_t bits=uint64_t(size)*8;
    for(unsigned i=0;i<8;++i)tail[bytes-1-i]=uint8_t(bits>>(i*8));
    host_sha1_blocks(tail,bytes/64,abcd,e);
    const auto reverse=_mm_set_epi8(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(out),_mm_shuffle_epi8(abcd,reverse));
    const auto last=uint32_t(_mm_cvtsi128_si32(_mm_shuffle_epi32(e,0xff)));
    for(unsigned i=0;i<4;++i)out[16+i]=uint8_t(last>>(24-i*8));
}
#endif
inline bool host_sha1_system_digest(const void* data,size_t size,uint8_t (&out)[20]) {
#ifdef _WIN32
    struct Provider {
        HMODULE library=nullptr;
        BCRYPT_ALG_HANDLE algorithm=nullptr;
        using HashFunction=NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE,PUCHAR,ULONG,PUCHAR,ULONG,PUCHAR,ULONG);
        HashFunction hash=nullptr;
        decltype(&BCryptCloseAlgorithmProvider) close=nullptr;
        Provider() {
            library=LoadLibraryExW(L"bcrypt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(!library)return;
            const auto open=reinterpret_cast<decltype(&BCryptOpenAlgorithmProvider)>(GetProcAddress(library,"BCryptOpenAlgorithmProvider"));
            hash=reinterpret_cast<decltype(hash)>(GetProcAddress(library,"BCryptHash"));
            close=reinterpret_cast<decltype(close)>(GetProcAddress(library,"BCryptCloseAlgorithmProvider"));
            if(!open||!hash||!close||open(&algorithm,BCRYPT_SHA1_ALGORITHM,nullptr,0)<0)algorithm=nullptr;
        }
        ~Provider(){if(algorithm)close(algorithm,0);if(library)FreeLibrary(library);}
    };
    static Provider provider;
    if(provider.algorithm&&size<=std::numeric_limits<ULONG>::max()&&(!size||data))
        return provider.hash(provider.algorithm,nullptr,0,const_cast<PUCHAR>(static_cast<const uint8_t*>(data)),ULONG(size),out,20)>=0;
#endif
    return false;
}
inline bool host_sha1_digest(const void* data,size_t size,uint8_t (&out)[20]){
    if(size&&!data)return false;
#ifdef NX_SHA1_X64
    static const bool supported=host_sha1_supported();
    if(supported){host_sha1_intrinsic(data,size,out);return true;}
#endif
    return host_sha1_system_digest(data,size,out);
}
}
#ifdef NX_SHA1_TARGET
#undef NX_SHA1_TARGET
#undef NX_SHA1_X64
#endif
