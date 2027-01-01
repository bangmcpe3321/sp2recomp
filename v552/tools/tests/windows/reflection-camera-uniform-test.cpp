#include "nvn/reflection_camera_uniform.h"
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>
using namespace nx::nvn;
static unsigned checks=0;
static void check(bool value){++checks;if(!value)std::abort();}
int main(int argc,char** argv){
    for(unsigned test=0;test<1024;++test){float angle=float(test)*.031f,c=std::cos(angle),s=std::sin(angle),cx=std::cos(angle*.37f),sx=std::sin(angle*.37f),cz=std::cos(angle*.13f),sz=std::sin(angle*.13f);float eye[3]={float(test)-500,20+float(test%71),300-float(test)};
        std::vector<float> source(584,.125f);float r[3][3]={{c*cz,cz*s*sx-sz*cx,cz*s*cx+sz*sx},{c*sz,sz*s*sx+cz*cx,sz*s*cx-cz*sx},{-s,c*sx,c*cx}};
        for(unsigned i=0;i<3;++i){for(unsigned j=0;j<3;++j){source[i*4+j]=r[i][j];source[(11+i)*4+j]=r[j][i];}source[i*4+3]=-(r[i][0]*eye[0]+r[i][1]*eye[1]+r[i][2]*eye[2]);source[(11+i)*4+3]=eye[i];}
        const float height=float(test%17)-8;std::vector<float> reflected(source.size(),999),twice(source.size());check(reflection_planar_camera_uniform(source,reflected,height));check(reflection_planar_camera_uniform(reflected,twice,height));
        for(size_t n=0;n<source.size();++n){if(n<12||(n>=44&&n<56))check(std::abs(twice[n]-source[n])<.0005f);else check(reflected[n]==source[n]&&twice[n]==source[n]);}
        check(reflected[47]==eye[0]&&reflected[51]==2*height-eye[1]&&reflected[55]==eye[2]);
        for(unsigned p=0;p<3;++p){float point[3]={float(p)*4-7,float(p)*8-15,float(p)*3+18};for(unsigned i=0;i<3;++i){float a=reflected[i*4]*point[0]+reflected[i*4+1]*point[1]+reflected[i*4+2]*point[2]+reflected[i*4+3];float b=r[i][0]*point[0]+r[i][1]*(2*height-point[1])+r[i][2]*point[2]+source[i*4+3];check(std::abs(a-b)<.0005f);}}
        auto inplace=source;check(reflection_planar_camera_uniform(inplace,inplace,height));check(inplace==reflected);
        for(unsigned mutation=0;mutation<5;++mutation){auto bad=source;std::vector<float> unchanged(source.size(),999),out=unchanged;
            if(mutation==0)bad[0]*=2;else if(mutation==1)bad[47]+=1;else if(mutation==2)bad[44]=99;else if(mutation==3)bad[3]=std::numeric_limits<float>::quiet_NaN();else bad[0]=std::numeric_limits<float>::infinity();
            check(!reflection_planar_camera_uniform(bad,out,height)&&out==unchanged);
        }
    }
    if(argc==4){std::ifstream f(argv[1],std::ios::binary|std::ios::ate);auto bytes=f.tellg();check(bytes>=224&&bytes<=16384&&bytes%4==0);std::vector<float> source(size_t(bytes)/4),out(source.size());f.seekg(0);f.read(reinterpret_cast<char*>(source.data()),bytes);check(bool(f));check(reflection_planar_camera_uniform(source,out,std::strtof(argv[3],nullptr)));std::ofstream result(argv[2],std::ios::binary);result.write(reinterpret_cast<const char*>(out.data()),out.size()*4);check(bool(result));}
    std::printf("PASS: %u planar camera inverse/mirror/involution, unchanged-field, alias and fail-closed checks\n",checks);
}
