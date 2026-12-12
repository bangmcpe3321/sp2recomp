#include "pipeline_recipe_store.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
using Store=nx::nvn::PipelineRecipeStore<64>;
static uint64_t checks=0;
static void check(bool v){++checks;if(!v)std::abort();}
int main(){
    Store store;Store::Record r;
    r.vertex.fill('1');r.vertex_digest.fill('a');r.fragment.fill('2');r.fragment_digest.fill('b');
    for(unsigned i=0;i<64;++i)r.state[i]=uint8_t(i*7);
    check(store.add(r));check(store.add(r));check(store.records().size()==1);
    const std::string settings(40,'c');auto original=store.encode(settings);Store restored;
    check(restored.decode(original,settings));check(restored.encode(settings)==original);
    auto bad=r;bad.vertex[3]='/';check(!store.add(bad));bad=r;bad.fragment.fill(0);check(!store.add(bad));
    bad.fragment_digest.fill(0);check(store.add(bad));
    for(size_t i=0;i<original.size();++i){auto corrupt=original;corrupt[i]^=0x5b;const auto before=restored.encode(settings);check(!restored.decode(corrupt,settings));check(restored.encode(settings)==before);}
    for(size_t n=0;n<original.size();++n){std::vector<uint8_t> truncated(original.begin(),original.begin()+n);check(!restored.decode(truncated,settings));}
    check(!restored.decode(original,std::string(40,'d')));check(!restored.decode(original,""));
    auto appended=original;appended.push_back(0);check(!restored.decode(appended,settings));
    // Header and bounds are checked before allocating records.
    auto oversize=original;for(unsigned i=0;i<4;++i)oversize[16+i]=0xff;check(!restored.decode(oversize,settings));
    Store full;for(uint32_t i=0;i<Store::limit;++i){auto item=r;std::memcpy(item.state.data(),&i,4);check(full.add(item));}
    auto last=r;uint32_t beyond=Store::limit;std::memcpy(last.state.data(),&beyond,4);check(!full.add(last));
    auto complete=full.encode(settings);Store copy;check(copy.decode(complete,settings));check(copy.records().size()==Store::limit);
    std::printf("PASS pipeline recipes: %llu checks; bounded records, round-trip, dedup, corruption/truncation/settings rejection, transactional decode\n",(unsigned long long)checks);
}
