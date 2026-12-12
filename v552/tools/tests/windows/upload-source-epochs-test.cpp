#include "upload_source_epochs.h"
#include <cassert>
#include <cstdio>
#include <memory>
using nx::nvn::UploadSourceEpochs;
uint64_t rng=0x812a572845ull,checks=0;
uint64_t random_value(){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;}
bool overlap(uintptr_t a,uint64_t an,uintptr_t b,uint64_t bn){return an&&bn&&(a<=b?b-a<an:a-b<bn);}
int main(){
    auto versions=std::make_unique<UploadSourceEpochs>();uint64_t epoch=1;
    auto changed=[&](uintptr_t p,uint64_t n,uintptr_t w,uint64_t wn){
        const auto before=versions->snapshot(p,n,epoch);
        versions->write(w,wn,++epoch);
        const auto after=versions->snapshot(p,n,epoch);
        assert(after>=before);
        if(overlap(p,n,w,wn))assert(after!=before);
        ++checks;
    };
    const auto initial=versions->snapshot(0x100040,32,epoch);
    versions->write(0x200040,32,++epoch);assert(versions->snapshot(0x100040,32,epoch)==initial);++checks;
    changed(0x100fff,2,0x101000,1);changed(0x100fff,2,0x100fff,1);
    versions->reset(++epoch);assert(versions->snapshot(0x100040,32,epoch)==epoch);++checks;
    for(unsigned n=0;n<200000;++n){
        uintptr_t p=0x100000000ull+random_value()%(1<<26);uint64_t size=1+random_value()%4096;
        uintptr_t w;uint64_t bytes=1+random_value()%8192;
        if(n&1)w=p+random_value()%size;else w=0x100000000ull+random_value()%(1<<26);
        changed(p,size,w,bytes);
        if(n%113==0){auto before=versions->snapshot(p,size,epoch);versions->reset(++epoch);assert(versions->snapshot(p,size,epoch)!=before);++checks;}
    }
    for(auto write:std::array<std::pair<uintptr_t,uint64_t>,5>{{{0,16},{0x1000,0},{UINTPTR_MAX-15,17},{0x1000,2ull<<20},{0x1000,UINT64_MAX}}}){
        const auto before=versions->snapshot(0x100040,32,epoch);versions->write(write.first,write.second,++epoch);assert(versions->snapshot(0x100040,32,epoch)!=before);++checks;
    }
    for(auto query:std::array<std::pair<uintptr_t,uint64_t>,4>{{{0,32},{0x1000,0},{0x1000,4097},{UINTPTR_MAX-15,17}}}){
        assert(versions->snapshot(query.first,query.second,epoch+1)==epoch+1);++checks;
    }
    std::printf("PASS uniform source epochs: %llu overlap, hash collision, page boundary, reset, bounded fallback and overflow checks; %zu bytes fixed\n",(unsigned long long)checks,sizeof *versions);
}
