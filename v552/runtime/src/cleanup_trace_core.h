// Bounded metadata accounting. Independent of guest state and OS clock APIs.
#pragma once
#include <array>
#include <cstdint>
#include <mutex>
namespace nx::cleanup_trace {
constexpr unsigned phases=24,max_depth=64,per_partition=32;
constexpr uint64_t first_frame=1000,frame_capacity=8192;
struct Stamp{uint64_t wall{},cpu{},frame{};bool valid{};};
struct Metric{
    uint64_t calls{},wall{},cpu{},self_wall{},self_cpu{},valid_calls{},self_valid_calls{};
    uint64_t max_wall{},max_cpu{},wall_target{},cpu_target{},wall_caller{},cpu_caller{};
};
struct Event{
    uint64_t id{},thread{},begin_frame{},end_frame{},wall{},cpu{},overflows{},accounting_errors{};
    unsigned root_kind{};bool valid{};std::array<Metric,phases> metrics{};
};
struct Node{Stamp begin{};uint64_t target{},caller{},child_wall{},child_cpu{};unsigned phase{};bool children_valid=true;};
struct Token{unsigned slot{};uint64_t generation{};bool valid{};};
struct Context{
    std::array<Node,max_depth> nodes{};Event event{};unsigned depth{};uint64_t generation{};
    bool active()const{return depth!=0;}
    Token enter(unsigned phase,uint64_t target,uint64_t caller,Stamp now,bool root,uint64_t thread,uint64_t id){
        if(phase>=phases||(!active()&&!root))return {};
        if(!active()){event={};event.id=id;event.thread=thread;event.root_kind=phase;event.begin_frame=now.frame;++generation;}
        if(depth==max_depth){++event.overflows;return {};}
        const auto slot=depth++;nodes[slot]={now,target,caller,0,0,phase,true};return {slot,generation,true};
    }
    bool leave(Token token,Stamp end){
        if(!token.valid)return false;
        if(token.generation!=generation||!depth||token.slot!=depth-1){++event.accounting_errors;return false;}
        auto& node=nodes[--depth];auto& metric=event.metrics[node.phase];
        const auto wall=end.wall>=node.begin.wall?end.wall-node.begin.wall:0;
        const bool valid=node.begin.valid&&end.valid&&end.cpu>=node.begin.cpu;
        const auto cpu=valid?end.cpu-node.begin.cpu:0;
        ++metric.calls;metric.wall+=wall;if(valid){metric.cpu+=cpu;++metric.valid_calls;}
        if(wall>=node.child_wall)metric.self_wall+=wall-node.child_wall;else ++event.accounting_errors;
        if(valid&&node.children_valid&&cpu>=node.child_cpu){metric.self_cpu+=cpu-node.child_cpu;++metric.self_valid_calls;}
        if(wall>metric.max_wall){metric.max_wall=wall;metric.wall_target=node.target;metric.wall_caller=node.caller;}
        if(valid&&cpu>metric.max_cpu){metric.max_cpu=cpu;metric.cpu_target=node.target;metric.cpu_caller=node.caller;}
        if(depth){auto& parent=nodes[depth-1];parent.child_wall+=wall;parent.child_cpu+=cpu;parent.children_valid&=valid;return false;}
        event.end_frame=end.frame;event.wall=wall;event.cpu=cpu;event.valid=valid;return true;
    }
};
struct Aggregate{
    uint64_t roots{},valid_roots{},wall{},cpu{},begin_frame{},end_frame{},overflows{},accounting_errors{};
    std::array<Metric,phases> metrics{};
    void add(const Event& e){
        if(!roots||e.begin_frame<begin_frame)begin_frame=e.begin_frame;
        if(e.end_frame>end_frame)end_frame=e.end_frame;
        ++roots;valid_roots+=unsigned(e.valid);wall+=e.wall;if(e.valid)cpu+=e.cpu;
        overflows+=e.overflows;accounting_errors+=e.accounting_errors;
        for(unsigned k=0;k<phases;++k){auto& a=metrics[k];const auto& b=e.metrics[k];
            a.calls+=b.calls;a.wall+=b.wall;a.cpu+=b.cpu;a.self_wall+=b.self_wall;a.self_cpu+=b.self_cpu;
            a.valid_calls+=b.valid_calls;a.self_valid_calls+=b.self_valid_calls;
            if(b.max_wall>a.max_wall){a.max_wall=b.max_wall;a.wall_target=b.wall_target;a.wall_caller=b.wall_caller;}
            if(b.max_cpu>a.max_cpu){a.max_cpu=b.max_cpu;a.cpu_target=b.cpu_target;a.cpu_caller=b.cpu_caller;}
        }
    }
};
struct Store{
    std::array<std::array<Event,per_partition>,2> events{};std::array<uint64_t,2> used{},dropped{};std::mutex mutex;
    Aggregate total{};std::array<Aggregate,frame_capacity> frames{};uint64_t outside_frame_window{};
    bool closed{};
    void add(const Event& event){
        // CPU-positive roots get separate capacity from low/unknown-CPU roots.
        const unsigned part=event.valid&&event.cpu>=1'000'000?1:0;
        std::lock_guard guard(mutex);if(closed)return;
        // Aggregate every root, including sub-millisecond work. No admission
        // threshold can hide thousands of short calls accumulating in one frame.
        total.add(event);
        if(event.end_frame>=first_frame&&event.end_frame-first_frame<frame_capacity)frames[event.end_frame-first_frame].add(event);
        else ++outside_frame_window;
        if(event.wall<50'000'000)return;
        if(used[part]==per_partition){++dropped[part];return;}
        events[part][used[part]++]=event;
    }
};
}
