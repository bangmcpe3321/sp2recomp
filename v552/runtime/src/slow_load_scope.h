// Bounded diagnostics for work outside the renderer's submission timings.
// Callers already include nx/runtime.h and platform.h. No per-frame history.
#pragma once
#include <atomic>
#include <array>
#include <cstdint>
namespace nx {
enum class SlowLoadKind:unsigned {Shader,Yaz0Snapshot,Yaz0Decode,Count};
inline std::atomic<uint64_t> g_slow_load_reports[unsigned(SlowLoadKind::Count)]{};
inline std::atomic<uint64_t> g_load_work_ns[unsigned(SlowLoadKind::Count)]{},g_load_work_calls[unsigned(SlowLoadKind::Count)]{};
class SlowLoadScope {
    SlowLoadKind kind_;
    const char* detail_;
    uint64_t bytes_,start_,frame_;
public:
    SlowLoadScope(SlowLoadKind kind,const char* detail,uint64_t bytes):kind_(kind),detail_(detail),bytes_(bytes),
        start_(plat::monotonic_ns()),frame_(g_frame.load()){}
    ~SlowLoadScope(){
        const uint64_t end=plat::monotonic_ns();
        if(end<start_)return;
        const unsigned kind=unsigned(kind_);
        if(kind>=unsigned(SlowLoadKind::Count))return;
        g_load_work_ns[kind].fetch_add(end-start_,std::memory_order_relaxed);
        g_load_work_calls[kind].fetch_add(1,std::memory_order_relaxed);
        if(end-start_<100'000'000ull)return;
        const uint64_t report=g_slow_load_reports[kind].fetch_add(1,std::memory_order_relaxed);
        if(report>=16)return;
        constexpr const char* names[]={"shader first use","Yaz0 snapshot/hash","Yaz0 validation/decode"};
        nx::log("load timing: %s took %.1f ms, frames %llu->%llu, %llu bytes, input %s (report %llu/16)",
            names[kind],double(end-start_)/1e6,(unsigned long long)frame_,(unsigned long long)g_frame.load(),
            (unsigned long long)bytes_,detail_?detail_:"",(unsigned long long)(report+1));
    }
    SlowLoadScope(const SlowLoadScope&)=delete;
};
// Called under the existing presentation lock. Include the aggregate of short
// operations too: many fast shader loads can collectively fill a long interval.
// These are completed host operations on all threads and may overlap GPU work.
inline void load_work_note_present(uint64_t frame,uint64_t interval_ns,uint64_t submit_ns){
    static std::array<uint64_t,3> previous_ns{},previous_calls{};
    static unsigned reports=0;
    std::array<uint64_t,3> elapsed{},calls{};
    for(unsigned i=0;i<3;++i){
        const uint64_t ns=g_load_work_ns[i].load(std::memory_order_relaxed),count=g_load_work_calls[i].load(std::memory_order_relaxed);
        elapsed[i]=ns-previous_ns[i];calls[i]=count-previous_calls[i];previous_ns[i]=ns;previous_calls[i]=count;
    }
    if(interval_ns<250'000'000ull||reports>=16)return;
    ++reports;
    nx::log("load gap: frame %llu interval %.1f ms submit %.1f ms; overlapping completed host work: shader %.1f ms/%llu calls, Yaz0 snapshot/hash %.1f ms/%llu calls, Yaz0 validation/decode %.1f ms/%llu calls (report %u/16)",
        (unsigned long long)frame,double(interval_ns)/1e6,double(submit_ns)/1e6,
        double(elapsed[0])/1e6,(unsigned long long)calls[0],double(elapsed[1])/1e6,(unsigned long long)calls[1],
        double(elapsed[2])/1e6,(unsigned long long)calls[2],reports);
}
}
