#include "sp2_display_mode.h"
#include <cassert>
int main(int argc,char**argv){
    assert(!nx::sp2::handheld_setting(nullptr));assert(!nx::sp2::handheld_setting(""));
    assert(!nx::sp2::handheld_setting("0"));assert(!nx::sp2::handheld_setting("true"));assert(!nx::sp2::handheld_setting("10"));
    assert(nx::sp2::handheld_setting("1"));
    auto docked=nx::sp2::native_display_size(false),handheld=nx::sp2::native_display_size(true);
    assert(docked.first==1920&&docked.second==1080);assert(handheld.first==1280&&handheld.second==720);
    assert(docked.first*handheld.second==handheld.first*docked.second);
    if(argc==2)assert(nx::sp2::handheld_display_mode()==(argv[1][0]=='1'));
}
