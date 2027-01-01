// Opt-in phase clocks only inside selected resource cleanup roots.
#pragma once
#include "cleanup_trace_core.h"
#include <nx/runtime.h>
#include "platform.h"
#include "nvn/thread_cpu_clock.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
namespace nx::cleanup_trace {
inline Store store;inline std::atomic<uint64_t> started{},finished{};inline std::atomic<bool> reporting{};
inline thread_local Context context;
inline bool enabled(){static const bool on=[]{const char* p=std::getenv("NX_CLEANUP_TRACE");return p&&p[0]=='1'&&!p[1];}();return on;}
inline uint64_t now(){return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());}
struct Scope{
    Token token{};
    Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
    Scope(unsigned phase,uint64_t target,uint64_t caller,bool root=false){
        if(!enabled()||reporting.load(std::memory_order_relaxed)||(!root&&!context.active()))return;
        const bool outer=!context.active();const auto frame=g_frame.load(std::memory_order_relaxed);
        if(outer&&frame<1000)return;
        Stamp stamp;stamp.frame=frame;stamp.valid=nvn::thread_cpu_ns(stamp.cpu);stamp.wall=now();
        const auto id=outer?started.fetch_add(1,std::memory_order_relaxed)+1:context.event.id;
        token=context.enter(phase,target,caller,stamp,root,outer?uint64_t(plat::current_thread_id()):context.event.thread,id);
    }
    ~Scope(){if(!token.valid)return;Stamp end;end.wall=now();end.valid=nvn::thread_cpu_ns(end.cpu);end.frame=g_frame.load(std::memory_order_relaxed);
        if(context.leave(token,end)){finished.fetch_add(1,std::memory_order_relaxed);store.add(context.event);}}
};
inline void report(){if(!enabled())return;
    reporting.store(true,std::memory_order_relaxed);const char* path=std::getenv("NX_CLEANUP_TRACE_REPORT");if(!path||!*path)return;
    std::lock_guard guard(store.mutex);store.closed=true;
    if(FILE* f=plat::fopen_utf8(path,"w")){
        std::fprintf(f,"kind,root_id,root_kind,thread,begin_frame,end_frame,root_wall_ns,root_cpu_ns,root_cpu_valid,phase,calls,inclusive_wall_ns,inclusive_cpu_ns,self_wall_ns,self_cpu_ns,cpu_valid_calls,self_cpu_valid_calls,max_wall_ns,max_cpu_ns,max_wall_target,max_cpu_target,max_wall_caller,max_cpu_caller,depth_overflows,accounting_errors,root_calls,root_cpu_valid_calls\n");
        auto emit=[&](const char* kind,uint64_t id,unsigned root_kind,uint64_t thread,uint64_t begin,uint64_t end,uint64_t wall,uint64_t cpu,bool valid,
                      uint64_t overflows,uint64_t errors,const auto& metrics,uint64_t roots,uint64_t valid_roots){
            for(unsigned k=0;k<phases;++k){const auto& m=metrics[k];if(!m.calls)continue;
                std::fprintf(f,"%s,%llu,%u,%llu,%llu,%llu,%llu,%llu,%u,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llx,%llx,%llx,%llx,%llu,%llu,%llu,%llu\n",
                    kind,(unsigned long long)id,root_kind,(unsigned long long)thread,(unsigned long long)begin,(unsigned long long)end,
                    (unsigned long long)wall,(unsigned long long)cpu,unsigned(valid),k,(unsigned long long)m.calls,
                    (unsigned long long)m.wall,(unsigned long long)m.cpu,(unsigned long long)m.self_wall,(unsigned long long)m.self_cpu,
                    (unsigned long long)m.valid_calls,(unsigned long long)m.self_valid_calls,(unsigned long long)m.max_wall,(unsigned long long)m.max_cpu,
                    (unsigned long long)m.wall_target,(unsigned long long)m.cpu_target,(unsigned long long)m.wall_caller,(unsigned long long)m.cpu_caller,
                    (unsigned long long)overflows,(unsigned long long)errors,(unsigned long long)roots,(unsigned long long)valid_roots);
            }
        };
        for(unsigned p=0;p<2;++p)for(unsigned i=0;i<store.used[p];++i){const auto& e=store.events[p][i];
            emit("phase",e.id,e.root_kind,e.thread,e.begin_frame,e.end_frame,e.wall,e.cpu,e.valid,e.overflows,e.accounting_errors,e.metrics,1,unsigned(e.valid));}
        const auto& total=store.total;
        emit("total",0,~0u,0,total.begin_frame,total.end_frame,total.wall,total.cpu,total.roots==total.valid_roots,total.overflows,total.accounting_errors,total.metrics,total.roots,total.valid_roots);
        for(uint64_t i=0;i<frame_capacity;++i){const auto& e=store.frames[i];if(!e.roots)continue;
            emit("frame",first_frame+i,~0u,0,e.begin_frame,e.end_frame,e.wall,e.cpu,e.roots==e.valid_roots,e.overflows,e.accounting_errors,e.metrics,e.roots,e.valid_roots);}
        std::fclose(f);
    }
    log("cleanup trace: roots started %llu, finished %llu; retained CPU-positive %llu, low/unknown-CPU %llu; dropped %llu/%llu; roots outside frame window %llu; inclusive phases overlap, self time includes uninstrumented callees; no suspension",
        (unsigned long long)started.load(),(unsigned long long)finished.load(),(unsigned long long)store.used[1],(unsigned long long)store.used[0],
        (unsigned long long)store.dropped[1],(unsigned long long)store.dropped[0],(unsigned long long)store.outside_frame_window);
}
}
