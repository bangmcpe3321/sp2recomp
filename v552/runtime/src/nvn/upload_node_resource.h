// O(1) node allocation for one submit's upload index. Never owns upload bytes.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory_resource>
namespace nx::nvn {
class UploadNodeResource final : public std::pmr::memory_resource {
public:
    static constexpr size_t slot_bytes=128,slot_count=4096;
private:
    alignas(std::max_align_t) std::array<std::byte,slot_bytes*slot_count> storage_{};
    std::array<uint16_t,slot_count> free_{};
    size_t next_=0,free_count_=0,live_=0;
    void* do_allocate(size_t bytes,size_t alignment)override{
        if(bytes&&bytes<=slot_bytes&&alignment<=alignof(std::max_align_t)){
            size_t index;
            if(free_count_)index=free_[--free_count_];
            else if(next_<slot_count)index=next_++;
            else return std::pmr::new_delete_resource()->allocate(bytes,alignment);
            ++live_;return storage_.data()+index*slot_bytes;
        }
        return std::pmr::new_delete_resource()->allocate(bytes,alignment);
    }
    void do_deallocate(void* pointer,size_t bytes,size_t alignment)override{
        const uintptr_t base=reinterpret_cast<uintptr_t>(storage_.data()),p=reinterpret_cast<uintptr_t>(pointer);
        if(p>=base&&p-base<storage_.size()&&(p-base)%slot_bytes==0){
            free_[free_count_++]=uint16_t((p-base)/slot_bytes);--live_;
        }else std::pmr::new_delete_resource()->deallocate(pointer,bytes,alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource& other)const noexcept override{return this==&other;}
public:
    // Caller clears its map first. Overflow allocations are returned through
    // deallocate immediately; only this fixed metadata array persists.
    void release(){if(!live_){next_=free_count_=0;}}
    size_t live_slots()const{return live_;}
};
}
