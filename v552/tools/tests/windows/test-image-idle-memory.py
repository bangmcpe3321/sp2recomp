"""Compile production idle-cache and paging cleanup with strict fake allocations."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
folder = root / 'runtime/src/nvn'
source = (folder / 'nvn_image_paging.cpp').read_text()


def method(signature):
    start = source.index(signature)
    brace = source.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


code = r'''
#include <cassert>
#include <cstdint>
#include <map>
#include <vector>
using VkDeviceMemory=uint64_t;
using VkResult=int;
constexpr int VK_SUCCESS=0, VK_ERROR_DEVICE_LOST=-4;
struct VkMemoryAllocateInfo { const void* pNext=nullptr;uint64_t allocationSize;uint32_t memoryTypeIndex; };
namespace nx::nvn {int vk_device(){return 1;}}
namespace nx::vk {
std::map<uint64_t,uint64_t> live;
uint64_t serial=0;
int p_vkAllocateMemory(int,const VkMemoryAllocateInfo* info,void*,uint64_t* out){
 *out=++serial;live[*out]=info->allocationSize;return 0;
}
void p_vkFreeMemory(int,uint64_t memory,void*){assert(live.erase(memory)==1);}
}
''' + '#include "' + str(folder / 'image_memory_cache.h') + '"\n' + r'''
int unmapped=0,destroyed=0;
void p_vkUnmapMemory(uint64_t,uint64_t){++unmapped;}
void p_vkDestroyBuffer(uint64_t,uint64_t,void*){++destroyed;}
void p_vkFreeMemory(uint64_t,uint64_t,void*){++destroyed;}
void p_vkDestroyFence(uint64_t,uint64_t,void*){++destroyed;}
void p_vkDestroyCommandPool(uint64_t,uint64_t,void*){++destroyed;}
struct PagingContext {
 uint64_t device=0,pool=0,command=0,fence=0,buffer=0,memory=0;
 uint8_t* mapped=nullptr;uint64_t capacity=0,last_use_ns=0;
''' + method('void clear()') + '\n' + method('uint64_t clear_if_idle(') + r'''
};
int main(){
 using namespace nx::nvn;
 constexpr uint64_t mb=1ull<<20;
 ImageMemoryCache cache(128*mb,128);
 cache.trim_idle(100,1000);
 VkMemoryAllocateInfo ai{nullptr,64*mb,2};uint64_t live=0,a=0,b=0;
 assert(cache.allocate(ai,&live)==0); // this allocation remains active throughout trimming
 assert(cache.allocate(ai,&a)==0);assert(cache.allocate(ai,&b)==0);
 cache.retire(a);cache.retire(b);assert(cache.cached_bytes()==128*mb);
 assert(cache.trim_idle(1099,1000)==0);
 assert(cache.trim_idle(99,1000)==0); // clock rollback must not underflow
 assert(cache.trim_idle(1100,1000)==64*mb); // one indivisible allocation exceeds soft slice
 assert(cache.trim_idle(1100,1000)==64*mb);
 assert(cache.cached_bytes()==0&&nx::vk::live.count(live));
 cache.retire(live);cache.drain();assert(nx::vk::live.empty());
 ImageMemoryCache reuse(128*mb,128);reuse.trim_idle(0,1000);
 assert(reuse.allocate(ai,&a)==0);reuse.retire(a);
 reuse.trim_idle(500,1000);assert(reuse.allocate(ai,&b)==0&&b==a);
 reuse.trim_idle(2000,1000);assert(nx::vk::live.count(b));
 reuse.retire(b);assert(reuse.trim_idle(2999,1000)==0);
 assert(reuse.trim_idle(3000,1000)==64*mb);
 PagingContext ctx;ctx.device=ctx.pool=ctx.fence=ctx.buffer=ctx.memory=1;
 ctx.mapped=reinterpret_cast<uint8_t*>(1);ctx.capacity=64*mb;ctx.last_use_ns=100;
 assert(ctx.clear_if_idle(99)==0&&destroyed==0);
 assert(ctx.clear_if_idle(10'000'000'099ull)==0&&destroyed==0);
 assert(ctx.clear_if_idle(10'000'000'100ull)==64*mb);
 assert(unmapped==1&&destroyed==4&&ctx.capacity==0);
 assert(ctx.clear_if_idle(20'000'000'100ull)==0&&destroyed==4);
}
'''
with tempfile.TemporaryDirectory(prefix='sp2-image-idle-') as directory:
    path = Path(directory)
    (path / 'test.cpp').write_text(code)
    subprocess.run(['g++', '-std=c++20', '-fsanitize=address,undefined', '-g',
                    str(path / 'test.cpp'), '-o', str(path / 'test')], check=True)
    subprocess.run([str(path / 'test')], check=True)
print('PASS: 128 MiB idle cache reclaimed, active/recent allocations retained; 64 MiB paging scratch freed once; ASan/UBSan clean')
