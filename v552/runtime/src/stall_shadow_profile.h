// Diagnostic gate is closed between stalls: no per-dispatch clocks or counters.
#pragma once
#include "stall_shadow_core.h"
#include <nx/runtime.h>
#include "platform.h"
#include <mutex>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace nx::stall_shadow {
inline Registry registry;
inline std::atomic<uint64_t> capture_epoch{};
inline std::atomic<bool> closing{};
inline thread_local Writer writer;
inline std::array<Shot,shot_limit> shots{};
inline unsigned completed{};
inline std::atomic<unsigned> cpu_thread_overflow{};
inline std::mutex shots_lock;
inline bool enabled(){static const bool on=[]{const char* v=std::getenv("NX_STALL_SHADOW");return v&&v[0]=='1'&&!v[1];}();return on;}
#ifdef _WIN32
inline uint64_t filetime(const FILETIME& t){return uint64_t(t.dwHighDateTime)<<32|t.dwLowDateTime;}
inline bool cpu_clock(HANDLE thread,uint64_t expected_birth,uint64_t& value){
    FILETIME birth,exit,kernel,user;if(!GetThreadTimes(thread,&birth,&exit,&kernel,&user))return false;
    if(expected_birth&&filetime(birth)!=expected_birth)return false;
    value=(filetime(kernel)+filetime(user))*100;return true;
}
inline uint64_t current_birth(){FILETIME birth,exit,kernel,user;return GetThreadTimes(GetCurrentThread(),&birth,&exit,&kernel,&user)?filetime(birth):0;}
#else
inline uint64_t current_birth(){return 0;}
#endif
struct Scope {
    uint64_t epoch;
    Scope(uint64_t generation,uint64_t target,uint64_t caller) noexcept:epoch(generation){
        int64_t tid=0;uint64_t birth=0;
        if(!writer.claimed){tid=plat::current_thread_id();birth=current_birth();}
        writer.enter(registry,epoch,tid,birth,target,caller);
    }
    ~Scope() noexcept {writer.leave(registry,epoch);}
};
inline void capture(uint64_t generation,uint64_t frame,uint64_t gap){
    if(closing.load(std::memory_order_acquire))return;
    Shot shot;shot.generation=generation;shot.first_frame=frame;shot.gap_ns=gap;
    const auto begin=plat::monotonic_ns();capture_epoch.store(generation,std::memory_order_release);
    // Allow busy guest threads to enter a dynamic call and publish a slot.
    plat::sleep_ns(5'000'000);
#ifdef _WIN32
    struct Sample {HANDLE handle{};int64_t tid{};uint64_t birth{},cpu{},at{};bool valid{};Chain chain;};
    std::array<Sample,thread_limit> samples{};
    unsigned count=0;
    // CPU inventory includes native workers and threads that make no dynamic
    // call during this window. Missing shadow metadata is explicitly reported.
    HANDLE listing=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(listing!=INVALID_HANDLE_VALUE){THREADENTRY32 entry{};entry.dwSize=sizeof entry;
        for(BOOL ok=Thread32First(listing,&entry);ok;ok=Thread32Next(listing,&entry)){
            if(entry.th32OwnerProcessID!=GetCurrentProcessId()||entry.th32ThreadID==GetCurrentThreadId())continue;
            if(count==thread_limit){cpu_thread_overflow.fetch_add(1);continue;}
            auto& sample=samples[count];sample.tid=entry.th32ThreadID;
            sample.handle=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,entry.th32ThreadID);if(!sample.handle)continue;
            FILETIME birth,exit,kernel,user;
            if(GetThreadTimes(sample.handle,&birth,&exit,&kernel,&user)){
                sample.birth=filetime(birth);sample.cpu=(filetime(kernel)+filetime(user))*100;sample.valid=true;
            }
            sample.at=plat::monotonic_ns();++count;
        }CloseHandle(listing);
    }
    for(unsigned step=0;step<3;++step){
        plat::sleep_ns(10'000'000);
        for(unsigned i=0;i<count;++i){
            const auto registered=std::min(registry.used.load(std::memory_order_acquire),thread_limit);
            for(unsigned j=0;j<registered;++j){const auto& slot=registry.slots[j];
                if(slot.tid.load(std::memory_order_acquire)!=samples[i].tid||slot.birth.load()!=samples[i].birth)continue;
                auto chain=read(slot,generation);chain.frame=g_frame.load(std::memory_order_relaxed);
                if(chain.consistent&&chain.count)samples[i].chain=chain;break;
            }
        }
    }
    capture_epoch.store(0,std::memory_order_release);
    for(unsigned i=0;i<count;++i){
        auto& sample=samples[i];if(!sample.handle)continue;
        uint64_t cpu=0;const auto end=plat::monotonic_ns();
        const bool valid=cpu_clock(sample.handle,sample.birth,cpu)&&sample.valid&&cpu>=sample.cpu;
        CloseHandle(sample.handle);
        Row row;row.tid=sample.tid;row.cpu_valid=valid;row.cpu=valid?cpu-sample.cpu:0;
        row.wall=end>=sample.at?end-sample.at:0;row.chain=sample.chain;shot.add(row);
    }
