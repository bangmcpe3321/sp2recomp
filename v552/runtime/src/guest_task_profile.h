// Opt-in inner task wall/CPU timing. No suspension or guest payload capture.
#pragma once
#include <nx/runtime.h>
#include "platform.h"
#include "nvn/thread_cpu_clock.h"
#include <array>
#include <chrono>
#include <mutex>

namespace nx::guest_task {
constexpr unsigned categories=2,capacity=64;
struct Totals {std::atomic<uint64_t> calls{},wall{},cpu{},cpu_valid{},maximum{};};
struct Event {uint64_t wall,cpu,begin_frame,end_frame,target,caller;int64_t thread;bool valid;};
inline std::array<Totals,categories> totals;
inline std::array<std::array<Event,capacity>,categories> events{};
inline std::array<std::mutex,categories> locks;
inline bool enabled(){static const bool on=[]{const char* v=std::getenv("NX_GUEST_TASK_PROFILE");return v&&v[0]=='1'&&!v[1];}();return on;}
inline uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
inline bool less(const Event& a,const Event& b){
    const auto ac=a.valid?a.cpu:0,bc=b.valid?b.cpu:0;
    return ac<bc || (ac==bc&&a.wall<b.wall);
}
inline void add(unsigned kind,const Event& event){
    auto& sum=totals[kind];sum.calls.fetch_add(1,std::memory_order_relaxed);sum.wall.fetch_add(event.wall,std::memory_order_relaxed);
    if(event.valid){sum.cpu.fetch_add(event.cpu,std::memory_order_relaxed);sum.cpu_valid.fetch_add(1,std::memory_order_relaxed);}
    auto maximum=sum.maximum.load(std::memory_order_relaxed);
    while(maximum<event.wall&&!sum.maximum.compare_exchange_weak(maximum,event.wall,std::memory_order_relaxed)){}
    if(event.wall<5'000'000)return;
    // Separate fixed buffers keep waits in one category from crowding the other.
    // Hold only for a 64-entry metadata scan; no allocation, I/O or guest calls.
    std::lock_guard guard(locks[kind]);auto* smallest=&events[kind][0];
    for(auto& e:events[kind])if(less(e,*smallest))smallest=&e;
    if(less(*smallest,event))*smallest=event;
}
struct Scope {
    unsigned kind;uint64_t target,caller,start{},frame{},cpu{};int64_t tid{};bool cpu_ok{};
    Scope(unsigned k,uint64_t t,uint64_t c) noexcept:kind(k),target(t),caller(c){
        if(enabled()){frame=g_frame.load(std::memory_order_relaxed);tid=plat::current_thread_id();
            cpu_ok=nvn::thread_cpu_ns(cpu);start=now();}
    }
    ~Scope() noexcept {if(start){const auto finish=now();uint64_t last=0;
        const bool valid=nvn::thread_cpu_ns(last)&&cpu_ok&&last>=cpu;
        add(kind,Event{finish-start,valid?last-cpu:0,frame,g_frame.load(std::memory_order_relaxed),target,caller,tid,valid});}}
};
inline void report(){
    if(!enabled())return;const char* path=std::getenv("NX_GUEST_TASK_REPORT");if(!path||!*path)return;
    std::scoped_lock guard(locks[0],locks[1]);
    if(FILE* f=plat::fopen_utf8(path,"w")){
        std::fprintf(f,"kind,category,calls,wall_ns,cpu_ns,cpu_valid,max_wall_ns,begin_frame,end_frame,target,caller,thread\n");
        for(unsigned i=0;i<categories;++i){
            std::fprintf(f,"total,%u,%llu,%llu,%llu,%llu,%llu,,,,,\n",i,(unsigned long long)totals[i].calls.load(),
                (unsigned long long)totals[i].wall.load(),(unsigned long long)totals[i].cpu.load(),
                (unsigned long long)totals[i].cpu_valid.load(),(unsigned long long)totals[i].maximum.load());
            for(const auto& e:events[i])if(e.wall)std::fprintf(f,"slow,%u,1,%llu,%llu,%u,%llu,%llu,%llu,%llx,%llx,%lld\n",i,
                (unsigned long long)e.wall,(unsigned long long)e.cpu,unsigned(e.valid),(unsigned long long)e.wall,
                (unsigned long long)e.begin_frame,(unsigned long long)e.end_frame,(unsigned long long)e.target,
                (unsigned long long)e.caller,(long long)e.thread);
        }
        std::fclose(f);
        log("guest task: saved inclusive wall and quantized current-thread CPU; at most %u events per category, ranked by CPU then wall; nested/parallel totals overlap; no suspension",capacity);
    }
}
} // namespace nx::guest_task
