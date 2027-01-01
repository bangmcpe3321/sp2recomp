#include "nvn/reflection_vertex_compute.h"
#include "nvn/reflection_vertex_feedback.h"
#include <cstdio>
#include <fstream>
#include <sstream>
using namespace nx::nvn;
int main(int argc,char** argv)try{
    if(argc!=3&&argc!=4&&argc!=5)return 2;if(argc==5&&std::string(argv[4])!="--feedback")return 2;std::ifstream f(argv[1],std::ios::binary|std::ios::ate);auto bytes=f.tellg();if(bytes<20||bytes>1048576||bytes%4)return 2;std::vector<uint32_t> data(size_t(bytes)/4);f.seekg(0);f.read(reinterpret_cast<char*>(data.data()),bytes);if(!f)return 2;
    std::vector<uint32_t> requested;if(argc>=4){std::istringstream list(argv[3]);std::string item;while(std::getline(list,item,',')){size_t used=0;auto n=std::stoull(item,&used);if(used!=item.size()||n>UINT32_MAX||requested.size()>=33)return 2;requested.push_back(uint32_t(n));}if(requested.empty())return 2;}
    auto result=argc==5?reflection_vertex_feedback(data,requested):reflection_vertex_compute(data,requested);if(!result.supported){std::fprintf(stderr,"UNSUPPORTED: %s\n",result.reason.c_str());return 3;}
    std::ofstream out(argv[2],std::ios::binary);out.write(reinterpret_cast<const char*>(result.words.data()),result.words.size()*4);out.close();if(!out)return 1;
    std::printf("{\"supported\":true,\"abi_version\":%u,\"inputs\":[",result.abi_version);for(size_t n=0;n<result.inputs.size();n++){if(n)std::printf(",");auto& i=result.inputs[n];std::printf("{\"location\":%u,\"variable\":%u}",i.location,i.variable);}std::printf("],\"outputs\":[");for(size_t n=0;n<result.outputs.size();n++){if(n)std::printf(",");auto& o=result.outputs[n];std::printf("{\"location\":%u,\"variable\":%u,\"member\":%u}",o.location,o.variable,o.member);}std::puts("]}");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
