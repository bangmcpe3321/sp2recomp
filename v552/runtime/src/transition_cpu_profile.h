// Opt-in, two CPU-clock queries per present. No suspension, stack sampling,
// guest inspection or changes to simulation scheduling.
#pragma once
#include "platform.h"
#include "nvn/thread_cpu_clock.h"
#include <nx/runtime.h>
#include <cstdlib>
namespace nx {
inline void transition_cpu_present(uint64_t frame,uint64_t now){
    static const bool enabled=[](){const char* e=std::getenv("NX_TRANSITION_CPU_TIMING");return e&&e[0]=='1'&&!e[1];}();
    if(!enabled)return;
    static uint64_t previous_wall=0,previous_thread=0,previous_process=0;
    static int64_t previous_id=0;static bool previous_thread_ok=false,previous_process_ok=false;
    static unsigned reports=0;
    uint64_t thread=0,process=0;const auto id=plat::current_thread_id();
    const bool thread_ok=nvn::thread_cpu_ns(thread),process_ok=plat::process_cpu_100ns(process);
    if(previous_wall&&now>=previous_wall&&now-previous_wall>=100'000'000ull&&reports++<32){
        const bool thread_valid=thread_ok&&previous_thread_ok&&id==previous_id&&thread>=previous_thread;
        const bool process_valid=process_ok&&previous_process_ok&&process>=previous_process;
        log("transition CPU: frame %llu interval %.3f ms, present-thread CPU %.3f ms (valid %u), all-process CPU %.3f ms (valid %u); CPU work can span multiple threads; waits are included only in wall time",
            (unsigned long long)frame,double(now-previous_wall)/1e6,thread_valid?double(thread-previous_thread)/1e6:0.0,unsigned(thread_valid),
            process_valid?double(process-previous_process)/1e4:0.0,unsigned(process_valid));
    }
    previous_wall=now;previous_thread=thread;previous_process=process;previous_id=id;
    previous_thread_ok=thread_ok;previous_process_ok=process_ok;
}
}
