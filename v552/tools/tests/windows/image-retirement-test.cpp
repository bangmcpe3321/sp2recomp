// Production pool/cache code with strict fake native ownership.
#include <array>
#include <map>
#include <vector>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
using VkBuffer=uint64_t;using VkDeviceMemory=uint64_t;using VkResult=int;
constexpr int VK_SUCCESS=0,VK_ERROR_DEVICE_LOST=-4,VK_ERROR_FORMAT_NOT_SUPPORTED=-11,VK_ERROR_OUT_OF_HOST_MEMORY=-1;
constexpr uint64_t VK_NULL_HANDLE=0;
struct VkMemoryAllocateInfo {const void* pNext=nullptr;uint64_t allocationSize=0;uint32_t memoryTypeIndex=0;};
namespace nx::nvn {int vk_device(){return 1;}}
namespace nx::vk {
std::map<uint64_t,uint64_t> live;uint64_t serial=0;bool fail=false;
int p_vkAllocateMemory(int,const VkMemoryAllocateInfo* ai,void*,uint64_t* out){if(fail){fail=false;return -1;}*out=++serial;live[*out]=ai->allocationSize;return 0;}
void p_vkFreeMemory(int,uint64_t memory,void*){if(live.erase(memory)!=1)std::abort();}
}
#include "retired_staging_pool.h"
#include "image_caps_cache.h"
#include "image_memory_cache.h"
static void check(bool value){if(!value)std::abort();}
int main(){using namespace nx::nvn;
    std::map<uint64_t,bool> staging;uint64_t sequence=0;uint8_t mapped=0;
    auto make=[&](uint64_t size,uint64_t serial){uint64_t id=++sequence;staging[id]=true;return RetiredStagingBuffer{serial,size,size,0,id,id,&mapped};};
    auto destroy=[&](auto r){check(staging.erase(r.buffer)==1);};
    RetiredStagingPool pool(16);
    auto a=make(8,5);check(!pool.retire(a,4,100,destroy));check(!pool.take(8));check(pool.retire(a,5,100,destroy));
    auto b=pool.take(7);check(b&&b->buffer==a.buffer&&pool.count()==0);check(!pool.take(8));
    b->serial=6;check(!pool.retire(*b,5,101,destroy));check(pool.retire(*b,6,101,destroy));
    check(!pool.take(3)); // no >2x oversized buffers
    auto c=make(7,6);check(pool.retire(c,6,102,destroy));b=pool.take(7);check(b&&b->buffer==c.buffer);destroy(*b);
    auto large=make(17,6);check(!pool.retire(large,6,102,destroy));destroy(large);
    c=make(16,6);check(pool.retire(c,6,103,destroy));check(!staging.count(a.buffer)&&pool.bytes()==16);
    pool.trim(100,10,destroy);check(pool.count()==1);pool.trim(112,10,destroy);check(pool.count()==1);
    pool.trim(113,10,destroy);check(pool.count()==0&&staging.empty());
    for(unsigned i=0;i<100;++i){c=make(1,9);check(pool.retire(c,9,i,destroy));check(pool.bytes()<=16&&pool.count()<=16);}
    pool.drain(destroy);check(staging.empty());
    RetiredStagingPool count_limit(1000);
    for(unsigned i=0;i<40;++i){c=make(1,10);check(count_limit.retire(c,10,i,destroy));check(count_limit.count()<=16);}
    check(count_limit.count()==16&&count_limit.bytes()==16);count_limit.drain(destroy);check(staging.empty());
    ImageCapsCache<int,1> caps;ImageCapsCache<int,1>::Key key{1,2,3,4,5,6};int calls=0,out=0;
    auto query=[&](int* p){++calls;*p=123;return 0;};
    check(caps.get(key,&out,query)==0&&out==123);check(caps.get(key,&out,query)==0&&calls==1);
    for(unsigned field=0;field<6;++field){auto changed=key;++changed[field];check(caps.get(changed,&out,query)==0);check(caps.get(key,&out,query)==0);}check(calls==13);
    auto bad=key;bad[0]=99;auto transient=[&](int*){++calls;return -1;};
    caps.get(bad,&out,transient);caps.get(bad,&out,transient);check(calls==15);
    auto unsupported=[&](int*){++calls;return VK_ERROR_FORMAT_NOT_SUPPORTED;};
    caps.get(bad,&out,unsupported);check(caps.get(bad,&out,unsupported)==VK_ERROR_FORMAT_NOT_SUPPORTED&&calls==16);
    ImageMemoryCache memory(1000,8,true);VkMemoryAllocateInfo ai{nullptr,120,2};uint64_t first=0,second=0;
    check(memory.allocate(ai,&first)==0);memory.retire(first);ai.allocationSize=100;
    check(memory.allocate(ai,&second)==0&&first==second);check(memory.allocation_bytes(second,0)==120&&memory.near_hits==1);
    memory.retire(second);ai.memoryTypeIndex=3;check(memory.allocate(ai,&second)==0&&second!=first);memory.retire(second);
    ai={nullptr,80,2};check(memory.allocate(ai,&second)==0&&second!=first);memory.retire(second); // 120 is >25% too big
    ai={reinterpret_cast<void*>(1),100,2};check(memory.allocate(ai,&second)==0&&second!=first);memory.retire(second); // dedicated bypass
    memory.drain();check(nx::vk::live.empty());
    ImageMemoryCache exact(1000,8);ai={nullptr,120,2};check(exact.allocate(ai,&first)==0);exact.retire(first);ai.allocationSize=100;
    check(exact.allocate(ai,&second)==0&&second!=first);exact.retire(second);exact.drain();check(nx::vk::live.empty());
    ImageMemoryCache retry(1000,8,true);ai={nullptr,120,2};check(retry.allocate(ai,&first)==0);retry.retire(first);
    ai.memoryTypeIndex=3;nx::vk::fail=true;check(retry.allocate(ai,&second)==0);check(!nx::vk::live.count(first));retry.retire(second);retry.drain();

    for (bool on: {false,true}) {
        ImageMemoryCache burst(8192,8,true,on?64:8,true);
        VkMemoryAllocateInfo info{nullptr,64,2};
        uint64_t guard,foreign,large,fresh;
        check(burst.allocate(info,&guard)==0);
        uint64_t owners[80];
        for(auto& id:owners)check(!burst.allocate(info,&id));
        for(auto id:owners)burst.retire(id,true);
        check(burst.cached_count()==(on?64:8)&&burst.cached_bytes()==64*burst.cached_count());
        check(burst.trim_idle(100,1000)==(on?128:0));
        check(burst.cached_count()==(on?62:8));
        const auto old=burst.cached_count();
        info.memoryTypeIndex=7;
        check(!burst.allocate(info,&foreign)&&foreign>owners[79]);
        burst.retire(foreign);
        check(burst.cached_count()==old);
        info.memoryTypeIndex=2;
        check(!burst.allocate(info,&fresh)&&fresh!=guard&&fresh!=foreign&&fresh<=owners[79]);
        check(burst.allocation_bytes(fresh,0)==64);
        burst.retire(fresh,true);
        info.allocationSize=8000;
        check(!burst.allocate(info,&large));
        burst.retire(large,true);
        check(burst.cached_bytes()<=8192);
        if(on)check(!nx::vk::live.count(large)&&burst.cached_count()==old);
        size_t ticks=0;
        while(burst.cached_count()>8){
            auto n=burst.cached_count();burst.trim_idle(++ticks+100,1000);
            check(ticks<=32&&burst.cached_count()==n-2);
        }
        check(nx::vk::live.count(guard)&&burst.cached_count()<=8);
        check(!burst.trim_idle(50,1000));
        burst.drain();
        check(nx::vk::live.size()==1&&nx::vk::live.count(guard));
        burst.discard(guard);check(nx::vk::live.empty());
    }
    // A full cache with different sizes must shed exactly one larger idle
    // block. Allocations in use must remain valid across this replacement.
    for(bool priority:{false,true}){
        ImageMemoryCache sized(1024,2,true,8,priority);
        uint64_t ids[6]{};
        const uint64_t lens[]={256,128,512,128,64,768};
        for(int i=0;i<6;i++){
            ai={nullptr,lens[i],1};check(sized.allocate(ai,&ids[i])==0);
        }
        for(int i=0;i<5;i++)sized.retire(ids[i],true);
        check(sized.cached_count()==4&&sized.cached_bytes()==(priority?576:1024));
        check(nx::vk::live.count(ids[2])==!priority&&nx::vk::live.count(ids[4])==priority);
        check(nx::vk::live.count(ids[5])==1);
        sized.retire(ids[5],true);
        check(!nx::vk::live.count(ids[5])&&sized.cached_count()==4);
        check(sized.trim_idle(1,1000)==384);
        sized.drain();check(nx::vk::live.empty());
    }
    // Byte pressure before slot pressure. Simulated failed allocation must immediately
    // drain even the burst entries, without touching the live allocation.
    ImageMemoryCache pressure(1024,4,true,100,true);
    uint64_t entries[64],liveGuard;
    ai={nullptr,32,3};check(!pressure.allocate(ai,&liveGuard));
    for(auto& x:entries)check(!pressure.allocate(ai,&x));
    for(auto x:entries){pressure.retire(x,true);check(pressure.cached_bytes()<=1024);}
    check(pressure.cached_count()==32);
    ai.memoryTypeIndex=4;nx::vk::fail=true;
    check(!pressure.allocate(ai,&first));
    check(!pressure.cached_count()&&!pressure.cached_bytes()&&nx::vk::live.size()==2);
    pressure.discard(liveGuard);pressure.discard(first);
    ImageMemoryCache off(0,0,true,1024);
    check(!off.allocate(ai,&first));off.retire(first,true);
    check(!off.cached_count()&&nx::vk::live.empty());
    // Repeated changes in sizes, memory types, dedicated allocations and expiry.
    ImageMemoryCache churn(131072,16,true,128,true);
    uint32_t seed=84;
    auto rand32=[&](){return seed=seed*1664525+1013904223;};
    for(unsigned epoch=0;epoch<256;++epoch){
        churn.trim_idle(epoch,7);
        std::map<uint64_t,uint64_t> inuse;
        for(unsigned j=0;j<160;++j){
            const auto len=(rand32()%1024)+1;
            ai={j%37==0?reinterpret_cast<void*>(1):nullptr,len,(rand32()>>16)%5};
            uint64_t id=0;
            check(!churn.allocate(ai,&id)&&inuse.emplace(id,len).second);
            check(nx::vk::live.at(id)>=len&&nx::vk::live.at(id)<=len+len/4);
        }
        for(auto [id,len]:inuse){
            if(id%17==0)churn.discard(id);
            else churn.retire(id,epoch%3!=0);
            check(churn.cached_count()<=128&&churn.cached_bytes()<=131072);
        }
        check(nx::vk::live.size()==churn.cached_count());
        uint64_t sum=0;for(auto [id,len]:nx::vk::live)sum+=len;
        check(sum==churn.cached_bytes());
    }
    churn.drain();check(nx::vk::live.empty());
    std::puts("PASS burst cap, type exclusion, trim, pressure, retry, active and disabled paths, 40960 churn allocations");
    std::printf("PASS resource reuse: fence ownership, best-fit, byte/count caps, idle expiry, active exclusion, exact query keys/collisions/transient failures, memory types, 25%% slack, actual allocation bytes, dedicated bypass, failure drain; %zu staging pool bytes\n",sizeof pool);
}
