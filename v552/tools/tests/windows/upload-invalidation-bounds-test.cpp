#include "upload_invalidation_bounds.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using nx::nvn::UploadInvalidationBounds;
struct Interval {uintptr_t begin;uint64_t size;};
uint64_t rng=0x87aaa342971ull,checks=0;
uint64_t random_value(){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;}
bool overlap(Interval a,Interval b){return a.size&&b.size&&(a.begin<=b.begin?b.begin-a.begin<a.size:a.begin-b.begin<b.size);}
int main(){
    auto bounds=std::make_unique<UploadInvalidationBounds>();
    bounds->add(0x20000000,32);bounds->add(0x80000000,1<<20);
    const auto first=bounds->first_possible(0x20000010,1,0x1ff00010);
    assert(first==0x20000000);++checks;
    bounds->reset();assert(bounds->first_possible(0x20000010,1,0x1ff00010)==0x20000010);++checks;
    bounds->add(UINTPTR_MAX-15,17);assert(bounds->first_possible(0x20000010,1,42)==42);++checks;
    bounds->reset();bounds->add(0,UINT64_MAX);assert(bounds->first_possible(0x20000010,1,42)==42);++checks;
    bounds->reset();bounds->add(0x1000,(64ull<<20)+4096);assert(bounds->first_possible(0x20000010,1,42)==42);++checks;
    bounds->reset();assert(bounds->first_possible(UINTPTR_MAX-15,17,42)==42);++checks;
    assert(bounds->first_possible(0x20000010,1<<20,42)==42);++checks;
    bounds->add(UINTPTR_MAX,0);assert(bounds->first_possible(0x20000010,1,42)==0x20000010);++checks;
    // Address relocation, overlapping sources, buckets shared by distant pages,
    // stale entries after erasure, and reset generations must never narrow past
    // a live source start. Old global-largest bounds remain a lower bound.
    for(unsigned submit=0;submit<256;++submit){
        bounds->reset();std::vector<Interval> live;uint64_t largest=0;
        const uintptr_t base=0x100000000ull+(random_value()&0xfffff000);
        for(unsigned step=0;step<1024;++step){
            if(step%4==0){
                Interval s{base+random_value()%(1<<25),1+random_value()%((step%16==0)?(1<<20):2048)};
                bounds->add(s.begin,s.size);live.push_back(s);largest=std::max(largest,s.size);
            }
            Interval q;
            if(step&1){const auto& s=live[random_value()%live.size()];q={s.begin+random_value()%s.size,1+random_value()%8192};}
            else q={base+random_value()%(1<<25),1+random_value()%8192};
            const auto original=q.begin>largest?q.begin-largest:0;
            const auto tighter=bounds->first_possible(q.begin,q.size,original);
            assert(tighter>=original&&tighter<=q.begin);
            for(const auto& s:live)if(overlap(s,q))assert(tighter<=s.begin);
            ++checks;
            if(step%113==112&&live.size()>8)live.erase(live.begin(),live.begin()+8);
        }
    }
    std::printf("PASS upload invalidation bounds: %llu source-start coverage checks, overlap, collisions, stale entries, reset, bounded huge ranges and overflow; %zu bytes fixed\n",(unsigned long long)checks,sizeof *bounds);
}
