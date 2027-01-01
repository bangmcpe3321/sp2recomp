// Fixed-size, atomic metadata shared by guest dispatch and an on-stall reader.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <algorithm>

namespace nx::stall_shadow {
constexpr unsigned thread_limit=128,stack_limit=64,chain_limit=16,shot_limit=16,row_limit=8;
struct Frame {uint64_t target{},caller{};};
struct AtomicFrame {std::atomic<uint64_t> target{},caller{};};
struct Slot {
    std::atomic<uint64_t> sequence{},epoch{},birth{};
    std::atomic<int64_t> tid{};
    std::atomic<unsigned> depth{};
    std::array<AtomicFrame,stack_limit> stack{};
};
struct Chain {std::array<Frame,chain_limit> frames{};unsigned count{},depth{};bool consistent{};uint64_t frame{};};
struct Registry {
    std::array<Slot,thread_limit> slots{};
    std::atomic<unsigned> used{},overflow{};
    unsigned claim(int64_t tid,uint64_t birth){
        const auto index=used.fetch_add(1,std::memory_order_relaxed);
        if(index>=thread_limit){overflow.fetch_add(1,std::memory_order_relaxed);return thread_limit;}
        slots[index].birth.store(birth,std::memory_order_relaxed);
        slots[index].tid.store(tid,std::memory_order_release);return index;
    }
};
struct Writer {
    unsigned index=thread_limit,depth{};uint64_t epoch{};bool claimed{};
    void enter(Registry& registry,uint64_t generation,int64_t tid,uint64_t birth,uint64_t target,uint64_t caller){
        if(!claimed){index=registry.claim(tid,birth);claimed=true;}
        if(index==thread_limit)return;
        auto& slot=registry.slots[index];slot.sequence.fetch_add(1,std::memory_order_acq_rel);
        if(epoch!=generation){epoch=generation;depth=0;slot.epoch.store(epoch,std::memory_order_relaxed);}
        if(depth<stack_limit){slot.stack[depth].target.store(target,std::memory_order_relaxed);slot.stack[depth].caller.store(caller,std::memory_order_relaxed);}
        ++depth;slot.depth.store(depth,std::memory_order_relaxed);slot.sequence.fetch_add(1,std::memory_order_release);
    }
    void leave(Registry& registry,uint64_t generation){
        // An old scope may outlive its capture window and a later generation.
        if(index==thread_limit||epoch!=generation||!depth)return;
        auto& slot=registry.slots[index];slot.sequence.fetch_add(1,std::memory_order_acq_rel);
        --depth;slot.depth.store(depth,std::memory_order_relaxed);slot.sequence.fetch_add(1,std::memory_order_release);
    }
};
inline Chain read(const Slot& slot,uint64_t generation){
    for(unsigned attempt=0;attempt<3;++attempt){
        Chain chain;const auto before=slot.sequence.load(std::memory_order_acquire);if(before&1)continue;
        if(slot.epoch.load(std::memory_order_relaxed)!=generation)return chain;
        chain.depth=slot.depth.load(std::memory_order_relaxed);
        const unsigned bounded=std::min(chain.depth,stack_limit),first=bounded>chain_limit?bounded-chain_limit:0;
        chain.count=bounded-first;
        for(unsigned i=0;i<chain.count;++i){chain.frames[i].target=slot.stack[first+i].target.load(std::memory_order_relaxed);chain.frames[i].caller=slot.stack[first+i].caller.load(std::memory_order_relaxed);}
        std::atomic_thread_fence(std::memory_order_acquire);
        if(before==slot.sequence.load(std::memory_order_relaxed)){chain.consistent=true;return chain;}
    }return {};
}
struct Trigger {
    uint64_t last{},since{};unsigned shots{};bool fired{},initialized{};
    bool poll(uint64_t frame,uint64_t now,bool minimized){
        if(!initialized||frame!=last||minimized){last=frame;since=now;fired=false;initialized=true;return false;}
        if(frame<1000||fired||shots>=shot_limit||now<since||now-since<100'000'000)return false;
        fired=true;++shots;return true;
    }
};
struct Row {int64_t tid{};uint64_t cpu{},wall{};bool cpu_valid{};Chain chain;};
inline bool higher(const Row& a,const Row& b){
    const uint64_t ac=a.cpu_valid?a.cpu:0,bc=b.cpu_valid?b.cpu:0;
    if(ac!=bc)return ac>bc;
    if(a.cpu_valid!=b.cpu_valid)return a.cpu_valid;
    return a.chain.count>b.chain.count;
}
struct Shot {
    uint64_t generation{},first_frame{},last_frame{},gap_ns{},gate_ns{};unsigned count{};
    std::array<Row,row_limit> rows{};
    void add(const Row& row){
        if(count<row_limit)rows[count++]=row;
        else{auto* low=&rows[0];for(auto& r:rows)if(higher(*low,r))low=&r;if(higher(row,*low))*low=row;}
    }
};
static_assert(std::atomic<uint64_t>::is_always_lock_free && std::atomic<unsigned>::is_always_lock_free);
} // namespace nx::stall_shadow
