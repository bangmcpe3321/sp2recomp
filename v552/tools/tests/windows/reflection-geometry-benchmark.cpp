#include "nvn/reflection_geometry.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
using namespace nx::nvn;
static void require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
struct Draw {std::vector<RayQueryVertex> vertices;std::vector<uint32_t> indices;std::array<float,12> model;std::array<float,44> camera;uint32_t w,h;};
int main(int argc,char** argv)try{
    require(argc==3,"usage: benchmark private-input.bin iterations");const unsigned iterations=unsigned(std::strtoul(argv[2],nullptr,10));require(iterations&&iterations<=10000,"iteration bound");
    std::ifstream input(argv[1],std::ios::binary);char magic[8];uint32_t count=0;input.read(magic,8);input.read(reinterpret_cast<char*>(&count),4);
    require(std::memcmp(magic,"S2RTGEO1",8)==0&&count&&count<=2048,"input bounds");std::vector<Draw> draws(count);
    for(auto& d:draws){uint32_t sizes[4]{};input.read(reinterpret_cast<char*>(sizes),sizeof sizes);
        require(sizes[0]&&sizes[0]<=RayQueryReflections::max_triangles*3&&sizes[1]&&sizes[1]<=RayQueryReflections::max_triangles*3,"draw bounds");
        d.vertices.resize(sizes[0]);d.indices.resize(sizes[1]);d.w=sizes[2];d.h=sizes[3];
        input.read(reinterpret_cast<char*>(d.model.data()),sizeof d.model);input.read(reinterpret_cast<char*>(d.camera.data()),sizeof d.camera);
        input.read(reinterpret_cast<char*>(d.vertices.data()),d.vertices.size()*sizeof(RayQueryVertex));input.read(reinterpret_cast<char*>(d.indices.data()),d.indices.size()*4);require(bool(input),"input length");
    }
    require(input.peek()==EOF,"input trailing bytes");ReflectionGeometry scene;uint64_t checksum=0;
    auto frame=[&](){scene.clear();for(size_t i=0;i<draws.size();++i){const auto& d=draws[i];
#ifdef REFLECTION_OLD_BASELINE
        require(scene.append(d.vertices,d.indices,d.model,d.camera,d.w,d.h),"baseline draw failed");
#else
        require(scene.append(d.vertices,d.indices,d.model,d.camera,d.w,d.h,i+1),"candidate draw failed");
#endif
    }checksum+=scene.vertices.size()+scene.indices.size();};
    frame();frame();auto start=std::chrono::steady_clock::now();for(unsigned i=0;i<iterations;++i)frame();
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    std::printf("{\"iterations\":%u,\"draws\":%zu,\"milliseconds\":%.6f,\"ms_per_scene\":%.6f,\"checksum\":%llu",iterations,draws.size(),ms,ms/iterations,(unsigned long long)checksum);
#ifndef REFLECTION_OLD_BASELINE
    std::printf(",\"cache_hits\":%llu,\"cache_misses\":%llu,\"retained_bytes\":%zu",(unsigned long long)scene.cache.hits,(unsigned long long)scene.cache.misses,scene.cache.retained_bytes);
#endif
    std::puts("}");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
