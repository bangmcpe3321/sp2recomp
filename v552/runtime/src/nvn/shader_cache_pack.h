// Read-only, process-lifetime mapping of locally prepared shaders. No Vulkan calls.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
namespace nx::nvn {
class ShaderCachePack {
    const uint8_t* data_=nullptr;
    uint64_t size_=0, payload_=0;
    uint32_t count_=0;
#ifdef _WIN32
    HANDLE file_=INVALID_HANDLE_VALUE, mapping_=nullptr;
#else
    int file_=-1;
#endif
    static uint32_t u32(const uint8_t* p){uint32_t v;std::memcpy(&v,p,4);return v;}
    static uint64_t u64(const uint8_t* p){uint64_t v;std::memcpy(&v,p,8);return v;}
    static uint64_t digest(const uint8_t* p,size_t n,uint64_t h=14695981039346656037ull){
        while(n--){h^=*p++;h*=1099511628211ull;}return h;
    }
    bool validate(){
        if(size_<64||std::memcmp(data_,"SP2PACK1",8)||u32(data_+8)!=1)return false;
        count_=u32(data_+12);payload_=u64(data_+16);
        if(!count_||count_>100000||payload_!=64ull+uint64_t(count_)*32||payload_>size_||u64(data_+24)!=size_)return false;
        for(unsigned i=40;i<64;++i)if(data_[i])return false;
        if(digest(data_+64,size_t(count_)*32)!=u64(data_+32))return false;
        uint64_t end=payload_,previous=0;
        for(uint32_t i=0;i<count_;++i){
            const auto* entry=data_+64+size_t(i)*32;
            const uint64_t key=u64(entry),offset=u64(entry+8);
            const uint32_t spv=u32(entry+16),resources=u32(entry+20);
            if((i&&key<=previous)||offset!=end||spv<20||spv>(64u<<20)||spv%4||resources>(32u<<20))return false;
            if(offset>size_||uint64_t(spv)+resources>size_-offset)return false;
            end=offset+spv+resources;previous=key;
        }
        return end==size_;
    }
public:
    ShaderCachePack()=default;
    ShaderCachePack(const ShaderCachePack&)=delete;
    ~ShaderCachePack(){close();}
    void close(){
#ifdef _WIN32
        if(data_)UnmapViewOfFile(data_);
        if(mapping_)CloseHandle(mapping_);
        if(file_!=INVALID_HANDLE_VALUE)CloseHandle(file_);
        mapping_=nullptr;file_=INVALID_HANDLE_VALUE;
#else
        if(data_)munmap(const_cast<uint8_t*>(data_),size_t(size_));
        if(file_>=0)::close(file_);file_=-1;
#endif
        data_=nullptr;size_=0;count_=0;payload_=0;
    }
    bool open(const std::filesystem::path& input){
        close();
        try{
            if(!input.is_absolute())return false;
            const auto path=input.lexically_normal();
            for(const auto& part:input)if(part=="..")return false;
            for(auto parent=path;!parent.empty();parent=parent.parent_path()){
                if(std::filesystem::is_symlink(std::filesystem::symlink_status(parent)))return false;
#ifdef _WIN32
                const DWORD attr=GetFileAttributesW(parent.c_str());
                if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_REPARSE_POINT))return false;
#endif
                if(parent==parent.parent_path())break;
            }
#ifdef _WIN32
            file_=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(file_==INVALID_HANDLE_VALUE)return false;
            BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER length{};
            if(!GetFileInformationByHandle(file_,&info)||(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))||!GetFileSizeEx(file_,&length)) {close();return false;}
            wchar_t final_path[32768]{};
            const DWORD n=GetFinalPathNameByHandleW(file_,final_path,32768,FILE_NAME_NORMALIZED);
            std::wstring actual(final_path);
            if(actual.rfind(L"\\\\?\\UNC\\",0)==0)actual=L"\\\\"+actual.substr(8);
            else if(actual.rfind(L"\\\\?\\",0)==0)actual.erase(0,4);
            if(!n||n>=32768||_wcsicmp(actual.c_str(),path.c_str())){close();return false;}
            size_=uint64_t(length.QuadPart);
            if(size_<64||size_>(8ull<<30)){close();return false;}
            mapping_=CreateFileMappingW(file_,nullptr,PAGE_READONLY,0,0,nullptr);
            if(!mapping_){close();return false;}
            data_=static_cast<const uint8_t*>(MapViewOfFile(mapping_,FILE_MAP_READ,0,0,0));
#else
            file_=::open(path.c_str(),O_RDONLY|O_NOFOLLOW);
            struct stat st{};
            if(file_<0||fstat(file_,&st)||!S_ISREG(st.st_mode)){close();return false;}
            size_=uint64_t(st.st_size);if(size_<64||size_>(8ull<<30)){close();return false;}
            auto* mapped=mmap(nullptr,size_t(size_),PROT_READ,MAP_PRIVATE,file_,0);
            data_=mapped==MAP_FAILED?nullptr:static_cast<const uint8_t*>(mapped);
#endif
            if(!data_||!validate()){close();return false;}
            return true;
        }catch(...){close();return false;}
    }
    uint32_t count()const{return count_;}
    std::vector<std::string> keys()const{
        static const char hex[]="0123456789abcdef";std::vector<std::string> result;
        result.reserve(count_);
        for(uint32_t i=0;i<count_;++i){auto value=u64(data_+64+size_t(i)*32);std::string key(16,'0');
            for(int n=15;n>=0;--n){key[n]=hex[value&15];value>>=4;}result.push_back(std::move(key));}
        return result;
    }
