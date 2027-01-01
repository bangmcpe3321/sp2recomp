// Per-lookup native code pointers only. No heap ownership/object cache.
#pragma once
#include <nx/runtime.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
namespace nx::heap_dispatch {
inline std::atomic<unsigned long long> original_calls{},optimized_calls{},cache_hits{};
inline bool enabled(){static const bool on=[]{const char* p=std::getenv("NX_HEAP_DISPATCH_CACHE");return p&&p[0]=='1'&&!p[1]&&!std::getenv("NX_GUEST_LOWGUARD");}();return on;}
struct Hint{
    struct Entry{uint64_t target;Fn fn;};
    Entry entries[2];unsigned count{};uint64_t hits{};
    bool checked{};uint64_t base{},text_size{};Fn* table{};
    ~Hint(){if(hits)cache_hits.fetch_add(hits,std::memory_order_relaxed);}
    NX_INLINE void call(CPU& c,uint64_t target){
        for(unsigned i=0;i<count;++i)if(entries[i].target==target){++hits;entries[i].fn(c);return;}
        if(!checked){checked=true;if(const auto* module=module_named("main")){if(module->info&&module->table){base=module->base;text_size=module->info->text_size;table=module->table;}}}
        const auto offset=target-base;
        if(table&&!(offset&3)&&offset<text_size){if(Fn fn=table[offset>>2]){
            if(count<2)entries[count++]={target,fn};fn(c);return;}}
        nx::call(c,target);
    }
};
inline void report(){const char* p=std::getenv("NX_HEAP_DISPATCH_REPORT");if(!p||!*p)return;
    if(FILE* f=std::fopen(p,"w")){std::fprintf(f,"enabled,original_calls,optimized_calls,cache_hits\n%u,%llu,%llu,%llu\n",unsigned(enabled()),original_calls.load(),optimized_calls.load(),cache_hits.load());std::fclose(f);}}
}
