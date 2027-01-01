// Private material-capture decoding through the production tiling/BC routines.
// No Vulkan instance/device, game launch or save writes.
#include "nvn/nvn_tiling.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <cstdio>
namespace nx::nvn {
void bc_decode(uint32_t,const uint8_t*,uint32_t,uint32_t,uint32_t,uint8_t*);
uint32_t bc_decoded_bytes(uint32_t);
const VkPhysicalDeviceFeatures& vk_features(){static VkPhysicalDeviceFeatures features{};return features;}
}
using namespace nx::nvn;
static void require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
int main(int argc,char** argv)try{
    require(argc==12,"usage: decoder input output format width height depth levels flags stride block-height target");
    auto integer=[&](unsigned n){size_t used=0;auto v=std::stoull(argv[n],&used);require(used==std::strlen(argv[n])&&v<=UINT32_MAX,"integer argument");return uint32_t(v);};
    uint32_t format=integer(3),w=integer(4),h=integer(5),depth=integer(6),levels=integer(7),flags=integer(8),stride=integer(9),bh=integer(10),target=integer(11);
    require(w&&h&&w<=4096&&h<=4096&&depth==1&&target==1&&levels&&levels<=16,"unsupported texture dimensions/target");
    require(!bh||(bh<=32&&!(bh&(bh-1))),"invalid block height");
    bool bc=format>=0x41&&format<=0x4e;
    bool rgba=format==0x25||format==0x37||format==0x38;
    require(bc||rgba||format==1||format==0x0d,"unsupported source format");
    uint32_t block_bytes=rgba?4:format==1?1:format==0x0d?2:
        (format==0x41||format==0x42||format==0x45||format==0x46||format==0x49||format==0x4a)?8:16;
    uint32_t components=bc?bc_decoded_bytes(format):block_bytes;
    std::ifstream input(argv[1],std::ios::binary|std::ios::ate);auto size=input.tellg();
    require(size>0&&uint64_t(size)<=2ull<<20,"stored texture size");input.seekg(0);std::vector<uint8_t> stored(static_cast<size_t>(size));input.read(reinterpret_cast<char*>(stored.data()),stored.size());require(bool(input),"stored texture read");
    std::vector<uint8_t> linear;uint64_t offset=0,base_bytes=uint64_t((w+(bc?3:0))/(bc?4:1))*((h+(bc?3:0))/(bc?4:1))*block_bytes;
    require(base_bytes<=64ull<<20&&uint64_t(w)*h*components<=64ull<<20,"decoded texture bounds");
    if(flags&0x40){
        require(!bc&&levels==1&&stride>=uint64_t(w)*block_bytes&&uint64_t(stride)*h<=stored.size(),"pitch-linear bounds");
        linear.resize(base_bytes);for(unsigned y=0;y<h;++y)std::memcpy(linear.data()+uint64_t(y)*w*block_bytes,stored.data()+uint64_t(y)*stride,uint64_t(w)*block_bytes);
    }else{
        auto layout=block_linear_layout(w,h,1,levels,bc?4:1,bc?4:1,block_bytes,bh);
        require(!layout.levels.empty()&&layout.tiled_size<=stored.size()&&layout.linear_size<=64ull<<20,"tiled mip/layout bounds");
        auto mips=deswizzle_texture(stored.data(),stored.size(),w,h,1,levels,bc?4:1,bc?4:1,block_bytes,linear,bh);
        require(!mips.empty(),"production deswizzle rejected source");offset=mips[0].offset;
    }
    require(offset<=linear.size()&&base_bytes<=linear.size()-offset,"base level bounds");
    std::vector<uint8_t> decoded(size_t(w)*h*components);
    if(bc)bc_decode(format,linear.data()+offset,w,h,1,decoded.data());else std::memcpy(decoded.data(),linear.data()+offset,decoded.size());
    std::ofstream output(argv[2],std::ios::binary);output.write("S2TEX001",8);uint32_t header[]={w,h,components,format};output.write(reinterpret_cast<const char*>(header),sizeof header);output.write(reinterpret_cast<const char*>(decoded.data()),decoded.size());require(bool(output),"decoded texture save");
    std::printf("PASS: %ux%u NVN %#x -> %u channels, %zu decoded base-level bytes; source mip/layout bounds checked\n",w,h,format,components,decoded.size());return 0;
}catch(const std::exception& e){std::fprintf(stderr,"UNSUPPORTED: %s\n",e.what());return 1;}
