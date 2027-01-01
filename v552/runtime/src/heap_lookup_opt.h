// Opt-in selective compiler optimization; no new ownership cache or lookup algorithm.
#pragma once
#include <atomic>
#include <cstdio>
#include <cstdlib>
namespace nx::heap_lookup_opt {
inline std::atomic<unsigned long long> original_calls{},optimized_calls{};
inline bool enabled(){static const bool on=[]{const char* p=std::getenv("NX_HEAP_LOOKUP_OPT");
    return p&&p[0]=='1'&&!p[1]&&!std::getenv("NX_GUEST_LOWGUARD");}();return on;}
inline void report(){const char* p=std::getenv("NX_HEAP_LOOKUP_REPORT");if(!p||!*p)return;
    if(FILE* f=std::fopen(p,"w")){std::fprintf(f,"enabled,original_calls,optimized_calls\n%u,%llu,%llu\n",unsigned(enabled()),original_calls.load(),optimized_calls.load());std::fclose(f);}}
}
