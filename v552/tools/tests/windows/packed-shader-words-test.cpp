// No GPU or game launch. argv[1] optionally lists local SPIR-V fixture files.
#define NX_PACKED_SHADER_TEST
#include "packed_shader_words.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <random>
#include <thread>
using nx::nvn::PackedShaderWords;
int main(int argc,char** argv){
    std::vector<uint32_t> original(16384,0x07230203),source=original;
    PackedShaderWords packed;
    assert(packed.pack(source)&&source.empty());
    assert(packed.resident_bytes()<packed.original_bytes()/2);
    std::vector<std::thread> threads;
    for(int n=0;n<8;++n)threads.emplace_back([&]{for(int i=0;i<50;++i){std::vector<uint32_t> out;assert(packed.restore(out)&&out==original);}});
    for(auto& t:threads)t.join();
    packed.corrupt_for_test();std::vector<uint32_t> out{123};
    assert(!packed.restore(out)&&out==std::vector<uint32_t>{123});
    PackedShaderWords small;source={1,2,3};assert(!small.pack(source)&&source.size()==3);
    std::mt19937 random(42);source.resize(16384);for(auto& w:source)w=random();original=source;
    PackedShaderWords noise;assert(!noise.pack(source)&&source==original);
    uint64_t raw=0,resident=0;unsigned files=0,compressed=0;
    if(argc>1){
        std::ifstream list(argv[1]);std::string path;
        while(std::getline(list,path)){
            if(!path.empty()&&path.back()=='\r')path.pop_back();
            std::ifstream file(path,std::ios::binary|std::ios::ate);assert(file);
            auto size=file.tellg();assert(size>0&&size%4==0);file.seekg(0);
            source.resize(size_t(size)/4);file.read(reinterpret_cast<char*>(source.data()),size);assert(file);
            original=source;PackedShaderWords item;raw+=source.size()*4;
            if(item.pack(source)){++compressed;assert(source.empty());assert(item.restore(out)&&out==original);resident+=item.resident_bytes();}
            else {assert(source==original);resident+=source.capacity()*4;}
            ++files;
        }
    }
    std::cout<<"PASS: round trips, 400 concurrent restores, corruption rejection, incompressible fallback; files="<<files<<" compressed="<<compressed<<" raw_bytes="<<raw<<" retained_bytes="<<resident<<"\n";
}
