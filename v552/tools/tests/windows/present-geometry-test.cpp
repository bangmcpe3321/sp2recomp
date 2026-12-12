#include "present_geometry.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
void env(const char* name,const char* value){
#ifdef _WIN32
    _putenv_s(name,value?value:"");
#else
    if(value)setenv(name,value,1);else unsetenv(name);
#endif
}
int main(){
    using namespace nx::nvn;
    auto b=fit_present(1920,1080,16.0/9);assert(b.x==0&&b.y==0&&b.width==1920&&b.height==1080);
    b=fit_present(2560,1080,16.0/9);assert(b.x==320&&b.y==0&&b.width==1920&&b.height==1080);
    b=fit_present(1280,1024,16.0/9);assert(b.x==0&&b.y==152&&b.width==1280&&b.height==720);
    b=fit_present(1920,1080,43.0/18);assert(b.width==1920&&b.height==804&&b.y==138);
    assert(fit_present(0,0,16.0/9).width==0);
    for(unsigned w=1;w<2200;w+=17)for(unsigned h=1;h<1300;h+=19){
        b=fit_present(w,h,16.0/9);assert(b.width&&b.height&&b.x+b.width<=w&&b.y+b.height<=h);
    }
    env("NX_PRESENT_ASPECT","16:9");assert(presentation_aspect(2580,1080)==16.0/9);
    env("NX_PRESENT_ASPECT",nullptr);assert(presentation_aspect(1280,720)==16.0/9);
    std::cout<<"PASS aspect fit, bars, non-square render correction and bounds\n";
}
