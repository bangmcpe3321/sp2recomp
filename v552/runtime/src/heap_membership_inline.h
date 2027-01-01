// Only exact verified read-only membership handlers are specialized.
#pragma once
#include <atomic>
#include <cstdio>
#include <cstdlib>
namespace nx::heap_inline {
inline std::atomic<unsigned long long> original_calls{},optimized_calls{},inline_calls{},fallback_calls{};
inline bool enabled(){static const bool value=[]{const char* p=std::getenv("NX_HEAP_MEMBERSHIP_INLINE");
    return p&&p[0]=='1'&&!p[1]&&!std::getenv("NX_GUEST_LOWGUARD");}();return value;}
struct Count{unsigned long long inlined{},fallback{};
    ~Count(){if(inlined)inline_calls.fetch_add(inlined,std::memory_order_relaxed);if(fallback)fallback_calls.fetch_add(fallback,std::memory_order_relaxed);}};
inline void report(){const char* path=std::getenv("NX_HEAP_MEMBERSHIP_REPORT");if(!path||!*path)return;
    if(FILE* f=std::fopen(path,"w")){std::fprintf(f,"enabled,original_calls,optimized_calls,inline_calls,fallback_calls\n%u,%llu,%llu,%llu,%llu\n",unsigned(enabled()),
        original_calls.load(),optimized_calls.load(),inline_calls.load(),fallback_calls.load());std::fclose(f);}}
}
