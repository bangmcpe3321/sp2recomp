// Non-owning positions in the original history maps. Callers hold objects_lock.
// Appending to a mapped vector leaves its object address stable. Insert/erase
// must bump its hash bucket before a cached absence or pointer is reused.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
namespace nx::nvn {
inline bool history_position_lookup_on(){static const bool on=[](){const char* e=std::getenv("NX_HISTORY_POSITION_CACHE");return e&&e[0]=='1';}();return on;}
constexpr size_t kHistoryPositionSlots=2048;
inline size_t history_position_bucket(uint64_t pool,uint32_t id){return size_t(((pool^(pool>>17))*0x9e3779b97f4a7c15ull)^(uint64_t(id)*0xc2b2ae3d27d4eb4full))&(kHistoryPositionSlots-1);}
struct HistoryPositionStamp {uint64_t domain=0,version=0;};
template<class Counter=uint64_t>class BasicHistoryLookupEpochs {
    static_assert(std::is_unsigned_v<Counter>);
    std::array<Counter,kHistoryPositionSlots> versions_{};
    uint64_t domain_=1;
public:
    HistoryPositionStamp stamp(uint64_t pool,uint32_t id)const{return {domain_,uint64_t(versions_[history_position_bucket(pool,id)])};}
    void changed(uint64_t pool,uint32_t id){
        if(++versions_[history_position_bucket(pool,id)]==0){++domain_;versions_.fill(0);}
    }
};
using HistoryLookupEpochs=BasicHistoryLookupEpochs<>;
template<class Value>class HistoryPositionCache {
    struct Entry {uint64_t pool=0;uint32_t id=0;HistoryPositionStamp stamp;const void* owner=nullptr;const Value* value=nullptr;};
    std::array<Entry,kHistoryPositionSlots> entries_{};
public:
    template<class Counter>bool find(uint64_t pool,uint32_t id,const BasicHistoryLookupEpochs<Counter>& epochs,const Value*& value)const{
        const auto& e=entries_[history_position_bucket(pool,id)];const auto stamp=epochs.stamp(pool,id);
        if(e.owner!=&epochs||e.pool!=pool||e.id!=id||e.stamp.domain!=stamp.domain||e.stamp.version!=stamp.version)return false;
        value=e.value;return true; // nullptr is a version-checked map absence.
    }
    template<class Counter>void store(uint64_t pool,uint32_t id,const BasicHistoryLookupEpochs<Counter>& epochs,const Value* value){entries_[history_position_bucket(pool,id)]={pool,id,epochs.stamp(pool,id),&epochs,value};}
};
}
