"""Compare actual texture-slot routing with the pre-hint source; no Vulkan/gameplay."""
from pathlib import Path
import argparse
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('source',type=Path)
parser.add_argument('baseline',type=Path)
parser.add_argument('--emit',type=Path,required=True)
args=parser.parse_args()
def body(path):
    source=path.read_text(encoding='utf-8')
    return source[source.index('struct HandleSlot {'):source.index('// Host data every draw binds')]
prefix=r'''
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
struct SamplerInfo {uint64_t value=0;};
struct ViewInfo {uint64_t value=0;};
struct Texture {uint64_t value=0;};
using VkSampler=uint64_t;
constexpr int kStages=6;
enum class CpuReplayStage{HandleResolve};
struct CpuReplayScope{explicit CpuReplayScope(CpuReplayStage){}};
'''
fakes=r'''
struct State {uint64_t texture_pool=1,sampler_pool=2;} g_state;
uint64_t t_replay_mark=1,lookup_calls=0;
bool slow=false;
constexpr unsigned kSlowHandles=1;
bool draw_slow(unsigned){return slow;}
Texture objects[4096];
template<class T> T* get(uint64_t texture){return texture%7==0?nullptr:&objects[texture%4096];}
void lookup_handle(uint64_t handle,uint64_t& texture,SamplerInfo& sampler,ViewInfo* view,bool* has){
    ++lookup_calls;texture=(handle&0xfffff)+1;sampler.value=(handle>>20)^g_state.sampler_pool;
    view->value=(handle&0xfffff)^g_state.texture_pool;*has=(handle&3)!=0;
}
'''
code=prefix+'\nnamespace baseline {\n'+fakes+body(args.baseline)+'\n}\nnamespace actual {\n'+fakes+body(args.source)+'\n}\n'+r'''
unsigned checks=0;
void check(bool ok){++checks;assert(ok);}
void compare(uint64_t handle,unsigned stage=0,unsigned slot=0){
    auto* a=actual::handle_slot(handle,&actual::g_bound_handle_slots[stage][slot]);
    auto* b=baseline::handle_slot(handle);
    check(bool(a)==bool(b));
    if(a){
        check(a->handle==b->handle&&a->texture_pool==b->texture_pool&&a->sampler_pool==b->sampler_pool);
        check(a->texture==b->texture&&a->has_sampler==b->has_sampler&&a->sampler.value==b->sampler.value&&a->view.value==b->view.value);
        check(bool(a->object)==bool(b->object));
    }
    check(actual::lookup_calls==baseline::lookup_calls);
    check(actual::g_handle_used==baseline::g_handle_used);
    check(actual::g_handle_hits==baseline::g_handle_hits);
    check(actual::g_handle_misses==baseline::g_handle_misses);
    check(actual::g_handle_uncached==baseline::g_handle_uncached);
}
void reset(){actual::handles_reset();baseline::handles_reset();}
void mark(uint64_t m){actual::t_replay_mark=baseline::t_replay_mark=m;}
uint64_t random_state=0x8723543871ull;
uint64_t random_value(){random_state^=random_state<<13;random_state^=random_state>>7;random_state^=random_state<<17;return random_state;}
double benchmark(bool hints){
    reset();mark(1);actual::slow=baseline::slow=false;
    auto begin=std::chrono::steady_clock::now();
    uintptr_t checksum=0;
    for(unsigned i=0;i<2000000;++i){
        unsigned slot=i&7;uint64_t handle=slot*731+0x100000;
        uintptr_t value=hints?uintptr_t(actual::handle_slot(handle,&actual::g_bound_handle_slots[1][slot])):uintptr_t(baseline::handle_slot(handle));
        checksum^=value;
    }
    if(checksum==1)std::puts("impossible");
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
}
int main(){
    // Mutable sampler cache is tested with separate shadow handles; image-state
    // readiness remains outside this function and is never part of the hint.
    for(unsigned i=0;i<1000;++i)for(unsigned slot=0;slot<8;++slot)compare(slot*17+0x100000,1,slot);
    check(actual::g_handle_hint_hits>7000);
    compare(0xffffffff00000000ull|17);compare(17); // mask the same upper bits as before
    actual::g_state.texture_pool=baseline::g_state.texture_pool=7;compare(17);
    actual::g_state.sampler_pool=baseline::g_state.sampler_pool=9;compare(17);
    reset();compare(17);mark(2);compare(17);mark(0);compare(17);mark(2);
    actual::slow=baseline::slow=true;compare(17);actual::slow=baseline::slow=false;compare(17);
    // Fill the fixed table; a new uncached key must not reuse a stale hint.
    reset();for(unsigned i=0;i<2200;++i)compare(i*31+0x100000,2,i%32);
    check(actual::g_handle_used==actual::kHandleSlots*3/4);
    compare(999999,2,0);compare(0x100000,2,0);
    for(unsigned i=0;i<30000;++i){
        if(i%503==0)reset();if(i%701==0)mark(i+3);
        if(i%211==0)actual::g_state.texture_pool=baseline::g_state.texture_pool=random_value()%13;
        if(i%347==0)actual::g_state.sampler_pool=baseline::g_state.sampler_pool=random_value()%11;
        compare(random_value()%1600,random_value()%6,random_value()%32);
    }
    std::printf("PASS actual texture binding hints: %u equivalence checks, %zu bytes fixed\n",checks,sizeof(actual::g_bound_handle_slots));
    for(unsigned i=0;i<3;++i){
        double a=benchmark(false),b=benchmark(true);
        std::printf("SYNTHETIC repeated texture routing (not FPS): baseline %.3f ms, hinted %.3f ms, 2000000 requests\n",a,b);
    }
}
'''
args.emit.write_text(code,encoding='utf-8')
print('Emitted actual texture binding fixture: '+str(args.emit))
