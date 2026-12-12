#include "fine_upload_invalidation.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using nx::nvn::FineUploadInvalidationFilter;
struct Interval { uintptr_t begin; uint64_t size; };
uint64_t rng=0x8739845971ull,checks=0;
uint64_t random_value(){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;}
bool overlap(Interval a,Interval b){
    return a.size&&b.size&&(a.begin<=b.begin?b.begin-a.begin<a.size:a.begin-b.begin<b.size);
}
int main(){
    auto filter=std::make_unique<FineUploadInvalidationFilter>();
    auto expect=[&](uintptr_t p,uint64_t n,bool value){assert(filter->may_overlap(p,n)==value);++checks;};
    filter->reset();expect(0x100040,32,false);
    filter->add(0x100040,32);expect(0x100040,32,true);expect(0x10005f,1,true);
    expect(0x100100,16,false); // Disjoint tiny write in the same 4-KiB page.
    expect(0x100040,0,false);
    filter->add(0x200fff,2);expect(0x200fff,1,true);expect(0x201000,1,true);
    filter->add(0x30003f,512);expect(0x30003f,1,true);expect(0x30023e,1,true);
    filter->reset();expect(0x100040,32,false);
    filter->add(0x400123,513);expect(0x400323,1,true);expect(0x400000,16,true);
    // Large/overflowing ranges retain the exact scan without unbounded loops.
    filter->reset();filter->add(UINTPTR_MAX-15,16);expect(UINTPTR_MAX,1,true);
    filter->reset();filter->add(UINTPTR_MAX-15,17);expect(0x100040,1,true);
    filter->reset();filter->add(0,UINT64_MAX);expect(0x100040,1,true);
    filter->reset();expect(UINTPTR_MAX-15,17,true);expect(0x100040,8192,true);
    filter->add(UINTPTR_MAX,0);expect(0x100040,1,false);
    // Conservative model: never reject an exact overlap across random mixed
    // source sizes, line/page boundaries, collisions and stale monotone bits.
    for(unsigned submit=0;submit<256;++submit){
        filter->reset();std::vector<Interval> sources;
        const uintptr_t base=0x100000000ull+(random_value()&0xfffff000);
        for(unsigned i=0;i<144;++i){
            Interval s{base+(random_value()%(1<<22)),i<128?1+random_value()%512:513+random_value()%32768};
            sources.push_back(s);filter->add(s.begin,s.size);
            expect(s.begin,1,true);expect(s.begin+s.size-1,1,true);
        }
        for(unsigned query=0;query<1024;++query){
            Interval q;
            if(query&1){const auto& s=sources[random_value()%sources.size()];q={s.begin+random_value()%s.size,1+random_value()%4096};}
            else q={base+random_value()%(1<<23),random_value()%8193};
            bool exact=false;for(const auto& s:sources)exact|=overlap(s,q);
            assert(!exact||filter->may_overlap(q.begin,q.size));++checks;
            if(query==512)sources.erase(sources.begin(),sources.begin()+64); // bits stay set after removal.
        }
    }
    std::printf("PASS fine invalidation: %llu negative-only coverage checks, boundaries, reset, overflow and stale bits; %zu bytes fixed\n",(unsigned long long)checks,sizeof *filter);
}
