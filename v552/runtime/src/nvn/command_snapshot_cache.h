// Positive command-list snapshots live for one submission, as in g_called.
#pragma once
#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>
namespace nx::nvn {
inline bool command_snapshot_cache_on(){
    static const bool on=[](){const char* e=std::getenv("NX_COMMAND_SNAPSHOT_CACHE");return e&&e[0]=='1';}();return on;
}
template<class List>class CommandSnapshotCache {
    static constexpr size_t capacity=4096,probes=16;
    struct Slot {uint64_t handle=0,generation=0;std::shared_ptr<List> list;};
    std::array<Slot,capacity> slots_{};
    std::array<uint16_t,capacity> used_{};
    size_t count_=0;
    uint64_t generation_=1;
    static size_t bucket(uint64_t h){return size_t(((h^(h>>16))*0x9e3779b97f4a7c15ull)>>(64-12));}
public:
    const std::shared_ptr<List>* find(uint64_t h)const{
        const size_t first=bucket(h);
        for(size_t n=0;n<probes;++n){const auto& s=slots_[(first+n)&(capacity-1)];
            if(s.generation!=generation_)return nullptr;
            if(s.handle==h)return &s.list;
        }
        return nullptr;
    }
    bool add(uint64_t h,const std::shared_ptr<List>& list){
        if(!list)return false;
        const size_t first=bucket(h);
        for(size_t n=0;n<probes;++n){const size_t index=(first+n)&(capacity-1);auto& s=slots_[index];
            if(s.generation==generation_){if(s.handle==h)return true;continue;}
            if(count_>=capacity*3/4)return false;
            s={h,generation_,list};used_[count_++]=uint16_t(index);return true;
        }
        return false; // caller retains the original overflow map
    }
    void reset(){
        for(size_t n=0;n<count_;++n)slots_[used_[n]].list.reset();
        count_=0;++generation_;
        if(!generation_){for(auto& s:slots_)s.generation=0;generation_=1;}
    }
    size_t size()const{return count_;}
};
void command_snapshot_cache_log();
}
