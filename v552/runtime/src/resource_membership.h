// Exact specialization of one version-checked resource-array membership loop.
#pragma once
#include <nx/cpu.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
namespace nx::resource_membership {
inline std::atomic<uint64_t> invocations{},checks{},steps{};
inline bool enabled(){static const bool value=[]{const char* p=std::getenv("NX_RESOURCE_MEMBERSHIP_FAST");
    return p&&p[0]=='1'&&!p[1]&&!std::getenv("NX_GUEST_LOWGUARD");}();return value;}
struct Count{bool on;uint64_t used{},iterations{};explicit Count(bool value):on(value){}
    ~Count(){if(on){invocations.fetch_add(1,std::memory_order_relaxed);checks.fetch_add(used,std::memory_order_relaxed);steps.fetch_add(iterations,std::memory_order_relaxed);}}};
// Entry: x13 is a nonzero uint16 count, x14=0, x15 is the unsigned pointer delta.
// Preserve every register/flag written by the original subtraction/compare loop.
NX_INLINE bool evaluate(CPU& c,Count& tally){
    const auto delta=c.x[15],count=c.x[13],index=delta/120;
    const bool hit=delta!=0&&delta%120==0&&index<=count;
    ++tally.used;tally.iterations+=hit?index:count;
    if(hit){
        c.x[15]=0;c.x[14]=index-1;
        if(index>1)nx::subs64(c,c.x[14],count);
    }else{
        c.x[15]=delta-count*120;c.x[14]=count;nx::subs64(c,count,count);
    }
    return hit;
}
inline void report(){const char* p=std::getenv("NX_RESOURCE_MEMBERSHIP_REPORT");if(!p||!*p)return;
    if(FILE* f=std::fopen(p,"w")){std::fprintf(f,"enabled,invocations,range_checks,original_loop_steps\n%u,%llu,%llu,%llu\n",unsigned(enabled()),
        (unsigned long long)invocations.load(),(unsigned long long)checks.load(),(unsigned long long)steps.load());std::fclose(f);}}
}
