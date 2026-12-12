// Session display controls shared by the window thread and GPU replay thread.
#pragma once
#include <atomic>
#include <cstdlib>
#include <algorithm>
#include <cmath>
namespace nx::display {
struct Settings {
    std::atomic<bool> fsr{false};
    std::atomic<unsigned> sharpness{20}; // hundredths of FSR stops, 0..200
    std::atomic<bool> panel_open{false};
    Settings(){
        const char* enabled=std::getenv("NX_FSR");fsr.store(enabled&&enabled[0]=='1');
        const char* sharp=std::getenv("NX_FSR_SHARP");
        const double value=sharp?std::atof(sharp):0.2;
        if(std::isfinite(value))sharpness.store(unsigned(std::clamp(value,0.0,2.0)*100));
    }
    void adjust_sharpness(int direction){
        unsigned old=sharpness.load();
        while(!sharpness.compare_exchange_weak(old,unsigned(std::clamp(int(old)+direction*10,0,200)))){}
    }
};
inline Settings& settings(){static Settings value;return value;}
} // namespace nx::display
