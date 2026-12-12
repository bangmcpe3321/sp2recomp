// Opt-in operation timing; no per-draw probes, no payload capture, write at close.
#pragma once
#include "resource_stall_ledger.h"
#include "platform.h"
#include <nx/runtime.h>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <string>
namespace nx::nvn {
inline ResourceStallLedger g_resource_stalls;
inline std::atomic<uint64_t> g_resource_file_calls{},g_resource_file_ns{},g_resource_file_bytes{};
inline bool resource_stall_on(){
    static const bool on=[](){const char* e=std::getenv("NX_RESOURCE_STALL_PROFILE");return e&&e[0]=='1';}();return on;
}
inline void resource_file_completed(uint64_t ns,uint64_t bytes){
    if(!resource_stall_on())return;
    g_resource_file_ns.fetch_add(ns,std::memory_order_relaxed);g_resource_file_bytes.fetch_add(bytes,std::memory_order_relaxed);
    g_resource_file_calls.fetch_add(1,std::memory_order_relaxed);
}
class ResourceWorkScope {
    ResourceWorkRecord record_;
    uint64_t start_=0,last_=0;ResourcePhase phase_=ResourcePhase::Other;
    bool on_=false;
    void account(uint64_t now){if(now>=last_)record_.phase_ns[unsigned(phase_)]+=now-last_;last_=now;}
public:
    ResourceWorkScope(ResourceWorkKind kind,uint64_t memory,uint32_t width,uint32_t height,uint32_t format,uint64_t bytes,bool first):on_(resource_stall_on()){
        if(!on_)return;
        record_.kind=kind;record_.memory=memory;record_.width=width;record_.height=height;record_.format=format;
        record_.bytes=bytes;record_.first=first;record_.frame=g_frame.load(std::memory_order_relaxed);
        start_=last_=plat::monotonic_ns();
    }
    void phase(ResourcePhase next){if(!on_)return;account(plat::monotonic_ns());phase_=next;}
    void bytes(uint64_t value){if(on_)record_.bytes=value;}
    ~ResourceWorkScope(){if(!on_)return;const uint64_t end=plat::monotonic_ns();account(end);record_.elapsed_ns=end>=start_?end-start_:0;g_resource_stalls.note(record_);}
    ResourceWorkScope(const ResourceWorkScope&)=delete;
};
inline void resource_stall_presented(uint64_t frame,uint64_t interval,uint64_t submit){
    if(!resource_stall_on())return;
    g_resource_stalls.presented(frame,interval,submit,{g_resource_file_calls.load(std::memory_order_relaxed),g_resource_file_ns.load(std::memory_order_relaxed),g_resource_file_bytes.load(std::memory_order_relaxed)});
}
inline void resource_stall_save(){
    if(!resource_stall_on())return;
    const char* base=std::getenv("NX_RESOURCE_PROFILE_CSV");if(!base||!*base)return;
    auto& ledger=g_resource_stalls;
    auto sorted_work=ledger.slow_work;
    auto sorted_frames=ledger.slow_frames;
    std::sort(sorted_work.records.begin(),sorted_work.records.begin()+sorted_work.size,[](const auto& a,const auto& b){return a.elapsed_ns>b.elapsed_ns;});
    std::sort(sorted_frames.records.begin(),sorted_frames.records.begin()+sorted_frames.size,[](const auto& a,const auto& b){return a.interval_ns>b.interval_ns;});
    bool ok=true;
    if(FILE* f=plat::fopen_utf8(std::string(base)+".work.csv","wb")){
        std::fprintf(f,"frame,kind,width,height,nvn_format,source_or_allocation_bytes,first,memory,host_ms,other_ms,untile_ms,decode_ms,staging_ms,encoding_ms\n");
        for(size_t i=0;i<sorted_work.size;++i){const auto& r=sorted_work.records[i];const char* names[]={"upload","image creation","staging allocation"};
            std::fprintf(f,"%llu,%s,%u,%u,%u,%llu,%u,%llx,%.6f",(unsigned long long)r.frame,names[unsigned(r.kind)],r.width,r.height,r.format,(unsigned long long)r.bytes,unsigned(r.first),(unsigned long long)r.memory,double(r.elapsed_ns)/1e6);
            for(auto ns:r.phase_ns)std::fprintf(f,",%.6f",double(ns)/1e6);std::fputc('\n',f);
        }
        ok=!std::ferror(f);ok=std::fclose(f)==0&&ok;
    }else ok=false;
    if(FILE* f=plat::fopen_utf8(std::string(base)+".frames.csv","wb")){
        std::fprintf(f,"frame,interval_ms,submit_ms,uploads,upload_ms,image_creates,image_create_ms,staging_allocations,staging_allocate_ms,file_reads,completed_file_read_ms,file_bytes,upload_other_ms,untile_ms,decode_ms,staging_ms,encoding_ms\n");
        for(size_t i=0;i<sorted_frames.size;++i){const auto& r=sorted_frames.records[i];
            std::fprintf(f,"%llu,%.6f,%.6f,%llu,%.6f,%llu,%.6f,%llu,%.6f,%llu,%.6f,%llu",(unsigned long long)r.frame,double(r.interval_ns)/1e6,double(r.submit_ns)/1e6,(unsigned long long)r.calls[0],double(r.ns[0])/1e6,(unsigned long long)r.calls[1],double(r.ns[1])/1e6,(unsigned long long)r.calls[2],double(r.ns[2])/1e6,(unsigned long long)r.files.calls,double(r.files.ns)/1e6,(unsigned long long)r.files.bytes);
            for(auto ns:r.upload_phase_ns)std::fprintf(f,",%.6f",double(ns)/1e6);std::fputc('\n',f);
        }
        const bool written=!std::ferror(f);ok=std::fclose(f)==0&&written&&ok;
    }else ok=false;
    log("resource timing: %s %zu slow operations / %zu slow frame intervals; %llu first uploads, %llu reuploads; fixed ledger %zu bytes; completed host work can overlap; staging allocation is nested inside upload staging, not additive",ok?"saved":"FAILED to save",sorted_work.size,sorted_frames.size,(unsigned long long)ledger.first_uploads,(unsigned long long)ledger.repeat_uploads,sizeof(ResourceStallLedger));
}
}
