#include "host_sha1.h"
#include "sha1-vectors.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
static std::string hex(const uint8_t (&bytes)[20]){
    const char digits[]="0123456789abcdef";std::string result;
    for(auto byte:bytes){result+=digits[byte>>4];result+=digits[byte&15];}return result;
}
int main(){
    std::vector<uint8_t> input((1<<20)+32);uint32_t random=0x12345678;
    for(auto& byte:input){random^=random<<13;random^=random>>17;random^=random<<5;byte=uint8_t(random);}
    std::atomic<bool> failed=false;
    auto check=[&](){for(const auto& test:sha1_vectors){
        uint8_t result[20];const auto* data=input.data()+test.offset;
        if(!nx::host_sha1_digest(data,test.size,result)||hex(result)!=test.expected)failed=true;
        const bool system=nx::host_sha1_system_digest(data,test.size,result);
#ifdef _WIN32
        if(!system)failed=true;
#endif
        if(system&&hex(result)!=test.expected)failed=true;
    }};
    check();std::vector<std::thread> threads;for(unsigned i=0;i<4;++i)threads.emplace_back(check);
    for(auto& thread:threads)thread.join();
    uint8_t result[20];if(nx::host_sha1_digest(nullptr,1,result))failed=true;
    if(!nx::host_sha1_digest(nullptr,0,result)||hex(result)!="da39a3ee5e6b4b0d3255bfef95601890afd80709")failed=true;
    if(failed)std::abort();
    std::printf("PASS SHA-1: %zu hashlib vectors, 4 concurrent readers, SHA instructions %s, null/empty/padding/unaligned/multiblock\n",sizeof(sha1_vectors)/sizeof(*sha1_vectors),nx::host_sha1_supported()?"available":"unavailable");
}
