// v5.5.2 LAN audio input. Produces paced silence without opening a microphone.
#include "lan.h"
#ifdef _WIN32
#include <nx/runtime.h>
#include "kernel.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <algorithm>

namespace nx::lan {
namespace {
constexpr uint32_t failed=(1u<<9)|153u;
bool range(uint64_t p,uint64_t n,unsigned perm){
    if(!n)return true;
    if(!p||p>UINT64_MAX-n)return false;
    while(n){
        auto r=vm_query(p);
        if((r.perm&perm)!=perm||p<r.addr||p-r.addr>=r.size)return false;
        auto part=std::min(n,r.size-(p-r.addr));p+=part;n-=part;
    }
    return true;
}
template<class T> bool read(uint64_t p,T& v){if(!range(p,sizeof v,1))return false;std::memcpy(&v,reinterpret_cast<void*>(p),sizeof v);return true;}
struct Packet {uint64_t tag,data,size;};
struct Input {
    uint32_t rate=48000,channels=2;
    bool started=false;
    std::shared_ptr<EventState> event=std::make_shared<EventState>();
    std::deque<Packet> pending;
    std::deque<uint64_t> released;
    std::chrono::steady_clock::time_point due{};
};
struct Inputs {
    std::mutex mutex;
    std::condition_variable cv;
    std::map<uint64_t,Input> open;
    std::jthread worker;
    Inputs():worker([this](std::stop_token stop){
        using namespace std::chrono;
        std::unique_lock lock(mutex);
        while(!stop.stop_requested()){
            cv.wait_for(lock,milliseconds(2));
            for(auto& [handle,in]:open){
                if(!in.started||in.pending.empty())continue;
                auto& packet=in.pending.front();
                if(in.due==steady_clock::time_point{})
                    in.due=steady_clock::now()+nanoseconds(packet.size*1000000000ull/(in.rate*in.channels*2));
                if(steady_clock::now()<in.due)continue;
                if(!range(packet.data,packet.size,2)){
                    in.started=false;
                    log("lan audio input: queued buffer became inaccessible; stopped");
                    continue;
                }
                std::memset(reinterpret_cast<void*>(packet.data),0,packet.size);
                in.released.push_back(packet.tag);in.pending.pop_front();
                in.due={};in.event->signaled=true;notify_all();
            }
        }
    }){}
    ~Inputs(){worker.request_stop();cv.notify_all();worker.join();}
};
Inputs& inputs(){static Inputs s;return s;}
void init(CPU& c){
    if(!range(c.x[0],8,2)){c.x[0]=failed;return;}
    st<uint32_t>(c.x[0],0);st<uint32_t>(c.x[0]+4,0xbabe0000);
}
void open(CPU& c){
    // SDK getters at 186118/186120/186128 read rate, channels, format at +0/+4/+8.
    uint32_t rate;uint16_t channels;
    const uint64_t object=c.x[0],event=c.x[1],param=c.x[3];
    if(!range(object,12,2)||!range(event,32,3)||param>UINT64_MAX-4||
       !read(param,rate)||!read(param+4,channels)||
       (rate&&rate!=48000)||(channels&&channels!=1&&channels!=2)){c.x[0]=failed;return;}
    auto attach=find_symbol("_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE");
    if(!attach){c.x[0]=failed;return;}
    auto& all=inputs();std::unique_lock lock(all.mutex);
    if(all.open.contains(object)||all.open.size()>=4){c.x[0]=failed;return;}
    auto [it,inserted]=all.open.try_emplace(object);
    auto& in=it->second;in.rate=48000;in.channels=channels?channels:2;
    auto kernelEvent=std::make_shared<KEvent>();kernelEvent->state=in.event;
    uint32_t handle=handle_add(kernelEvent);
    st<uint32_t>(object,in.rate);st<uint32_t>(object+4,in.channels);st<uint32_t>(object+8,2); // PCM16
    uint64_t saved[8];std::copy_n(c.x,8,saved);
    c.x[0]=event;c.x[1]=handle;c.x[2]=1;c.x[3]=1;
    try{call(c,attach);}catch(...){handle_close(handle);all.open.erase(it);throw;}
    std::copy_n(saved,8,c.x);c.x[0]=0;
    log("lan audio input: paced silence opened rate=%u channels=%u PCM16; microphone unused",in.rate,in.channels);
}
void start(CPU& c){
    auto& all=inputs();std::lock_guard lock(all.mutex);auto it=all.open.find(c.x[0]);
    if(it==all.open.end()){c.x[0]=failed;return;}
    it->second.started=true;all.cv.notify_all();c.x[0]=0;
}
void stop(CPU& c){
    auto& all=inputs();std::lock_guard lock(all.mutex);auto it=all.open.find(c.x[0]);
    if(it==all.open.end()){c.x[0]=failed;return;}
    auto& in=it->second;in.started=false;in.due={};
    for(auto& p:in.pending)in.released.push_back(p.tag);
    in.pending.clear();in.event->signaled=!in.released.empty();
    if(in.event->signaled)notify_all();c.x[0]=0;
}
void close(CPU& c){
    auto& all=inputs();std::lock_guard lock(all.mutex);
    all.open.erase(c.x[0]);c.x[0]=0; // SystemEvent owns its readable handle.
}
void append(CPU& c){
    auto& all=inputs();std::lock_guard lock(all.mutex);auto it=all.open.find(c.x[0]);
    uint64_t data=0,capacity=0,size=0,tag=c.x[1];
    if(it==all.open.end()||tag>UINT64_MAX-32||!read(tag+8,data)||!read(tag+16,capacity)||!read(tag+24,size)||
       !size||size>capacity||size>(1u<<20)||size%(it->second.channels*2)||!range(data,size,2)||
       it->second.pending.size()+it->second.released.size()>=8){c.x[0]=failed;return;}
    auto& in=it->second;
    if(std::any_of(in.pending.begin(),in.pending.end(),[&](auto& p){return p.tag==tag;})||
       std::find(in.released.begin(),in.released.end(),tag)!=in.released.end()){c.x[0]=failed;return;}
    in.pending.push_back({tag,data,size});all.cv.notify_all();c.x[0]=0;
}
void released(CPU& c){
    auto& all=inputs();std::lock_guard lock(all.mutex);auto it=all.open.find(c.x[0]);
    if(it==all.open.end()||it->second.released.empty()){c.x[0]=0;return;}
    auto& in=it->second;c.x[0]=in.released.front();in.released.pop_front();
    in.event->signaled=!in.released.empty();
}
}
void install_silent_input(){
    HleRegistrar("_ZN2nn5audio26InitializeAudioInParameterEPNS0_16AudioInParameterE",init);
    HleRegistrar("_ZN2nn5audio11OpenAudioInEPNS0_7AudioInEPNS_2os11SystemEventEPKcRKNS0_16AudioInParameterE",open);
    HleRegistrar("_ZN2nn5audio12StartAudioInEPNS0_7AudioInE",start);
    HleRegistrar("_ZN2nn5audio11StopAudioInEPNS0_7AudioInE",stop);
    HleRegistrar("_ZN2nn5audio12CloseAudioInEPNS0_7AudioInE",close);
    HleRegistrar("_ZN2nn5audio19AppendAudioInBufferEPNS0_7AudioInEPNS0_13AudioInBufferE",append);
    HleRegistrar("_ZN2nn5audio24GetReleasedAudioInBufferEPNS0_7AudioInE",released);
}
}
#endif
