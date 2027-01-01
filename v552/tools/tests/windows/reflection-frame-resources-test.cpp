#include "nvn/reflection_frame_resources.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace nx::nvn;
static unsigned checks=0;static void require(bool value){++checks;if(!value)std::abort();}
int main(){
    ReflectionFrameResources frame;unsigned destroyed=0;
    auto make=[&](){return std::shared_ptr<void>(new unsigned(7),[&](void* p){++destroyed;delete static_cast<unsigned*>(p);});};
    auto image=make();std::weak_ptr<void> weak=image;
    require(!frame.retain(1,4096,image));require(!frame.seal(1));require(frame.begin(7,0));
    require(!frame.retain(0,1,image));require(!frame.retain(1,0,image));require(!frame.retain(1,1,{}));
    require(frame.retain(1,4096,image));require(frame.retain(1,4096,image));require(frame.count()==1&&frame.bytes()==4096);
    require(!frame.retain(1,4097,image));auto other=make();require(!frame.retain(1,4096,other));
    // Same pointer with a different control block is not native ownership proof.
    auto impostor=std::shared_ptr<void>(image.get(),[](void*){});require(!frame.retain(1,4096,impostor));impostor.reset();other.reset();
    require(frame.seal(3));require(frame.begin(7,0));require(!frame.begin(8,2));require(!frame.retire(2));require(!frame.seal(2));
    image.reset();require(!weak.expired());require(frame.seal(4));require(!frame.retire(3));require(!weak.expired());
    require(frame.begin(8,4));require(weak.expired()&&destroyed==2);require(frame.count()==0&&frame.bytes()==0);
    auto large=make();require(frame.retain(2,ReflectionFrameResources::byte_limit,large));require(!frame.retain(3,1,large));
    require(frame.retire(4));require(frame.begin(9,4));
    for(unsigned n=0;n<ReflectionFrameResources::resource_limit;++n)require(frame.retain(n+1,1,large));
    require(!frame.retain(1000,1,large));require(frame.bytes()==ReflectionFrameResources::resource_limit);require(frame.seal(5));require(!frame.retire(4));require(frame.retire(5));
    // Repeated stage changes release every resource, never keep stale scenes.
    for(unsigned n=0;n<1000;++n){auto owner=make();std::weak_ptr<void> old=owner;require(frame.begin(n+10,n+5));require(frame.retain(n+1,2048,owner));require(frame.seal(n+6));owner.reset();require(!old.expired());require(!frame.retire(n+5));require(frame.retire(n+6));require(old.expired()&&frame.bytes()==0);}
    large.reset();require(destroyed==1003);require(!frame.begin(UINT64_MAX,UINT64_MAX));
    std::printf("PASS: %u native ownership, alias, 64 MiB/128 resource bounds, in-flight fence and stage-retirement checks\n",checks);
}
