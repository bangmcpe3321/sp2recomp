// Immutable, lossless CPU backing. GPU modules and disk shader caches are unchanged.
#pragma once
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#endif

namespace nx::nvn {
class PackedShaderWords {
    struct Codec {
        size_t (*bound)(size_t)=nullptr;
        size_t (*compress)(void*,size_t,const void*,size_t,int)=nullptr;
        size_t (*decompress)(void*,size_t,const void*,size_t)=nullptr;
        unsigned (*error)(size_t)=nullptr;
        Codec() {
#ifdef _WIN32
            wchar_t path[32768];DWORD n=GetModuleFileNameW(nullptr,path,32768);
            if(!n||n>=32768)return;
            std::wstring file(path,n);auto slash=file.find_last_of(L"\\/");
            if(slash==std::wstring::npos)return;
            file.resize(slash+1);file+=L"libzstd.dll";
            HMODULE library=LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(!library)return;
            auto symbol=[&](const char* name){return GetProcAddress(library,name);};
#elif defined(__linux__)
            void* library=dlopen("libzstd.so.1",RTLD_NOW|RTLD_LOCAL);
            if(!library)return;
            auto symbol=[&](const char* name){return dlsym(library,name);};
#else
            return;
#endif
#if defined(_WIN32) || defined(__linux__)
            bound=reinterpret_cast<decltype(bound)>(symbol("ZSTD_compressBound"));
            compress=reinterpret_cast<decltype(compress)>(symbol("ZSTD_compress"));
            decompress=reinterpret_cast<decltype(decompress)>(symbol("ZSTD_decompress"));
            error=reinterpret_cast<decltype(error)>(symbol("ZSTD_isError"));
#endif
        }
        explicit operator bool()const{return bound&&compress&&decompress&&error;}
    };
    static const Codec& codec(){static const Codec value;return value;}
    std::vector<uint8_t> bytes_;
    size_t words_=0;
    uint64_t hash_=0;
    static uint64_t hash(const void* data,size_t size){
        auto* p=static_cast<const uint8_t*>(data);uint64_t h=0xcbf29ce484222325ull;
        while(size--)h=(h^*p++)*0x100000001b3ull;
        return h;
    }
public:
    bool empty()const{return bytes_.empty();}
    uint64_t resident_bytes()const{return bytes_.capacity();}
    uint64_t original_bytes()const{return words_*sizeof(uint32_t);}
#ifdef NX_PACKED_SHADER_TEST
    void corrupt_for_test(){if(!bytes_.empty())bytes_[0]^=0xff;}
#endif
    // Failure/incompressible input leaves the source untouched. Verify before
    // releasing it, then publish only immutable compressed bytes to readers.
    bool pack(std::vector<uint32_t>& source){
        if(!empty()||source.size()<1024||source.size()>(16u<<20))return false;
        const auto& api=codec();if(!api)return false;
        try {
            const size_t size=source.size()*sizeof(uint32_t);
            std::vector<uint8_t> packed(api.bound(size));
            const size_t n=api.compress(packed.data(),packed.size(),source.data(),size,1);
            if(api.error(n)||n>=size-size/4)return false;
            std::vector<uint32_t> verify(source.size());
            const size_t decoded=api.decompress(verify.data(),size,packed.data(),n);
            if(api.error(decoded)||decoded!=size||std::memcmp(verify.data(),source.data(),size))return false;
            std::vector<uint8_t>(packed.begin(),packed.begin()+n).swap(bytes_);
            words_=source.size();hash_=hash(source.data(),size);
            std::vector<uint32_t>().swap(source);
            return true;
        }catch(const std::bad_alloc&){return false;}
    }
    bool restore(std::vector<uint32_t>& out)const{
        if(empty()||!words_||words_>(16u<<20))return false;
        const auto& api=codec();if(!api)return false;
        std::vector<uint32_t> decoded(words_);
        const size_t size=words_*sizeof(uint32_t);
        const size_t n=api.decompress(decoded.data(),size,bytes_.data(),bytes_.size());
        if(api.error(n)||n!=size||hash(decoded.data(),size)!=hash_)return false;
        out.swap(decoded);return true;
    }
};
} // namespace nx::nvn
