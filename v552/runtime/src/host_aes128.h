// Opt-in acceleration for the version-checked SDK AES-128 EncryptBlock wrapper.
// Guest expanded keys, output bytes and v0/v1 side effects match the original.
#pragma once
#include <nx/cpu.h>
#include <cstdlib>
#include <cstring>
#if defined(__x86_64__) || defined(_M_X64)
#include <wmmintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#define NX_AES128_TARGET
#else
#include <cpuid.h>
#define NX_AES128_TARGET __attribute__((target("aes,sse2")))
#endif
#define NX_AES128_X64 1
#endif
namespace nx {
inline bool host_aes128_supported(){
#ifdef NX_AES128_X64
#ifdef _MSC_VER
    int regs[4]{};__cpuid(regs,1);return (uint32_t(regs[2])&(1u<<25))!=0;
#else
    unsigned a=0,b=0,c=0,d=0;return __get_cpuid(1,&a,&b,&c,&d)&&(c&(1u<<25));
#endif
#else
    return false;
#endif
}
inline bool host_aes128_enabled(){
    static const bool on=[](){
#ifdef NX_SOFT_CRYPTO
        return false;
#else
        const char* e=std::getenv("NX_HOST_AES");return e&&e[0]=='1'&&host_aes128_supported();
#endif
    }();return on;
}
#ifdef NX_AES128_X64
NX_AES128_TARGET inline void host_aes128_block(CPU& c){
    const auto* keys=reinterpret_cast<const __m128i*>(c.x[0]);
    __m128i state=_mm_loadu_si128(reinterpret_cast<const __m128i*>(c.x[3]));
    state=_mm_xor_si128(state,_mm_loadu_si128(keys));
    for(unsigned round=1;round<10;++round)state=_mm_aesenc_si128(state,_mm_loadu_si128(keys+round));
    const __m128i final_key=_mm_loadu_si128(keys+10);
    state=_mm_aesenclast_si128(state,final_key);
    std::memcpy(&c.v[1],&final_key,16);std::memcpy(&c.v[0],&state,16);
    std::memcpy(reinterpret_cast<void*>(c.x[1]),&state,16);
}
#endif
inline bool host_aes128_encrypt(CPU& c){
    if(!host_aes128_enabled())return false;
#ifdef NX_AES128_X64
    host_aes128_block(c);return true;
#else
    return false;
#endif
}
}
#ifdef NX_AES128_TARGET
#undef NX_AES128_TARGET
#endif
#ifdef NX_AES128_X64
#undef NX_AES128_X64
#endif
