#include "stream_upload_copy.h"
#include <cassert>
#include <cstdio>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#endif
using namespace nx::nvn;
static unsigned checks=0;
static void check(size_t size,size_t tail,size_t source_shift,size_t destination_shift){
    std::vector<uint8_t> source(size+source_shift+64),actual(size+tail+destination_shift+128,0xa5),expected=actual;
    for(size_t n=0;n<source.size();++n)source[n]=uint8_t(n*31+7);
    auto* dst=actual.data()+destination_shift+32;auto* reference=expected.data()+destination_shift+32;
    const auto* src=source.data()+source_shift;
    stream_copy_payload(dst,src,size);if(tail)std::memset(dst+size,0,tail);
    serial_upload_prepare(reference,src,size,size+tail);assert(actual==expected);
    std::fill(actual.begin(),actual.end(),0xa5);
    prepare_dedup_upload_bytes(dst,src,size,size+tail);assert(actual==expected);++checks;
}
int main(){
    for(size_t dst=0;dst<64;++dst)for(size_t src:{size_t(0),size_t(1),size_t(3),size_t(15)})
        for(size_t n:{size_t(0),size_t(1),size_t(15),size_t(16),size_t(31),size_t(63),size_t(64),size_t(65),size_t(127),size_t(128),size_t(129)})check(n,17,src,dst);
    for(size_t dst:{size_t(0),size_t(1),size_t(15),size_t(31),size_t(63)})for(size_t src:{size_t(0),size_t(3),size_t(31)})
        for(size_t n:{size_t(4095),size_t(4096),size_t(16383),size_t(16384),size_t(65535),size_t(65536),size_t(65537),size_t(262144),size_t(1048589)})check(n,79,src,dst);
    std::vector<uint8_t> zeros(8192,0xa5);prepare_dedup_upload_bytes(zeros.data()+32,nullptr,0,4096);
    for(size_t n=0;n<zeros.size();++n)assert(zeros[n]==(n>=32&&n<4128?0:0xa5));
#if defined(_WIN32)
    SYSTEM_INFO info{};GetSystemInfo(&info);const size_t page=info.dwPageSize;
    auto* source=static_cast<uint8_t*>(VirtualAlloc(nullptr,page*4,MEM_RESERVE,PAGE_NOACCESS));
    auto* dest=static_cast<uint8_t*>(VirtualAlloc(nullptr,page*4,MEM_RESERVE,PAGE_NOACCESS));assert(source&&dest);
    assert(VirtualAlloc(source+page,page*2,MEM_COMMIT,PAGE_READWRITE));assert(VirtualAlloc(dest+page,page*2,MEM_COMMIT,PAGE_READWRITE));
    for(size_t n=0;n<page*2;++n)source[page+n]=uint8_t(n*13+3);
    DWORD old{};assert(VirtualProtect(source+page,page*2,PAGE_READONLY,&old));
    for(size_t n:{size_t(1),size_t(63),size_t(64),size_t(65),size_t(129),page-1,page,page+1,page*2-1,page*2}){
        auto* src=source+page*3-n;auto* dst=dest+page*3-n;
        stream_copy_payload(dst,src,n);assert(!std::memcmp(dst,src,n));
        prepare_dedup_upload_bytes(dst,src,n,n);assert(!std::memcmp(dst,src,n));++checks;
    }
    assert(VirtualFree(source,0,MEM_RELEASE)&&VirtualFree(dest,0,MEM_RELEASE));
#endif
    if(stream_upload_copy_on())assert(g_stream_upload_counters.calls>0);
    std::printf("PASS streaming upload copy: %u alignment/length/padding/canary checks; exact payload bounds, immediate CPU read parity, null/zero fallback and guarded Windows source/destination pages; enabled %u\n",checks,unsigned(stream_upload_copy_on()));
}
