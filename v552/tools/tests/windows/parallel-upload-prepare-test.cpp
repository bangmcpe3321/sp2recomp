#include "parallel_upload_prepare.h"
#include <cassert>
#include <cstdio>
#include <stdexcept>
#include <vector>
using namespace nx::nvn;
static uint64_t checks=0,parallel_cases=0;
static void check(bool value){++checks;assert(value);}
static void compare(ParallelUploadPreparer& pool,const uint8_t* source,size_t size,size_t padded,unsigned offset){
    const size_t guard=64+offset;
    std::vector<uint8_t> actual(padded+guard+64,0xda),expected=actual;
    serial_upload_prepare(expected.data()+guard,source,size,padded);
    const auto path=pool.prepare(actual.data()+guard,source,size,padded);
    if(path==UploadPreparePath::Parallel)++parallel_cases;
    check(actual==expected);check(!pool.pending());
}
int main(){
    std::vector<uint8_t> source((4<<20)+512);for(size_t n=0;n<source.size();++n)source[n]=uint8_t(n*29+17);
    check(!parallel_upload_range_safe(nullptr,source.data(),1,1));
    check(!parallel_upload_range_safe(source.data()+1,source.data(),128,128));
    check(!parallel_upload_range_safe(source.data(),source.data()+128,128,256));
    check(!parallel_upload_range_safe(reinterpret_cast<uint8_t*>(UINTPTR_MAX-16),nullptr,0,32));
    check(!parallel_upload_range_safe(source.data(),source.data()+256,257,256));
    for(unsigned workers:{0u,1u,2u}){
        ParallelUploadPreparer pool(workers,4096);
        for(unsigned offset:{0u,1u,3u,15u,31u,63u}){
            for(size_t padded:{0u,17u,4095u,4096u,65537u,1048576u,3145729u}){
                compare(pool,source.data()+offset,padded,padded,offset);
                compare(pool,source.data()+offset,padded/3,padded,offset);
                compare(pool,nullptr,0,padded,offset);
            }
        }
        for(unsigned n=0;n<32;++n){
            std::vector<uint8_t> temporary(65537,uint8_t(n));
            compare(pool,temporary.data(),temporary.size(),temporary.size()+1024,n%64);
            // No job is allowed to keep reading after prepare returns.
            std::fill(temporary.begin(),temporary.end(),0x7e);
        }
    }
    // A partial thread-start failure must join the first thread and fall back.
    {
        unsigned started=0;
        ParallelUploadPreparer pool(2,4096,[&](auto job){if(started++==1)throw std::runtime_error("injected thread start failure");return std::thread(std::move(job));});
        check(pool.workers()==0);compare(pool,source.data(),65536,131072,3);
    }
    // Deliberately pause workers so a concurrent request must use the busy
    // fallback rather than queue pointers, block, or overwrite the active job.
    {
        std::atomic<bool> release{false};std::vector<uint8_t> first(131072),second(131072),expected(131072);
        ParallelUploadPreparer pool(2,4096,[&](auto job){return std::thread([&,job=std::move(job)]()mutable{while(!release.load(std::memory_order_acquire))std::this_thread::yield();job();});});
        UploadPreparePath first_path=UploadPreparePath::Serial;
        std::thread owner([&]{first_path=pool.prepare(first.data(),source.data(),65536,first.size());});
        while(!pool.pending())std::this_thread::yield();
        const auto second_path=pool.prepare(second.data(),source.data(),65536,second.size());
        serial_upload_prepare(expected.data(),source.data(),65536,expected.size());
        check(second_path==UploadPreparePath::Busy&&second==expected);
        release.store(true,std::memory_order_release);owner.join();
        check(first_path==UploadPreparePath::Parallel&&first==expected&&!pool.pending());
    }
    // Multiple owners use disjoint destinations; no unbounded queue is created.
    {
        ParallelUploadPreparer pool(2,4096);std::atomic<bool> ok{true};std::array<std::thread,4> owners;
        for(unsigned n=0;n<owners.size();++n)owners[n]=std::thread([&,n]{
            std::vector<uint8_t> out(131073),expected(131073);
            serial_upload_prepare(expected.data(),source.data()+n,65537,expected.size());
            for(unsigned k=0;k<128;++k){pool.prepare(out.data(),source.data()+n,65537,out.size());if(out!=expected)ok=false;}
        });
        for(auto& owner:owners)owner.join();check(ok&&!pool.pending());
    }
    check(parallel_cases>100);
    std::printf("PASS parallel upload preparation: %llu byte/canary/lifetime checks, %llu parallel cases; 0/1/2 workers, unaligned/padding boundaries, busy fallback, concurrent owners, partial startup failure and clean shutdown\n",(unsigned long long)checks,(unsigned long long)parallel_cases);
}
