#include "upload_alignment_mask.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
uint64_t rng=0x726a558321ull,checks=0;
uint64_t random_value(){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;}
void verify(uint64_t offset,uint64_t alignment){
    const bool mask=nx::nvn::upload_alignment_uses_mask(alignment);
    assert(mask==(nx::nvn::upload_alignment_mask_on()&&!(alignment&(alignment-1))));
    assert(nx::nvn::upload_offset_aligned(offset,alignment,mask)==(offset%alignment==0));++checks;
}
int main(){
    assert(!nx::nvn::upload_alignment_uses_mask(0));
    for(uint64_t alignment=1;alignment<=2048;++alignment)
        for(uint64_t offset=0;offset<=4096;++offset)verify(offset,alignment);
    for(unsigned bit=0;bit<64;++bit)for(uint64_t offset:{uint64_t(0),uint64_t(1),UINT64_MAX,uint64_t(1)<<63})verify(offset,uint64_t(1)<<bit);
    for(unsigned n=0;n<200000;++n)verify(random_value(),(n&1)?uint64_t(1)<<(random_value()%64):(random_value()|1));
    std::printf("PASS upload alignment arithmetic: %llu exact comparisons, arbitrary nonzero alignments, power-of-two boundaries and 64-bit extremes; shortcut %s\n",(unsigned long long)checks,nx::nvn::upload_alignment_mask_on()?"on":"off");
}
