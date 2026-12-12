#include "display_settings.h"
#include <cassert>
#include <thread>
#include <vector>
#include <iostream>
int main(){
    auto& state=nx::display::settings();
    assert(!state.fsr.load()&&state.sharpness.load()==20&&!state.panel_open.load());
    state.panel_open.store(true);state.fsr.store(true);
    assert(state.panel_open.load()&&state.fsr.load());
    for(int i=0;i<100;++i)state.adjust_sharpness(1);assert(state.sharpness.load()==200);
    for(int i=0;i<100;++i)state.adjust_sharpness(-1);assert(state.sharpness.load()==0);
    std::vector<std::thread> threads;
    for(int n=0;n<8;++n)threads.emplace_back([&,n]{for(int i=0;i<1000;++i){state.adjust_sharpness(n%2?1:-1);assert(state.sharpness.load()<=200);}});
    for(auto& t:threads)t.join();
    state.panel_open.store(false);state.fsr.store(false);
    assert(!state.panel_open.load()&&!state.fsr.load());
    std::cout<<"PASS session display state, live toggles, sharpening bounds and concurrent access\n";
}
