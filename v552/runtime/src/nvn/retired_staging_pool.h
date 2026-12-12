// Only completed submits may return mapped staging buffers to this bounded pool.
// Caller serializes access with the existing GPU lock.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
namespace nx::nvn {
struct RetiredStagingBuffer {
    uint64_t serial=0,capacity=0,bytes=0,idle_since=0;
    VkBuffer buffer=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;uint8_t* mapped=nullptr;
};
class RetiredStagingPool {
    std::array<RetiredStagingBuffer,16> free_{};size_t size_=0;
    uint64_t bytes_=0,budget_;
    RetiredStagingBuffer remove(size_t index){auto r=free_[index];for(size_t i=index+1;i<size_;++i)free_[i-1]=free_[i];--size_;bytes_-=r.bytes;free_[size_]={};return r;}
public:
    uint64_t hits=0,misses=0,evicted=0,retired=0;
    explicit RetiredStagingPool(uint64_t budget=32ull<<20):budget_(budget){}
    size_t count()const{return size_;}uint64_t bytes()const{return bytes_;}
    std::optional<RetiredStagingBuffer> take(uint64_t size){
        size_t best=size_;
        for(size_t i=0;i<size_;++i)if(free_[i].capacity>=size&&free_[i].capacity-size<=size&&
            (best==size_||free_[i].capacity<free_[best].capacity))best=i;
        if(best==size_){++misses;return {};}
        ++hits;return remove(best);
    }
    // False means ownership stays with the caller, including on early retirement.
    template<class Destroy> bool retire(RetiredStagingBuffer r,uint64_t completed,uint64_t now,Destroy destroy){
        if(r.serial>completed||!r.buffer||!r.memory||!r.mapped||!r.bytes||!r.capacity||r.capacity>r.bytes||r.bytes>budget_)return false;
        while(size_&&(size_==free_.size()||bytes_>budget_-r.bytes)){destroy(remove(0));++evicted;}
        r.idle_since=now;free_[size_++]=r;bytes_+=r.bytes;++retired;return true;
    }
    template<class Destroy> void trim(uint64_t now,uint64_t age,Destroy destroy){
        while(size_&&now>=free_[0].idle_since&&now-free_[0].idle_since>=age){destroy(remove(0));++evicted;}
    }
    template<class Destroy> void drain(Destroy destroy){while(size_)destroy(remove(0));}
};
}
