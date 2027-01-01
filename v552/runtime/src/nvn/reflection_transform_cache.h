#pragma once
#include "ray_query_reflections.h"
#include <array>
#include <algorithm>
#include <cstring>
#include <new>
#include <vector>
namespace nx::nvn {
// Lossless CPU-only reuse. Identity/hash is only a candidate filter; all source
// vertex bytes, decoded indices and model bits must match before reuse. No guest,
// upload-ring or GPU pointers are retained. Camera data is deliberately excluded.
struct ReflectionTransformCache {
    static constexpr size_t byte_limit=8u<<20,entry_limit=256;
    struct Entry {
        uint64_t key=0,used=0;
        std::array<float,12> model{};
        std::vector<RayQueryVertex> source,world;
        std::vector<uint32_t> input,local;
        size_t bytes()const{return sizeof(Entry)+source.capacity()*sizeof(RayQueryVertex)+world.capacity()*sizeof(RayQueryVertex)+(input.capacity()+local.capacity())*sizeof(uint32_t);}
    };
    bool enabled;size_t retained_bytes=0;uint64_t clock=0,hits=0,misses=0,evictions=0;
    std::array<uint64_t,512> seen{};size_t seen_next=0;std::vector<Entry> entries;
    explicit ReflectionTransformCache(bool on=true):enabled(on){}
    static uint64_t key(std::span<const RayQueryVertex> source,std::span<const uint32_t> input,std::span<const float> model,uint64_t hint){
        uint64_t value=hint^uint64_t(source.size())*0x9e3779b97f4a7c15ull^uint64_t(input.size());
        for(unsigned i=0;i<12;++i){uint32_t bits;std::memcpy(&bits,&model[i],4);value=(value^bits)*1099511628211ull;}
        return value?value:1;
    }
    const Entry* find(uint64_t hash,std::span<const RayQueryVertex> source,std::span<const uint32_t> input,std::span<const float> model){
        if(!enabled)return nullptr;
        for(auto& e:entries)if(e.key==hash&&e.source.size()==source.size()&&e.input.size()==input.size()&&
            !std::memcmp(e.model.data(),model.data(),sizeof e.model)&&!std::memcmp(e.source.data(),source.data(),source.size_bytes())&&
            !std::memcmp(e.input.data(),input.data(),input.size_bytes())){e.used=++clock;++hits;return &e;}
        ++misses;return nullptr;
    }
    void remember(uint64_t hash,std::span<const RayQueryVertex> source,std::span<const uint32_t> input,std::span<const float> model,
                  std::span<const RayQueryVertex> world,std::span<const uint32_t> local){
        if(!enabled)return;
        if(std::find(seen.begin(),seen.end(),hash)==seen.end()){
            seen[seen_next]=hash;seen_next=(seen_next+1)%seen.size();return;
        } // admit only a repeated transform candidate, without direct-map conflicts
        for(const auto& e:entries)if(e.key==hash)return; // changing source falls back; never accumulate its versions
        if(sizeof(Entry)+source.size_bytes()+input.size_bytes()+world.size_bytes()+local.size_bytes()>byte_limit)return;
        try{
            Entry e;e.key=hash;e.used=++clock;std::memcpy(e.model.data(),model.data(),sizeof e.model);
            e.source.assign(source.begin(),source.end());e.input.assign(input.begin(),input.end());
            e.world.assign(world.begin(),world.end());e.local.assign(local.begin(),local.end());
            const auto bytes=e.bytes();if(bytes>byte_limit)return;
            while(!entries.empty()&&(retained_bytes>byte_limit-bytes||entries.size()>=entry_limit)){
                auto oldest=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.used<b.used;});
                retained_bytes-=oldest->bytes();entries.erase(oldest);++evictions;
            }
            entries.push_back(std::move(e));retained_bytes+=bytes;
        }catch(const std::bad_alloc&){/* Optional reuse may fail; the current draw still uses its fresh transform. */}
    }
    void release(){std::vector<Entry>().swap(entries);retained_bytes=0;seen.fill(0);seen_next=0;}
};
}
