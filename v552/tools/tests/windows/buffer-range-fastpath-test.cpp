#include "buffer_range_fastpath.h"
#include <map>
#include <vector>
#include <cstdio>
#include <cstdlib>
using namespace nx::nvn;
struct Region {uint64_t size;};
static void check(bool value){if(!value)std::abort();}
int main(){
    std::vector<uint8_t> bytes(4<<20);std::map<const uint8_t*,Region> regions;UploadRangeFilter filter;
    uint64_t random=0x72489572,checks=0;
    auto next=[&](){random^=random<<13;random^=random>>7;random^=random<<17;return random;};
    auto verify=[&](const uint8_t* p,uint64_t size){
        bool expected=false;const auto a=reinterpret_cast<uintptr_t>(p);
        for(auto& [lo,r]:regions){const auto b=reinterpret_cast<uintptr_t>(lo);expected|=p&&size&&a<b+r.size&&b<a+size;}
        check(written_range_overlaps(regions,p,size)==expected);
        check(!expected||filter.may_overlap(a,size));++checks;
    };
    for(unsigned trial=0;trial<16;++trial){
        regions.clear();filter.reset();
        for(unsigned i=0;i<128;++i){const auto* p=bytes.data()+i*8192+1+(next()%2047);const uint64_t size=1+next()%2048;regions.emplace(p,Region{size});filter.add(reinterpret_cast<uintptr_t>(p),size);}
        for(auto& [p,r]:regions){verify(p,r.size);verify(p+r.size,1);verify(p-1,1);verify(p-1,r.size+2);}
        for(unsigned i=0;i<12000;++i)verify(bytes.data()+next()%(bytes.size()-4096),next()%4096);
        // Removing entries leaves conservative bits; no false-negative answer.
        for(auto it=regions.begin();it!=regions.end();){it=regions.erase(it);if(it!=regions.end())++it;}
        for(unsigned i=0;i<1000;++i)verify(bytes.data()+next()%(bytes.size()-4096),next()%4096);
        verify(nullptr,0);verify(bytes.data(),0);
        check(written_range_overlaps(regions,reinterpret_cast<const uint8_t*>(UINTPTR_MAX-8),16));
    }
    filter.reset();filter.add(UINTPTR_MAX-8,16);check(filter.may_overlap(1024,1));
    check(sizeof filter<=17*1024);
    std::printf("PASS buffer range lookup/filter: %llu exact/brute-force checks, touching/merged-erased/overflow/null ranges; %zu fixed bytes\n",(unsigned long long)checks,sizeof filter);
}
