#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
namespace nx::nvn {
// Verified camera ABI: view rows 0..2, inverse-view rows 11..13.
// Callers must separately prove their shaders' camera binding and accessed-row
// contract. Unrecognized additional camera matrices cannot be left stale.
inline bool reflection_planar_camera_uniform(std::span<const float> source,std::span<float> destination,float height){
    if(source.size()<56||source.size()>4096||destination.size()!=source.size()||!std::isfinite(height))return false;
    float view[3][4]{},inverse[3][4]{};
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<4;++j){view[i][j]=source[i*4+j];inverse[i][j]=source[(11+i)*4+j];if(!std::isfinite(view[i][j])||!std::isfinite(inverse[i][j]))return false;}
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){float dot=0;for(unsigned k=0;k<3;++k)dot+=view[i][k]*view[j][k];
        if(std::abs(dot-float(i==j))>1e-4f||std::abs(inverse[i][j]-view[j][i])>1e-4f)return false;}
    for(unsigned i=0;i<3;++i){double eye=0;for(unsigned j=0;j<3;++j)eye-=double(view[j][i])*view[j][3];
        if(std::abs(eye-inverse[i][3])>.001+1e-5*std::max(1.,std::abs(eye)))return false;}
    float eye[3]={inverse[0][3],2*height-inverse[1][3],inverse[2][3]};
    float reflected[3][4]{},reflected_inverse[3][4]{};
    for(unsigned i=0;i<3;++i){if(!std::isfinite(eye[i]))return false;for(unsigned j=0;j<3;++j)reflected[i][j]=view[i][j]*(j==1?-1.f:1.f);
        reflected[i][3]=-(reflected[i][0]*eye[0]+reflected[i][1]*eye[1]+reflected[i][2]*eye[2]);if(!std::isfinite(reflected[i][3]))return false;}
    for(unsigned i=0;i<3;++i){for(unsigned j=0;j<3;++j)reflected_inverse[i][j]=reflected[j][i];reflected_inverse[i][3]=eye[i];}
    // Compute all values before touching output, including the in-place case.
    std::memmove(destination.data(),source.data(),source.size_bytes());
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<4;++j){destination[i*4+j]=reflected[i][j];destination[(11+i)*4+j]=reflected_inverse[i][j];}
    return true;
}
}
