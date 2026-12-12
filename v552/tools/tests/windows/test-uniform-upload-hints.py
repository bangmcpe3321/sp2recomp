"""Emit tests of production uniform hints + buffer_of + upload dedup, no GPU."""
from pathlib import Path
import argparse
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--emit',type=Path,required=True)
args=parser.parse_args()
root=Path(__file__).resolve().parents[3]
source=(root/'runtime/src/nvn/nvn_sets.cpp').read_text(encoding='utf-8')
dedup=(root/'runtime/src/nvn/nvn_dedup.cpp').read_text(encoding='utf-8')
written=(root/'runtime/src/nvn/nvn_written.cpp').read_text(encoding='utf-8')
def function(text,anchor):
    assert text.count(anchor)==1,anchor
    begin=text.index(anchor);start=text.index('{',begin);end=start+1;depth=1
    while depth:
        depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[begin:end]
code=r'''
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory_resource>
#include <vector>
#include "upload_range_filter.h"
#include "upload_node_resource.h"
#include "descriptor_input_memo.h"
#include "upload_cache_epoch.h"
#include "parallel_upload_prepare.h"
#include "upload_workload_trace.h"
#include "stream_upload_copy.h"
#include "fine_upload_invalidation.h"
#include "upload_invalidation_bounds.h"
#include "upload_alignment_mask.h"
#include "cpu_upload_revalidation.h"
#include "buffer_range_fastpath.h"
#include "compact_uniform_upload.h"
using nx::nvn::compact_uniform_minimum;
uint64_t compact_uniform_alignment(){return 0;} // legacy-policy fixtures keep compaction off
using nx::nvn::buffer_range_fastpath_on;
using nx::nvn::UploadRangeFilter;
using nx::nvn::UploadNodeResource;
using nx::nvn::g_descriptor_input_epoch;
using nx::nvn::descriptor_input_barrier;
using nx::nvn::upload_workload_event;
using nx::nvn::UploadWorkloadRequest;
using nx::nvn::FineUploadInvalidationFilter;
using nx::nvn::fine_upload_invalidation_on;
using nx::nvn::UploadInvalidationBounds;
using nx::nvn::upload_invalidation_bounds_on;
using nx::nvn::upload_alignment_uses_mask;
using nx::nvn::upload_alignment_mask_on;
using nx::nvn::upload_offset_aligned;
using VkCommandBuffer=uint64_t;
struct VkDescriptorBufferInfo {uint64_t buffer=0,offset=0,range=0;};
struct Upload {uint64_t buffer=1,offset=0;uint8_t* ptr=nullptr;};
enum class CpuReplayStage {BufferPrepare,UploadReuse};
struct CpuReplayScope {explicit CpuReplayScope(CpuReplayStage){}};
constexpr int kStages=6;
constexpr unsigned kSlowUploads=1;
bool slow=false,pending=false;
bool draw_slow(unsigned){return slow;}
bool written_separate(){return false;}
bool written_ranges_present(){return pending;}
struct FakeRegion {uint64_t size;};std::map<const uint8_t*,FakeRegion> written_model;
bool written_overlaps(const uint8_t* p,uint64_t size){return pending&&(written_model.empty()||nx::nvn::written_range_overlaps(written_model,p,size));}
std::vector<uint8_t> ring(8<<20),gpu(0x10000);
uint64_t cursor=0,allocations=0,original_reads=0,written_reads=0;
void dedup_reset();
Upload upload_alloc(uint64_t bytes,uint64_t align){
    uint64_t at=(cursor+align-1)&~(align-1);
    if(at+bytes>ring.size()){dedup_reset();at=0;}
    assert(at+bytes<=ring.size());cursor=at+bytes;++allocations;
    return {1,at,ring.data()+at};
}
bool written_read(VkCommandBuffer,const uint8_t* p,uint64_t size,uint64_t padded,uint64_t,Upload& out){
    if(!written_overlaps(p,size))return false;
    assert(padded<=gpu.size());++written_reads;out={2,0,gpu.data()};return true;
}
Upload written_bind(VkCommandBuffer,const uint8_t*,uint64_t,uint64_t){return {2,0,gpu.data()};}
struct WriteBack {uint8_t* from;uint8_t* to;uint64_t bytes;};
std::vector<WriteBack> g_write_backs;
''' + dedup[dedup.index('namespace {'):dedup.index('// c[0], the NVN')] + '\n' + function(written,'Upload read_upload(') + '\n' + function(source,'VkDescriptorBufferInfo buffer_of(') + '\n' + source[source.index('struct UniformUploadHint {'):source.index('// Immutable host support/driver blocks')] + r'''
unsigned checks=0;
void check(bool value){++checks;assert(value);}
std::vector<uint8_t> bytes(1024*1024);
void verify(const VkDescriptorBufferInfo& info,const uint8_t* source,uint64_t size,uint64_t minimum){
    const uint64_t padded=std::max<uint64_t>((size+15)&~15ull,minimum);
    check(info.range==padded&&info.offset%256==0);
    if(written_overlaps(source,size)){check(info.buffer==2);check(std::memcmp(gpu.data(),gpu.data()+info.offset,padded)==0);return;}
    check(info.buffer==1&&info.offset+padded<=ring.size());
    const uint8_t* result=ring.data()+info.offset;
    check(!source||!size||std::memcmp(result,source,size)==0);
    for(uint64_t i=source?size:0;i<padded;++i)if(result[i]!=0){check(false);}
    check(true);
}
void request(const uint8_t* source,uint64_t size,uint64_t minimum,int stage,int index){
    verify(uniform_buffer_of(0,source,size,minimum,stage,index),source,size,minimum);
}
uint64_t random_state=0x724572845ull;
uint64_t random_value(){random_state^=random_state<<13;random_state^=random_state>>7;random_state^=random_state<<17;return random_state;}
void reset(){dedup_reset();cursor=0;}
double benchmark(bool hints,bool collisions=false,bool disjoint_write=false){
    reset();pending=slow=false;written_model.clear();
    if(disjoint_write){pending=true;written_model[bytes.data()+bytes.size()-1024]={128};}
    std::array<const uint8_t*,16> sources{};
    if(collisions){
        unsigned found=0;
        for(unsigned at=0;at+128<bytes.size()&&found<sources.size();at+=16)
            if(&front_of(bytes.data()+at)==&front_of(bytes.data()))sources[found++]=bytes.data()+at;
        check(found==sources.size());
    }else for(unsigned slot=0;slot<sources.size();++slot)sources[slot]=bytes.data()+slot*128;
    auto begin=std::chrono::steady_clock::now();uint64_t sum=0;
    for(unsigned i=0;i<1000000;++i){unsigned slot=i%16;
        const auto* p=sources[slot];
        const auto result=hints?uniform_buffer_of(0,p,128,4096,1,slot):buffer_of(0,p,128,4096);
        sum^=result.offset;
    }
    if(sum==1)std::puts("impossible");
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
}
int main(){
    for(size_t i=0;i<bytes.size();++i)bytes[i]=uint8_t(i*17+31);
    const char* option=std::getenv("NX_UNIFORM_UPLOAD_HINTS");
    const bool enabled=!(option&&option[0]=='0')&&!std::getenv("NX_NO_DEDUP");
    reset();
    for(unsigned i=0;i<1000;++i)request(bytes.data(),128,4096,1,3);
    check(enabled?g_uniform_hint_hits==999:g_uniform_hint_hits==0);
    // Exact source, payload/padding, stage/slot and invalid index cases.
    request(bytes.data(),127,4096,1,3);request(bytes.data(),128,65536,1,3);
    request(bytes.data()+1024,128,4096,1,3);request(bytes.data(),128,4096,5,17);
    for(int stage:{-1,6})request(bytes.data(),128,4096,stage,0);
    for(int slot:{-1,18})request(bytes.data(),128,4096,0,slot);
    request(nullptr,0,4096,1,3);request(bytes.data(),0,4096,1,3);
    // In-place inline update: existing invalidation must defeat a warmed hint.
    dedup_invalidate(bytes.data(),128);bytes[4]^=0xf3;request(bytes.data(),128,4096,1,3);
    auto hits=g_uniform_hint_hits;const auto upload_epoch=nx::nvn::g_upload_cache_epoch;
    descriptor_input_barrier();request(bytes.data(),128,4096,1,3);
    check(nx::nvn::g_upload_cache_epoch==upload_epoch);
    check(g_uniform_hint_hits-hits==(enabled&&nx::nvn::uniform_cache_lifetime_on()?1u:0u));
    // Repeated nested-list boundaries leave source bytes and ownership intact.
    hits=g_uniform_hint_hits;
    for(unsigned n=0;n<128;++n){descriptor_input_barrier();request(bytes.data(),128,4096,1,3);}
    check(g_uniform_hint_hits-hits==(enabled&&nx::nvn::uniform_cache_lifetime_on()?128u:0u));
    // Compute/written-region reads remain live even when the guest key repeats.
    pending=true;descriptor_input_barrier();
    for(unsigned i=0;i<20;++i){std::fill(gpu.begin(),gpu.end(),uint8_t(i));request(bytes.data(),128,4096,1,3);}
    check(written_reads==20);pending=false;descriptor_input_barrier();request(bytes.data(),128,4096,1,3);
    // Other GPU-written buffers must not disable a proven-disjoint hint.
    pending=true;written_model[bytes.data()+65536]={256};descriptor_input_barrier();dedup_invalidate(bytes.data()+65536,256);
    hits=g_uniform_hint_hits;
    for(unsigned i=0;i<1000;++i)request(bytes.data(),128,4096,1,3);
    check(g_uniform_hint_hits-hits==(enabled&&buffer_range_fastpath_on()?999u:0u));
    // A later writer reaching that source invalidates and excludes the old hint.
    written_model[bytes.data()]={128};descriptor_input_barrier();hits=g_uniform_hint_hits;
    for(unsigned i=0;i<20;++i)request(bytes.data(),128,4096,1,3);
    check(g_uniform_hint_hits==hits);written_model.clear();pending=false;descriptor_input_barrier();
    slow=true;hits=g_uniform_hint_hits;for(unsigned i=0;i<10;++i)request(bytes.data(),128,4096,1,3);
    check(g_uniform_hint_hits==hits);slow=false;
    // Ring rotation during a miss must not publish the pre-reset epoch.
    reset();cursor=ring.size()-16;request(bytes.data(),128,4096,1,3);
    check(g_uniform_upload_hints[1][3].epoch==0);request(bytes.data(),128,4096,1,3);
    for(unsigned i=0;i<12000;++i){
        unsigned at=random_value()%16000,size=1+random_value()%512,minimum=random_value()%7==0?65536:4096;
        if(i%5==0){dedup_invalidate(bytes.data()+at,size);bytes[at]^=0x45;}
        if(i%101==0)reset();
        request(bytes.data()+at,size,minimum,random_value()%6,random_value()%18);
    }
    check(sizeof g_uniform_upload_hints<8*1024);
    std::printf("PASS actual uniform preparation and dedup: %u byte/lifetime/policy checks; %zu bytes fixed\n",checks,sizeof g_uniform_upload_hints);
    for(unsigned i=0;i<3;++i){
        double old=benchmark(false),now=benchmark(true);
        std::printf("SYNTHETIC repeated uniform preparation (not FPS): original %.3f ms, hinted %.3f ms;1000000 requests\n",old,now);
        old=benchmark(false,true);now=benchmark(true,true);
        std::printf("SYNTHETIC colliding uniform lookups (not FPS): original %.3f ms, hinted %.3f ms;1000000 requests\n",old,now);
        old=benchmark(false,false,true);now=benchmark(true,false,true);
        std::printf("SYNTHETIC uniforms with disjoint GPU writes (not FPS): original %.3f ms, hinted %.3f ms;1000000 requests\n",old,now);
    }
}
'''
# These functions live in separate production translation units without LTO.
# Retain those call boundaries in this single-file synthetic fixture as well.
code=code.replace('Upload dedup_upload(', '__attribute__((noinline)) Upload dedup_upload(')
code=code.replace('Upload read_upload(', '__attribute__((noinline)) Upload read_upload(')
args.emit.write_text(code,encoding='utf-8')
print('Emitted actual uniform preparation fixture: '+str(args.emit))
