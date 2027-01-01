// Opt-in inclusive timing of three exact-body-checked loading work sites.
// Metadata only: no suspension, guest writes, payload reads or per-frame I/O.
#pragma once
#include <nx/runtime.h>
#include "platform.h"
#include <array>
#include <chrono>
#include <mutex>

namespace nx::guest_work {
constexpr unsigned categories=3,capacity=128;
struct Totals {std::atomic<uint64_t> calls{},ns{},maximum{};};
struct Event {uint64_t ns,begin_frame,end_frame,target,caller;int64_t thread;unsigned category;};
inline std::array<Totals,categories> totals;
inline std::array<Event,capacity> events{};
inline std::mutex lock;
inline std::atomic<uint64_t> missed{};
inline bool enabled(){static const bool on=[]{const char* v=std::getenv("NX_GUEST_WORK_PROFILE");return v&&v[0]=='1'&&!v[1];}();return on;}
inline uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
inline void add(unsigned kind,uint64_t ns,uint64_t first,uint64_t last,uint64_t target,uint64_t caller,int64_t tid){
    auto& sum=totals[kind];sum.calls.fetch_add(1,std::memory_order_relaxed);sum.ns.fetch_add(ns,std::memory_order_relaxed);
    auto maximum=sum.maximum.load(std::memory_order_relaxed);
    while(maximum<ns&&!sum.maximum.compare_exchange_weak(maximum,ns,std::memory_order_relaxed)){}
    if(ns<5'000'000)return;
    std::unique_lock guard(lock,std::try_to_lock);
    if(!guard.owns_lock()){missed.fetch_add(1,std::memory_order_relaxed);return;}
    auto* smallest=&events[0];for(auto& e:events)if(e.ns<smallest->ns)smallest=&e;
    if(ns>smallest->ns)*smallest=Event{ns,first,last,target,caller,tid,kind};
}
struct Scope {
    unsigned kind;uint64_t target,caller,start{},frame{};int64_t tid{};
    Scope(unsigned k,uint64_t t,uint64_t c) noexcept:kind(k),target(t),caller(c){
        if(enabled()){frame=g_frame.load(std::memory_order_relaxed);tid=plat::current_thread_id();start=now();}
    }
    ~Scope() noexcept {if(start){const auto finish=now();add(kind,finish-start,frame,g_frame.load(std::memory_order_relaxed),target,caller,tid);}}
};
inline void report(){
    if(!enabled())return;
    const char* path=std::getenv("NX_GUEST_WORK_REPORT");if(!path||!*path)return;
    std::lock_guard guard(lock);
    if(FILE* f=plat::fopen_utf8(path,"w")){
        std::fprintf(f,"kind,category,calls,total_ns,max_ns,begin_frame,end_frame,target,caller,thread\n");
        for(unsigned i=0;i<categories;++i)std::fprintf(f,"total,%u,%llu,%llu,%llu,,,,,,\n",i,
            (unsigned long long)totals[i].calls.load(),(unsigned long long)totals[i].ns.load(),(unsigned long long)totals[i].maximum.load());
        for(const auto& e:events)if(e.ns)std::fprintf(f,"slow,%u,1,%llu,%llu,%llu,%llu,%llx,%llx,%lld\n",e.category,
            (unsigned long long)e.ns,(unsigned long long)e.ns,(unsigned long long)e.begin_frame,(unsigned long long)e.end_frame,
            (unsigned long long)e.target,(unsigned long long)e.caller,(long long)e.thread);
        std::fclose(f);
        log("guest work: saved inclusive callback/resource timing, at most %u slow events; %llu contended records dropped; nested times overlap; wall time includes waits",capacity,(unsigned long long)missed.load());
    }
}
} // namespace nx::guest_work
