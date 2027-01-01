// Synchronous, bounded parallel preparation of one fresh upload allocation.
// Workers only copy/zero disjoint byte spans. No renderer state or Vulkan calls.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <memory>
#include <thread>
#include <utility>
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
#include <emmintrin.h>
#endif
namespace nx::nvn {
inline void serial_upload_prepare(uint8_t* dst,const uint8_t* src,size_t size,size_t padded){
    if(!src||!size){if(padded)std::memset(dst,0,padded);return;}
    std::memcpy(dst,src,size);if(padded>size)std::memset(dst+size,0,padded-size);
}
inline bool parallel_upload_range_safe(uint8_t* dst,const uint8_t* src,size_t size,size_t padded){
    if(!dst||!padded||size>padded)return false;
    const auto d=reinterpret_cast<uintptr_t>(dst),s=reinterpret_cast<uintptr_t>(src);
    if(padded>UINTPTR_MAX-d||((src&&size)&&size>UINTPTR_MAX-s))return false;
    return !src||!size||d>=s+size||s>=d+padded;
}
inline void upload_worker_store_fence(){
    // Upload memory can be write-combined. Complete these stores before the
    // worker publishes completion and the caller proceeds to queue submission.
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__)
    _mm_sfence();
#else
    std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
}
enum class UploadPreparePath {Serial,Parallel,Busy,Unavailable};
class ParallelUploadPreparer {
    struct Job {
        uint8_t* dst=nullptr;const uint8_t* src=nullptr;size_t payload=0,padded=0;
        std::array<size_t,8> cuts{};uint64_t generation=0;
    } job_;
    std::mutex submit_,mutex_;
    std::condition_variable ready_,done_;
    std::array<std::thread,6> threads_;
    unsigned workers_=0,completed_=0;size_t minimum_=0;bool stopping_=false;
    static void part(const Job& j,size_t begin,size_t end){
        const size_t copied_end=std::min(end,j.payload);
        if(begin<copied_end)std::memcpy(j.dst+begin,j.src+begin,copied_end-begin);
        const size_t zero_begin=std::max(begin,j.payload);
        if(zero_begin<end)std::memset(j.dst+zero_begin,0,end-zero_begin);
        upload_worker_store_fence();
    }
    void worker(unsigned index){
        uint64_t seen=0;
        for(;;){
            Job job;
            {std::unique_lock lock(mutex_);ready_.wait(lock,[&]{return stopping_||job_.generation!=seen;});
                if(stopping_)return;job=job_;seen=job.generation;}
            part(job,job.cuts[index],job.cuts[index+1]);
            {std::lock_guard lock(mutex_);++completed_;}
            done_.notify_one();
        }
    }
    void stop(){
        {std::lock_guard lock(mutex_);stopping_=true;}
        ready_.notify_all();
        for(auto& thread:threads_)if(thread.joinable())thread.join();
    }
public:
    template<class Start>
    ParallelUploadPreparer(unsigned workers,size_t minimum,Start start):workers_(std::min(workers,6u)),minimum_(minimum){
        try{for(unsigned n=0;n<workers_;++n)threads_[n]=start([this,n]{worker(n);});}
        catch(...){stop();workers_=0;} // partial thread creation must join already-started workers
    }
    explicit ParallelUploadPreparer(unsigned workers,size_t minimum):ParallelUploadPreparer(workers,minimum,[](auto job){return std::thread(std::move(job));}){}
    ~ParallelUploadPreparer(){std::lock_guard gate(submit_);stop();}
    ParallelUploadPreparer(const ParallelUploadPreparer&)=delete;
    unsigned workers()const{return workers_;}
    bool pending(){std::lock_guard lock(mutex_);return job_.generation&&completed_<workers_;}
    UploadPreparePath prepare(uint8_t* dst,const uint8_t* src,size_t size,size_t padded){
        if(padded<minimum_||!parallel_upload_range_safe(dst,src,size,padded)){
            serial_upload_prepare(dst,src,size,padded);return UploadPreparePath::Serial;
        }
        if(!workers_){serial_upload_prepare(dst,src,size,padded);return UploadPreparePath::Unavailable;}
        std::unique_lock gate(submit_,std::try_to_lock);
        if(!gate.owns_lock()){serial_upload_prepare(dst,src,size,padded);return UploadPreparePath::Busy;}
        Job next;next.dst=dst;next.src=src;next.payload=src?size:0;next.padded=padded;
        const auto address=reinterpret_cast<uintptr_t>(dst);const unsigned parts=workers_+1;
        for(unsigned n=1;n<parts;++n){
            // Absolute 64-byte boundaries avoid workers sharing a destination
            // cache line, including unaligned starting allocations.
            const size_t approx=(padded/parts)*n;
            const size_t shift=(64-((address+approx)&63))&63;
            next.cuts[n]=approx+shift;
            if(next.cuts[n]<=next.cuts[n-1]||next.cuts[n]>=padded){serial_upload_prepare(dst,src,size,padded);return UploadPreparePath::Serial;}
        }
        next.cuts[parts]=padded;
        {std::lock_guard lock(mutex_);next.generation=job_.generation+1;job_=next;completed_=0;}
        ready_.notify_all();
        part(next,next.cuts[workers_],padded); // the owning renderer also does a partition
        {std::unique_lock lock(mutex_);done_.wait(lock,[&]{return completed_==workers_;});}
        return UploadPreparePath::Parallel; // every byte is complete before publication/return
    }
};
inline bool parallel_upload_prepare_on(){static const bool on=[](){const char* e=std::getenv("NX_PARALLEL_UPLOAD_PREP");return e&&e[0]=='1';}();return on;}
inline size_t parallel_upload_minimum(){static const size_t value=[](){
    const char* e=std::getenv("NX_PARALLEL_UPLOAD_MIN_KB");char* end=nullptr;unsigned long n=e?std::strtoul(e,&end,10):0;
    return size_t(e&&end&&!*end&&n>=256&&n<=8192?n:1024)*1024;
}();return value;}
struct ParallelUploadCounters {
    std::atomic<uint64_t> calls{0},parallel{0},parallel_bytes{0},busy{0},unavailable{0},workers{0};
    std::array<std::atomic<uint64_t>,5> sizes{},bytes{};
};
inline ParallelUploadCounters g_parallel_upload_counters;
inline ParallelUploadPreparer* parallel_upload_preparer(){
    static std::unique_ptr<ParallelUploadPreparer> pool=[](){
        try{
            const unsigned hc=std::thread::hardware_concurrency();unsigned count=hc>=8?6:hc>=4?std::min(hc,6u):hc>=2?1:0;
            const char* e=std::getenv("NX_UPLOAD_PREP_WORKERS");if(e&&e[0]>='1'&&e[0]<='6'&&!e[1])count=std::min(count,unsigned(e[0]-'0'));
            return std::make_unique<ParallelUploadPreparer>(count,parallel_upload_minimum());
        }catch(...){return std::unique_ptr<ParallelUploadPreparer>{};} // allocation/CV setup also falls back
    }();
    g_parallel_upload_counters.workers.store(pool?pool->workers():0,std::memory_order_relaxed);return pool.get();
}
inline void prepare_upload_bytes(uint8_t* dst,const uint8_t* src,size_t size,size_t padded){
    if(!parallel_upload_prepare_on()){serial_upload_prepare(dst,src,size,padded);return;}
    auto& s=g_parallel_upload_counters;s.calls.fetch_add(1,std::memory_order_relaxed);
    const unsigned bin=padded<=65536?0:padded<=262144?1:padded<=1048576?2:padded<=4194304?3:4;
    s.sizes[bin].fetch_add(1,std::memory_order_relaxed);s.bytes[bin].fetch_add(padded,std::memory_order_relaxed);
    if(padded<parallel_upload_minimum()||!parallel_upload_range_safe(dst,src,size,padded)){serial_upload_prepare(dst,src,size,padded);return;}
    auto* pool=parallel_upload_preparer();
    if(!pool)serial_upload_prepare(dst,src,size,padded);
    const auto path=pool?pool->prepare(dst,src,size,padded):UploadPreparePath::Unavailable;
    if(path==UploadPreparePath::Parallel){s.parallel.fetch_add(1,std::memory_order_relaxed);s.parallel_bytes.fetch_add(padded,std::memory_order_relaxed);}
    if(path==UploadPreparePath::Busy)s.busy.fetch_add(1,std::memory_order_relaxed);
    if(path==UploadPreparePath::Unavailable)s.unavailable.fetch_add(1,std::memory_order_relaxed);
}
}
