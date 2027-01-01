#include "nvn/reflection_material_compute.h"
#include <cstdio>
#include <cstring>
#include <fstream>
using namespace nx::nvn;
int main(int argc,char** argv)try{
    if(argc!=4)return 2;
    std::ifstream input(argv[1],std::ios::binary|std::ios::ate);auto size=input.tellg();
    if(size<20||size>1048576||size%4)return 2;
    std::vector<uint32_t> words(size_t(size)/4);input.seekg(0);input.read(reinterpret_cast<char*>(words.data()),size);if(!input)return 2;
    const std::string mode=argv[3];if(mode!="quads"&&mode!="lod0"&&mode!="quads-masked"&&mode!="lod0-masked")return 2;
    auto result=reflection_material_compute(words,mode.starts_with("quads")?ReflectionMaterialFilter::DerivativeQuads:ReflectionMaterialFilter::LodZeroDiagnostic,mode.ends_with("-masked"));
    if(!result.supported){std::fprintf(stderr,"UNSUPPORTED: %s\n",result.reason.c_str());return 3;}
    std::ofstream output(argv[2],std::ios::binary);output.write(reinterpret_cast<const char*>(result.words.data()),result.words.size()*4);output.close();if(!output)return 1;
    std::printf("{\"supported\":true,\"requires_derivative_quads\":%s,\"input_validity_mask\":%s,\"abi_version\":%u,\"lod_zero_replacements\":%u,\"inputs\":[",result.requires_derivative_quads?"true":"false",result.input_validity_mask?"true":"false",result.input_validity_mask?result.masked_abi_version:result.abi_version,result.lod_zero_replacements);
    for(size_t n=0;n<result.inputs.size();++n){auto& i=result.inputs[n];if(n)std::printf(",");std::printf("{\"location\":%u,\"variable\":%u,\"fragcoord\":%s}",i.location,i.variable,i.fragcoord?"true":"false");}
    std::puts("]}");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