private:
    template<class Copy> bool read_payload(const std::string& hash,Copy copy)const{
        if(!data_||hash.size()!=16)return false;
        uint64_t key=0;
        for(char c:hash){unsigned digit=c>='0'&&c<='9'?unsigned(c-'0'):c>='a'&&c<='f'?unsigned(c-'a'+10):16;
            if(digit==16)return false;key=(key<<4)|digit;}
        uint32_t begin=0,end=count_;
        while(begin<end){const uint32_t mid=begin+(end-begin)/2;if(u64(data_+64+size_t(mid)*32)<key)begin=mid+1;else end=mid;}
        if(begin==count_)return false;
        const auto* entry=data_+64+size_t(begin)*32;if(u64(entry)!=key)return false;
        const auto* payload=data_+u64(entry+8);const uint32_t spv=u32(entry+16),metadata=u32(entry+20);
#ifdef _WIN32
        // Release only mapped payload pages after copying. They remain backed
        // by the immutable file, rather than inflating the game's working set.
        // VirtualUnlock intentionally returns ERROR_NOT_LOCKED for these pages:
        // https://learn.microsoft.com/windows/win32/api/memoryapi/nf-memoryapi-virtualunlock
        struct ReleasePages {const uint8_t* data;size_t size;
            ~ReleasePages(){VirtualUnlock(const_cast<uint8_t*>(data),size);}
        } release{payload,size_t(spv)+metadata};
#endif
        if(u32(payload)!=0x07230203||digest(payload,size_t(spv)+metadata)!=u64(entry+24))return false;
        return copy(payload,spv,metadata);
    }
public:
    bool read(const std::string& hash,std::string& bytes,std::string& resources)const{
        return read_payload(hash,[&](const uint8_t* payload,uint32_t spv,uint32_t metadata){
            bytes.assign(reinterpret_cast<const char*>(payload),spv);
            resources.assign(reinterpret_cast<const char*>(payload+spv),metadata);
            return true;
        });
    }
    bool read_words(const std::string& hash,std::vector<uint32_t>& words,std::string& resources)const{
        // Validate the same index, magic and full payload checksum, then copy
        // directly into aligned module storage instead of an intermediate string.
        return read_payload(hash,[&](const uint8_t* payload,uint32_t spv,uint32_t metadata){
            if(spv>(4u<<20)||metadata>128)return false;
            words.resize(spv/4);std::memcpy(words.data(),payload,spv);
            resources.assign(reinterpret_cast<const char*>(payload+spv),metadata);
            return true;
        });
    }
};
inline bool read_packed_shader(const std::string& hash,std::string& bytes,std::string& resources){
    static ShaderCachePack pack;
    static const bool ready=[](){
#ifdef _WIN32
        const wchar_t* path=_wgetenv(L"NX_SHADER_PACK_PATH");
        const bool ok=path&&*path&&pack.open(std::filesystem::path(path));
#else
        const char* path=std::getenv("NX_SHADER_PACK_PATH");
        const bool ok=path&&*path&&pack.open(std::filesystem::path(path));
#endif
        if(path&&*path)nx::log("nvn: mapped shader cache %s (%u stages); individual cache remains fallback",ok?"ready":"unavailable",pack.count());
        return ok;}();
    return ready&&pack.read(hash,bytes,resources);
}
}
