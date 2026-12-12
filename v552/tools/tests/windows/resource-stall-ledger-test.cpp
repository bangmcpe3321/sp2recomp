#include "resource_stall_ledger.h"
#include <cstdio>
#include <cstdlib>
using namespace nx::nvn;
static void check(bool value){if(!value)std::abort();}
int main(){
    ResourceStallLedger ledger;
    ResourceWorkRecord upload;upload.elapsed_ns=5'000'000;upload.bytes=4096;upload.first=true;
    upload.phase_ns[unsigned(ResourcePhase::Untile)]=3'000'000;upload.phase_ns[unsigned(ResourcePhase::Staging)]=2'000'000;
    ledger.note(upload);upload.first=false;ledger.note(upload);
    ResourceWorkRecord alloc;alloc.kind=ResourceWorkKind::StagingAllocate;alloc.elapsed_ns=1'000'000;ledger.note(alloc);
    ledger.presented(1,60'000'000,50'000'000,{4,12'000'000,12345});
    auto a=ledger.slow_frames.records[0];
    check(a.calls[0]==2&&a.ns[0]==10'000'000&&a.calls[2]==1&&a.ns[2]==1'000'000);
    check(a.files.calls==4&&a.files.ns==12'000'000&&a.files.bytes==12345);
    check(a.upload_phase_ns[unsigned(ResourcePhase::Untile)]==6'000'000);
    check(ledger.first_uploads==1&&ledger.repeat_uploads==1);
    ledger.presented(2,16'000'000,1,{5,13'000'000,15000});check(ledger.slow_frames.size==1);
    ledger.presented(3,70'000'000,1,{6,14'000'000,16000});a=ledger.slow_frames.records[1];
    check(a.calls[0]==0&&a.files.calls==1&&a.files.ns==1'000'000&&a.files.bytes==1000);
    for(unsigned i=0;i<200;++i){upload.elapsed_ns=(i+1)*1'000'000;upload.frame=i;ledger.note(upload);ledger.presented(i,(i+1)*1'000'000,0,{6,14'000'000,16000});}
    check(ledger.slow_work.size==64&&ledger.slow_frames.size==64);
    for(size_t i=0;i<64;++i){check(ledger.slow_work.records[i].elapsed_ns>=137'000'000);check(ledger.slow_frames.records[i].interval_ns>=137'000'000);}
    auto before=ledger.total_calls;upload.kind=ResourceWorkKind::Count;ledger.note(upload);check(ledger.total_calls==before);
    check(ledger.total_bytes[0]==202*4096ull);
    std::printf("PASS resource stall ledger: bounded slowest retention, nested timing separation, frame reset, file deltas, invalid kind, first/reupload counts; %zu fixed bytes\n",sizeof ledger);
}