#else
    plat::sleep_ns(30'000'000);capture_epoch.store(0,std::memory_order_release);
#endif
    shot.last_frame=g_frame.load(std::memory_order_relaxed);shot.gate_ns=plat::monotonic_ns()-begin;
    std::lock_guard guard(shots_lock);
    if(!closing.load()&&completed<shot_limit)shots[completed++]=shot;
}
inline void watcher(void*){
    plat::set_thread_name("stall shadow");Trigger trigger;
    while(!closing.load(std::memory_order_acquire)){
        plat::sleep_ns(5'000'000);const auto frame=g_frame.load(),now=plat::monotonic_ns();
        if(trigger.poll(frame,now,plat::window_minimized()))capture(trigger.shots,frame,now-trigger.since);
    }
}
inline void report(){
    if(!enabled())return;closing.store(true,std::memory_order_release);capture_epoch.store(0,std::memory_order_release);
    const char* path=std::getenv("NX_STALL_SHADOW_REPORT");if(!path||!*path)return;
    std::lock_guard guard(shots_lock);
    if(FILE* f=plat::fopen_utf8(path,"w")){
        std::fprintf(f,"capture,begin_frame,end_frame,gap_ns,gate_ns,thread,cpu_ns,cpu_valid,window_ns,consistent,depth,index,target,caller,snapshot_frame\n");
        for(unsigned k=0;k<completed;++k){const auto& shot=shots[k];
            for(unsigned r=0;r<std::max(shot.count,1u);++r){const auto& row=shot.rows[r];
                for(unsigned j=0;j<std::max(row.chain.count,1u);++j){const auto& frame=row.chain.frames[j];
                    std::fprintf(f,"%llu,%llu,%llu,%llu,%llu,%lld,%llu,%u,%llu,%u,%u,%d,%llx,%llx,%llu\n",
                        (unsigned long long)shot.generation,(unsigned long long)shot.first_frame,(unsigned long long)shot.last_frame,
                        (unsigned long long)shot.gap_ns,(unsigned long long)shot.gate_ns,(long long)row.tid,(unsigned long long)row.cpu,
                        unsigned(row.cpu_valid),(unsigned long long)row.wall,unsigned(row.chain.consistent),row.chain.depth,
                        row.chain.count?int(j):-1,(unsigned long long)frame.target,(unsigned long long)frame.caller,(unsigned long long)row.chain.frame);
                }
            }
        }
        std::fclose(f);log("stall shadow: saved %u bounded no-progress captures, %u thread slots, %u slot overflows, %u CPU inventory overflows; CPU deltas quantized, chains are partial snapshots; no suspension; gate closed outside captures",
            completed,std::min(registry.used.load(),thread_limit),registry.overflow.load(),cpu_thread_overflow.load());
    }
}
} // namespace nx::stall_shadow
