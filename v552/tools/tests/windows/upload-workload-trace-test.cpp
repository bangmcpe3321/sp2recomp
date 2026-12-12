#include "upload_workload_trace.h"
#include <cassert>
#include <memory>
#include <string>
using nx::nvn::UploadWorkloadCapture;
static void request(UploadWorkloadCapture& c,uint64_t p){c.request_begin(p,64,256,256);c.request_end();}
static std::string output(const UploadWorkloadCapture& c){
    FILE* f=std::tmpfile();assert(f);assert(c.write(f));assert(!std::fflush(f));std::rewind(f);
    std::string s;char b[512];while(auto n=std::fread(b,1,sizeof b,f))s.append(b,n);assert(!std::ferror(f));assert(!std::fclose(f));return s;
}
int main(){
    auto p=std::make_unique<UploadWorkloadCapture>();auto& c=*p;
    assert(!c.requests()&&!c.events()&&!c.write(nullptr));
    // Mid-submit starts, light/plaza and pipeline-building frames are rejected.
    request(c,1000);c.presented(1,1200,1,0);assert(!c.events());
    for(auto args:std::array<std::array<uint64_t,3>,4>{{{100,1,0},{1200,2,0},{1200,1,1},{1801,1,0}}}){
        c.event({2});request(c,2000);c.presented(2,args[0],uint32_t(args[1]),args[2]);assert(!c.events());
    }
    c.event({2});request(c,4096);c.event({3,4100,1});request(c,4096);c.presented(3,1200,1,0);
    assert(c.requests()==2&&c.events()==4&&c.frame()==3&&c.draws()==1200);
    const auto first=output(c);assert(first.find("2,0,0,0,0\n1,4096,64,256,256\n3,4100,1,0,0\n1,4096,64,256,256\n")!=std::string::npos);
    // Only a strictly stronger valid candidate replaces the saved frame.
    for(unsigned round=0;round<6;++round){
        c.event({2});for(unsigned n=0;n<round+3;++n)request(c,8192+round*256);
        c.presented(4+round,1100+round,1,0);assert(c.requests()==round+3&&c.frame()==4+round);
        auto s=output(c);assert(s.find(std::to_string(8192+round*256))!=std::string::npos);
    }
    const auto best=output(c);
    c.event({2});for(size_t n=0;n<UploadWorkloadCapture::capacity+1;++n)request(c,16384);
    c.presented(20,1300,1,0);assert(output(c)==best); // bounded overflow cannot replace it
    // Reset/invalidation during allocation cannot be represented atomically;
    // reject such a frame instead of exporting a misleading event ordering.
    for(uint64_t kind:{2,3}){
        c.event({2});for(unsigned n=0;n<20;++n)request(c,32768);
        c.request_begin(32768,64,256,256);c.event({kind,32768,1});c.request_end();
        c.presented(21,1300,1,0);assert(output(c)==best);
    }
    c.event({2});for(unsigned n=0;n<30;++n)request(c,65536); // unfinished frame is not exported
    assert(output(c)==best&&c.accepted()==7);
    p=std::make_unique<UploadWorkloadCapture>();
    p->event({3,4000,64});p->event({2});request(*p,4096);p->presented(30,1200,1,0);
    assert(p->events()==2&&p->requests()==1); // pre-upload maintenance is superseded
    std::printf("PASS upload workload capture: heavy/pipeline/reset admission, exact metadata order, six buffer swaps, overflow and nested-allocation rejection, unfinished-frame preservation; %zu bytes fixed\n",sizeof c);
}
