// Optional bounded metadata capture. Called only by the graphics owner; no I/O
// or clocks per request, no guest data bytes, no changes to upload ownership.
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
namespace nx::nvn {
struct UploadWorkloadEvent {uint64_t kind=0,address=0,size=0,padded=0,alignment=0;};
class UploadWorkloadCapture {
public:
    static constexpr size_t capacity=32768;
private:
    struct Buffer {std::array<UploadWorkloadEvent,capacity> events{};size_t count=0,requests=0;bool overflow=false,nested_mutation=false;};
    std::array<Buffer,2> buffers_{};
    unsigned current_=0,best_=1;
    uint64_t frame_=0,draws_=0,accepted_=0,rejected_=0;
    unsigned requests_in_progress_=0;
public:
    void event(UploadWorkloadEvent e){
        auto& b=buffers_[current_];
        // Maintenance before the frame's first upload is superseded by a
        // reset. Keep all requests; never trim a partially observed submit.
        if(e.kind==2&&!b.requests&&!requests_in_progress_){b.count=0;b.overflow=b.nested_mutation=false;}
        if(requests_in_progress_&&(e.kind==2||e.kind==3))b.nested_mutation=true;
        if(b.count==capacity){b.overflow=true;return;}
        b.events[b.count++]=e;if(e.kind==1)++b.requests;
    }
    void request_begin(uint64_t p,uint64_t size,uint64_t padded,uint64_t align){event({1,p,size,padded,align});++requests_in_progress_;}
    void request_end(){--requests_in_progress_;}
    void presented(uint64_t frame,uint64_t draws,uint32_t interval,uint64_t pipelines){
        auto& b=buffers_[current_];const auto& best=buffers_[best_];
        // Choose a complete pipeline-free heavy gameplay frame. The trace must
        // begin with reset so replay never borrows unrecorded cached snapshots.
        const bool valid=b.count&&!b.overflow&&!b.nested_mutation&&!requests_in_progress_&&b.events[0].kind==2&&interval==1&&
            !pipelines&&draws>=1100&&draws<=1800&&b.requests;
        if(valid&&b.requests>best.requests){best_=current_;current_^=1;frame_=frame;draws_=draws;++accepted_;}
        else if(b.count)++rejected_;
        // O(1) buffer exchange, with no allocation or event-array copy.
        auto& next=buffers_[current_];next.count=next.requests=0;next.overflow=next.nested_mutation=false;
    }
    size_t requests()const{return buffers_[best_].requests;}
    size_t events()const{return buffers_[best_].count;}
    uint64_t frame()const{return frame_;}
    uint64_t draws()const{return draws_;}
    uint64_t accepted()const{return accepted_;}
    uint64_t rejected()const{return rejected_;}
    bool write(FILE* f)const{
        const auto& b=buffers_[best_];if(!f||!b.count)return false;
        if(std::fprintf(f,"# sp2-upload-workload-v1 frame=%llu draws=%llu requests=%zu events=%zu\nkind,address,size,padded,alignment\n",
            (unsigned long long)frame_,(unsigned long long)draws_,b.requests,b.count)<0)return false;
        for(size_t n=0;n<b.count;++n){const auto& e=b.events[n];
            if(std::fprintf(f,"%llu,%llu,%llu,%llu,%llu\n",(unsigned long long)e.kind,(unsigned long long)e.address,
                (unsigned long long)e.size,(unsigned long long)e.padded,(unsigned long long)e.alignment)<0)return false;
        }
        return !std::ferror(f);
    }
};
inline const char* upload_workload_path(){
    // Frame selection uses the existing per-present draw/pipeline accounting.
    static const char* path=[](){const char* p=std::getenv("NX_UPLOAD_WORKLOAD_CSV");const char* frames=std::getenv("NX_FRAME_CSV");return p&&*p&&frames&&*frames?p:nullptr;}();return path;
}
inline UploadWorkloadCapture* upload_workload_capture(){
    if(!upload_workload_path())return nullptr;
    static std::unique_ptr<UploadWorkloadCapture> capture{new(std::nothrow) UploadWorkloadCapture};return capture.get();
}
inline void upload_workload_event(uint64_t kind,const uint8_t* p=nullptr,uint64_t size=0,uint64_t padded=0,uint64_t align=0){
    if(auto* capture=upload_workload_capture())capture->event({kind,reinterpret_cast<uintptr_t>(p),size,padded,align});
}
class UploadWorkloadRequest {
    UploadWorkloadCapture* capture_;
public:
    UploadWorkloadRequest(const uint8_t* p,uint64_t size,uint64_t padded,uint64_t align):capture_(upload_workload_capture()){
        if(capture_)capture_->request_begin(reinterpret_cast<uintptr_t>(p),size,padded,align);
    }
    ~UploadWorkloadRequest(){if(capture_)capture_->request_end();}
    UploadWorkloadRequest(const UploadWorkloadRequest&)=delete;
};
}
