// Fixed-size host-work history. No Vulkan calls, payload copies or file I/O.
#pragma once
#include <array>
#include <cstdint>
#include <algorithm>
namespace nx::nvn {
enum class ResourceWorkKind:unsigned {Upload,ImageCreate,StagingAllocate,Count};
enum class ResourcePhase:unsigned {Other,Untile,Decode,Staging,Encoding,Count};
constexpr unsigned resource_kinds=unsigned(ResourceWorkKind::Count),resource_phases=unsigned(ResourcePhase::Count);
struct ResourceWorkRecord {
    uint64_t frame=0,memory=0,bytes=0,elapsed_ns=0;
    std::array<uint64_t,resource_phases> phase_ns{};
    uint32_t width=0,height=0,format=0;
    ResourceWorkKind kind=ResourceWorkKind::Upload;
    bool first=false;
};
struct ResourceFileWork {uint64_t calls=0,ns=0,bytes=0;};
struct ResourceFrameWork {
    uint64_t frame=0,interval_ns=0,submit_ns=0;
    std::array<uint64_t,resource_kinds> calls{},ns{},bytes{};
    std::array<uint64_t,resource_phases> upload_phase_ns{};
    ResourceFileWork files;
};
template<class T,size_t Capacity> struct ResourceSlowest {
    std::array<T,Capacity> records{};size_t size=0;
    template<class Cost> void add(const T& record,Cost cost){
        if(size<Capacity){records[size++]=record;return;}
        auto smallest=std::min_element(records.begin(),records.end(),[&](const T& a,const T& b){return cost(a)<cost(b);});
        if(cost(record)>cost(*smallest))*smallest=record;
    }
};
class ResourceStallLedger {
    ResourceFrameWork pending_;
    ResourceFileWork previous_files_;
public:
    ResourceSlowest<ResourceWorkRecord,64> slow_work;
    ResourceSlowest<ResourceFrameWork,64> slow_frames;
    std::array<uint64_t,resource_kinds> total_calls{},total_ns{},total_bytes{};
    uint64_t first_uploads=0,repeat_uploads=0;
    void note(const ResourceWorkRecord& record){
        const unsigned kind=unsigned(record.kind);if(kind>=resource_kinds)return;
        ++pending_.calls[kind];pending_.ns[kind]+=record.elapsed_ns;pending_.bytes[kind]+=record.bytes;
        ++total_calls[kind];total_ns[kind]+=record.elapsed_ns;total_bytes[kind]+=record.bytes;
        if(record.kind==ResourceWorkKind::Upload){
            ++(record.first?first_uploads:repeat_uploads);
            for(unsigned i=0;i<resource_phases;++i)pending_.upload_phase_ns[i]+=record.phase_ns[i];
        }
        if(record.elapsed_ns>=1'000'000)slow_work.add(record,[](const auto& r){return r.elapsed_ns;});
    }
    void presented(uint64_t frame,uint64_t interval,uint64_t submit,ResourceFileWork files){
        pending_.frame=frame;pending_.interval_ns=interval;pending_.submit_ns=submit;
        pending_.files={files.calls-previous_files_.calls,files.ns-previous_files_.ns,files.bytes-previous_files_.bytes};
        previous_files_=files;
        if(interval>=50'000'000)slow_frames.add(pending_,[](const auto& r){return r.interval_ns;});
        pending_={};
    }
};
}
