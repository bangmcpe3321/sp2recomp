// Opt-in SDK font bytecode dispatch specialization. Font instructions and state
// mutations remain in their original handlers; unknown targets use nx::call.
#pragma once
#include <nx/cpu.h>
#include <atomic>
#include <cstdio>
namespace nx::font_vm {
inline std::atomic<uint64_t> invocations{},instructions{};
inline bool enabled(){static const bool on=[]{const char* v=std::getenv("NX_FONT_VM_DIRECT");return v&&v[0]=='1'&&!v[1]&&!std::getenv("NX_GUEST_LOWGUARD");}();return on;}
struct Count {bool on;uint64_t used{};explicit Count(bool value):on(value){}
    ~Count(){if(on){invocations.fetch_add(1,std::memory_order_relaxed);instructions.fetch_add(used,std::memory_order_relaxed);}}};
inline void report(){
    const char* path=std::getenv("NX_FONT_VM_REPORT");if(!path||!*path)return;
    if(FILE* f=std::fopen(path,"w")){std::fprintf(f,"enabled,invocations,direct_instructions\n%u,%llu,%llu\n",unsigned(enabled()),
        (unsigned long long)invocations.load(),(unsigned long long)instructions.load());std::fclose(f);}
}
}
