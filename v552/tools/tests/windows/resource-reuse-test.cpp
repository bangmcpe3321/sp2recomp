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
    std::printf("PASS resource reuse: fence ownership, best-fit, byte/count caps, idle expiry, active exclusion, exact query keys/collisions/transient failures, memory types, 25%% slack, actual allocation bytes, dedicated bypass, failure drain; %zu staging pool bytes\n",sizeof pool);
}
