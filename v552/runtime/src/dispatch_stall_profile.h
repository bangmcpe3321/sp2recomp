// Diagnostic-only long dynamic-call timing, metadata only. Direct static calls
// appear inside their enclosing dynamic call; no guest operations are changed.
#pragma once
#include <nx/runtime.h>
#include "platform.h"
#include "nvn/thread_cpu_clock.h"
#include <array>
#include <chrono>
#include <mutex>

namespace nx::dispatch_stall {
constexpr unsigned capacity=256;
struct Event {uint64_t wall,cpu,first,last,target,caller;int64_t thread;unsigned depth;bool valid;};
inline std::array<Event,capacity> events{};
inline std::mutex lock;
inline std::atomic<uint64_t> slow_calls{};
inline thread_local uint64_t sequence=0;
inline thread_local unsigned depth=0;
inline bool enabled(){static const bool on=[]{const char* v=std::getenv("NX_DISPATCH_STALL_PROFILE");return v&&v[0]=='1'&&!v[1];}();return on;}
inline uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
inline void add(const Event& event){
    if(event.wall<50'000'000)return;
    slow_calls.fetch_add(1,std::memory_order_relaxed);
    std::lock_guard guard(lock);auto* smallest=&events[0];
    for(auto& e:events)if(e.wall<smallest->wall)smallest=&e;
    if(event.wall>smallest->wall)*smallest=event;
}
struct Scope {
    uint64_t target,caller,start{},frame{},cpu{};unsigned level{};bool active{},sample{},cpu_ok{};
    Scope(uint64_t t,uint64_t c) noexcept:target(t),caller(c){
        active=enabled();if(!active)return;
        level=++depth;frame=g_frame.load(std::memory_order_relaxed);
        sample=(sequence++%64)==0;if(sample)cpu_ok=nvn::thread_cpu_ns(cpu);
        start=now();
    }
    ~Scope() noexcept {
        if(!active)return;const auto finish=now();uint64_t last_cpu=0;
        const bool valid=sample&&nvn::thread_cpu_ns(last_cpu)&&cpu_ok&&last_cpu>=cpu;
        --depth;
        if(finish-start>=50'000'000)add(Event{finish-start,valid?last_cpu-cpu:0,frame,g_frame.load(std::memory_order_relaxed),
            target,caller,plat::current_thread_id(),level,valid});
    }
};
inline void report(){
    if(!enabled())return;const char* path=std::getenv("NX_DISPATCH_STALL_REPORT");if(!path||!*path)return;
    std::lock_guard guard(lock);
    if(FILE* f=plat::fopen_utf8(path,"w")){
        std::fprintf(f,"wall_ns,cpu_ns,cpu_valid,begin_frame,end_frame,target,caller,thread,depth\n");
        unsigned retained=0;
        for(const auto& e:events)if(e.wall){++retained;std::fprintf(f,"%llu,%llu,%u,%llu,%llu,%llx,%llx,%lld,%u\n",
            (unsigned long long)e.wall,(unsigned long long)e.cpu,unsigned(e.valid),(unsigned long long)e.first,
            (unsigned long long)e.last,(unsigned long long)e.target,(unsigned long long)e.caller,(long long)e.thread,e.depth);}
        std::fclose(f);
        log("dispatch stalls: saved %u/%llu completed calls >=50 ms (limit %u); CPU sampled for 1/64 calls per thread; nested totals overlap, short CPU clocks quantized; no suspension",
            retained,(unsigned long long)slow_calls.load(),capacity);
    }
}
} // namespace nx::dispatch_stall
