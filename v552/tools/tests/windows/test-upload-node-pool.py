"""Compare actual upload-cache source against its pre-pool source; no Vulkan/gameplay.
Usage: python test-upload-node-pool.py NEW.cpp OLD.cpp [--emit fixture.cpp]
"""
from pathlib import Path
import argparse,subprocess,tempfile
parser=argparse.ArgumentParser();parser.add_argument('source');parser.add_argument('baseline');parser.add_argument('--emit');args=parser.parse_args()
def body(path):
    text=Path(path).read_text(encoding='utf-8');return text[text.index('namespace {'):text.index('// c[0], the NVN')]
prefix=r'''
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
using nx::nvn::UploadRangeFilter;
using nx::nvn::UploadNodeResource;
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
struct Upload {uint64_t buffer=7,offset=0;uint8_t* ptr=nullptr;};
enum class CpuReplayStage {UploadReuse};
struct CpuReplayScope {explicit CpuReplayScope(CpuReplayStage){}};
'''
allocator=r'''
std::vector<uint8_t> ring(8<<20);uint64_t cursor=0,allocations=0;
void dedup_reset();
Upload upload_alloc(uint64_t bytes,uint64_t align){
    uint64_t at=(cursor+align-1)&~(align-1);
    if(at+bytes>ring.size()){dedup_reset();at=0;}
    assert(at+bytes<=ring.size());cursor=at+bytes;++allocations;return {7,at,ring.data()+at};
}
'''
code=prefix+'\nnamespace baseline {\n'+allocator+body(args.baseline)+'\n}\nnamespace actual {\n'+allocator+body(args.source)+'\n}\n'+r'''
std::vector<uint8_t> source(1<<20);
uint64_t checked=0;
void compare(const uint8_t* p,uint64_t size,uint64_t padded,uint64_t align){
    auto a=actual::dedup_upload(p,size,padded,align),b=baseline::dedup_upload(p,size,padded,align);
    assert(a.offset==b.offset&&a.buffer==b.buffer&&a.offset%align==0);
    assert(!std::memcmp(a.ptr,b.ptr,padded));
    if(p&&size)assert(!std::memcmp(a.ptr,p,size));
    for(uint64_t n=p?size:0;n<padded;++n)assert(a.ptr[n]==0);
    assert(actual::g_copies.size()==baseline::g_copies.size());++checked;
    if(actual::g_copies.size()<=UploadNodeResource::slot_count)assert(actual::g_copy_nodes.live_slots()==actual::g_copies.size());
}
void reset(){actual::dedup_reset();baseline::dedup_reset();actual::cursor=baseline::cursor=0;}
uint64_t random_state=0x8729837248ull;
uint64_t random_value(){random_state^=random_state<<13;random_state^=random_state>>7;random_state^=random_state<<17;return random_state;}
double benchmark(bool pooled){
    const auto begin=std::chrono::steady_clock::now();
    for(unsigned frame=0;frame<160;++frame){
        if(pooled){actual::dedup_reset();actual::cursor=0;}else{baseline::dedup_reset();baseline::cursor=0;}
        for(unsigned i=0;i<6000;++i){const uint8_t* p=source.data()+(i%4096)*128;uint64_t size=64+(i%4)*16;
            auto u=pooled?actual::dedup_upload(p,size,128,256):baseline::dedup_upload(p,size,128,256);assert(u.ptr[0]==p[0]);}
    }
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
}
int main(int argc,char**){
    auto epoch=nx::nvn::g_descriptor_input_epoch;
    actual::dedup_reset();assert(nx::nvn::g_descriptor_input_epoch==epoch+1);
    epoch=nx::nvn::g_descriptor_input_epoch;
    actual::dedup_invalidate(nullptr,0);assert(nx::nvn::g_descriptor_input_epoch==epoch+1);
    for(size_t i=0;i<source.size();++i)source[i]=uint8_t(i*31+17);
    const bool off=std::getenv("NX_NO_DEDUP")!=nullptr;
    reset();compare(nullptr,0,256,256);compare(nullptr,0,64,16);
    // Byte-equivalent alignment, prefixes and required zero tails.
    for(uint64_t old_size=1;old_size<=31;++old_size)for(uint64_t old_tail:{0,3,9})
    for(uint64_t size=1;size<=old_size+3;++size)for(uint64_t tail:{0,2,7})for(uint64_t align:{16,256,1024}){
        reset();compare(source.data(),old_size,old_size+old_tail,16);compare(source.data(),size,size+tail,align);
    }
    reset();compare(source.data(),4096,4096,16);compare(source.data()+256,1024,1024,256);
    source[300]^=0x99;actual::dedup_invalidate(source.data()+300,1);baseline::dedup_invalidate(source.data()+300,1);compare(source.data()+256,1024,1024,256);
    // Front collisions still use the same ordered cache and source invalidation.
    const uint8_t* collision=nullptr;
    for(unsigned i=1;i<65536;++i)if(&actual::front_of(source.data()+i)==&actual::front_of(source.data())){collision=source.data()+i;break;}
    assert(collision);compare(collision,128,256,256);compare(source.data(),256,256,16);
    // Upload allocation can rotate/reset the cache in the middle of a miss.
    actual::cursor=actual::ring.size()-16;baseline::cursor=baseline::ring.size()-16;
    auto generation=actual::g_generation;compare(source.data()+50000,4096,4096,256);assert(actual::g_generation>generation);
    // Mixed inline writes, disjoint invalidations, variants and repeated submits.
    reset();
    for(unsigned i=0;i<30000;++i){
        size_t at=random_value()%65536;uint64_t size=random_value()%1024+1,padded=(size+15)&~15ull,align=(random_value()&1)?16:256;
        if(i%3==0){source[at]^=0x71;actual::dedup_invalidate(source.data()+at,1);baseline::dedup_invalidate(source.data()+at,1);}
        if(i%113==0)reset();compare(source.data()+at,size,padded,align);
    }
    assert(actual::g_saved==baseline::g_saved&&actual::g_copied==baseline::g_copied);
    reset();assert(actual::g_copies.empty()&&actual::g_copy_nodes.live_slots()==0);
    // Bounded node slots, overflow/large/aligned fallback, and immediate slot reuse.
    std::vector<void*> nodes;for(size_t i=0;i<UploadNodeResource::slot_count+5;++i)nodes.push_back(actual::g_copy_nodes.allocate(80,8));
    assert(actual::g_copy_nodes.live_slots()==UploadNodeResource::slot_count);
    void* released=nodes[10];actual::g_copy_nodes.deallocate(released,80,8);void* reused=actual::g_copy_nodes.allocate(80,8);assert(reused==released);
    for(void* node:nodes)actual::g_copy_nodes.deallocate(node,80,8);
    for(auto pair:std::array<std::pair<size_t,size_t>,3>{{{1024,16},{80,64},{0,16}}}){
        void* p=actual::g_copy_nodes.allocate(pair.first,pair.second);assert(reinterpret_cast<uintptr_t>(p)%pair.second==0);actual::g_copy_nodes.deallocate(p,pair.first,pair.second);
    }
    actual::g_copy_nodes.release();assert(actual::g_copy_nodes.live_slots()==0);
    std::printf("PASS upload node pool %s: %llu byte/offset/cache-equivalence checks, padding, invalidations, collisions, allocator reset and fuzz\n",off?"with reuse disabled":"with reuse enabled",(unsigned long long)checked);
    if(argc>1){
        std::array<double,3> old_times{},new_times{};
        for(unsigned i=0;i<3;++i){if(i&1){new_times[i]=benchmark(true);old_times[i]=benchmark(false);}else{old_times[i]=benchmark(false);new_times[i]=benchmark(true);}}
        std::sort(old_times.begin(),old_times.end());std::sort(new_times.begin(),new_times.end());
        std::printf("SYNTHETIC node-heavy cache microbenchmark (not FPS): baseline %.3f ms, pooled %.3f ms;960000 requests per pass\n",old_times[1],new_times[1]);
    }
}
'''
if args.emit:
    Path(args.emit).write_text(code,encoding='utf-8');print('Emitted actual-source fixture: '+args.emit)
else:
    with tempfile.TemporaryDirectory(prefix='sp2-upload-pool-') as tmp:
        root=Path(tmp);cpp=root/'test.cpp';cpp.write_text(code,encoding='utf-8');exe=root/'test'
        subprocess.run(['g++','-std=c++20','-O1','-g','-fsanitize=address,undefined','-I'+str(Path(args.source).resolve().parent),str(cpp),'-o',str(exe)],check=True)
        import os
        env=os.environ.copy();env.pop('NX_NO_DEDUP',None);subprocess.run([str(exe)],env=env,check=True)
        env['NX_NO_DEDUP']='1';subprocess.run([str(exe)],env=env,check=True)
