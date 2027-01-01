#include "nvn/reflection_scene_boundary.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
using namespace nx::nvn;
static unsigned checks=0;static void require(bool value){++checks;if(!value)std::abort();}
int main(int argc,char** argv){
    ReflectionSceneBoundary boundary;ReflectionBoundaryImage hdr{1,122,1280,720},ldr{2,64,1280,720};uint64_t source=1;
    require(!boundary.consumer(ldr,{&source,1},false,false,true));require(boundary.producer(hdr,9,true));require(boundary.consumer(ldr,{&source,1},false,false,true));
    for(auto format:{97u,109u,122u}){auto float_target=ldr;float_target.format=format;require(!boundary.consumer(float_target,{&source,1},false,false,true));}
    for(auto format:{37u,43u,64u}){auto target=ldr;target.format=format;require(boundary.consumer(target,{&source,1},false,false,true));}
    for(unsigned mutation=0;mutation<10;mutation++){auto target=ldr;uint64_t image=source;bool depth=false,blend=false,viewport=true;
        if(mutation==0)target.identity=1;if(mutation==1)target.width=640;if(mutation==2)target.height=1;if(mutation==3)target.layers=2;if(mutation==4)target.levels=2;if(mutation==5)target.samples=4;if(mutation==6)image=3;if(mutation==7)depth=true;if(mutation==8)blend=true;if(mutation==9)viewport=false;
        require(!boundary.consumer(target,{&image,1},depth,blend,viewport));}
    require(!boundary.producer(hdr,0,true));require(!boundary.producer(hdr,9,false));require(!boundary.producer(hdr,8,true));
    require(!boundary.consumer(ldr,{&source,1},false,false,true));require(!boundary.producer(hdr,9,true));
    boundary.clear();require(boundary.producer(hdr,9,true));
    require(!boundary.producer(hdr,10,false));require(!boundary.consumer(ldr,{&source,1},false,false,true));
    boundary.clear();require(boundary.producer(hdr,9,true));
    auto second=hdr;second.identity=3;require(boundary.producer(second,10,true));uint64_t two[]={1,3};require(!boundary.consumer(ldr,two,false,false,true));
    for(unsigned n=4;n<=5;n++){auto extra=hdr;extra.identity=n;require(boundary.producer(extra,n,true));}auto excess=hdr;excess.identity=6;require(!boundary.producer(excess,6,true));
    require(!boundary.consumer(ldr,{&source,1},false,false,true));
    boundary.clear();require(!boundary.consumer(ldr,{&source,1},false,false,true));
    if(argc==2){std::ifstream f(argv[1],std::ios::binary);uint32_t count=0;f.read(reinterpret_cast<char*>(&count),4);require(bool(f)&&count<=2048);boundary.clear();unsigned found=0;
        for(unsigned n=0;n<count;n++){uint32_t fields[14]{};uint64_t identities[3]{};f.read(reinterpret_cast<char*>(fields),sizeof fields);f.read(reinterpret_cast<char*>(identities),sizeof identities);require(bool(f));std::vector<uint64_t> sampled(fields[13]);require(sampled.size()<=128);f.read(reinterpret_cast<char*>(sampled.data()),sampled.size()*8);require(bool(f));ReflectionBoundaryImage target{identities[0],fields[1],fields[2],fields[3],fields[4],fields[5],fields[6],fields[7]};
            auto* candidate=boundary.consumer(target,sampled,fields[8],fields[9],fields[10]);if(candidate){std::printf("BOUNDARY %u %llu\n",fields[0],(unsigned long long)candidate->color.identity);++found;}
            boundary.producer(target,identities[1],fields[11]);
        }
        require(f.peek()==EOF);std::printf("CAPTURE %u boundaries\n",found);
    }
    std::printf("PASS: %u HDR scene boundary, bloom/exposure exclusion, depth/blend, ambiguity and reset checks\n",checks);return 0;
}
