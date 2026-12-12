#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
namespace nx::nvn {
struct PresentBox {uint32_t x=0,y=0,width=0,height=0;};
inline double presentation_aspect(uint32_t source_width,uint32_t source_height){
    const char* value=std::getenv("NX_PRESENT_ASPECT");
    if(value&&!std::strcmp(value,"16:9"))return 16.0/9.0;
    if(value&&!std::strcmp(value,"43:18"))return 43.0/18.0;
    return source_height?double(source_width)/source_height:1.0;
}
inline PresentBox fit_present(uint32_t width,uint32_t height,double aspect){
    if(!width||!height||!(aspect>0))return {};
    uint32_t w=width,h=height;
    if(double(width)/height>aspect)w=std::max(1u,uint32_t(height*aspect+0.5));
    else h=std::max(1u,uint32_t(width/aspect+0.5));
    w=std::min(w,width);h=std::min(h,height);
    return {(width-w)/2,(height-h)/2,w,h};
}
} // namespace nx::nvn
