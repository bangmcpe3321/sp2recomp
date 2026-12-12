#include "present_semaphore_bank.h"
#include <set>
#include <iostream>
static void expect(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){try{
    PresentSemaphoreBank<unsigned> bank;unsigned next=1;std::set<unsigned> live;
    auto create=[&](unsigned& handle){handle=next++;live.insert(handle);return true;};
    auto destroy=[&](unsigned handle){expect(live.erase(handle)==1,"Semaphore destroyed twice");};
    expect(bank.reset(3,create,destroy),"Creation failed");
    auto first=bank.image(0),second=bank.image(1);
    expect(first!=second&&bank.image(0)==first,"Presentation semaphore followed frame order instead of image");
    for(auto image:{2u,1u,2u,0u,2u,0u})expect(bank.image(image)!=0,"Valid image has no semaphore");
    unsigned attempts=0;auto fail=[&](unsigned& handle){if(attempts++==1)return false;return create(handle);};
    expect(!bank.reset(4,fail,destroy)&&live.size()==3&&bank.image(0)==first,"Failed recreation changed live semaphores");
    expect(bank.reset(12,create,destroy)&&live.size()==12,"Large swapchain aliased semaphores");
    std::set<unsigned> selected;for(unsigned i=0;i<12;++i)selected.insert(bank.image(i));expect(selected.size()==12,"Image indices share a semaphore");
    bool rejected=false;try{bank.image(12);}catch(const std::out_of_range&){rejected=true;}expect(rejected,"Invalid image accepted");
    bank.clear(destroy);expect(live.empty()&&bank.size()==0,"Semaphore leak");
    std::cout<<"PASS presentation semaphores: acquired-image reuse, >8 images, recreation rollback and cleanup\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}
