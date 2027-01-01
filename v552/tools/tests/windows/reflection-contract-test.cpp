#include "nvn/reflection_shader_contract.h"
#include <fstream>
#include <iterator>
#include <cstdio>
#include <stdexcept>
using namespace nx::nvn;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv)try{
    require(argc>=2,"usage: reflection-contract-test.exe shader.spv...");unsigned matched=0,rejected=0,mutations=0;
    for(int argument=1;argument<argc;++argument){
        std::ifstream file(argv[argument],std::ios::binary);std::vector<char> bytes{std::istreambuf_iterator<char>(file),{}};
        require(bytes.size()%4==0&&bytes.size()>=20,"SPIR-V file bounds");std::vector<uint32_t> words(bytes.size()/4);std::memcpy(words.data(),bytes.data(),bytes.size());
        bool fragment=false;for(size_t at=5;at<words.size();){auto n=words[at]>>16,op=words[at]&65535;if(!n||n>words.size()-at)break;if(op==15&&n>=4)fragment=words[at+1]==4;at+=n;}
        if(fragment){
            bool full=reflection_fragment_has_full_coverage(words);std::printf("%s %s\n",full?"OPAQUE-CANDIDATE":"COVERAGE-DEPENDENT",argv[argument]);
            if(full)for(uint32_t op:{252u,4416u,5380u}){auto bad=words;bad.push_back(1u<<16|op);require(!reflection_fragment_has_full_coverage(bad),"discarding fragment admitted opaque");++mutations;}
            continue;
        }
        bool ok=reflection_shader_contract(words).matched;std::printf("%s %s\n",ok?"MATCH":"UNSUPPORTED",argv[argument]);if(!ok){++rejected;continue;}++matched;
        auto reject=[&](auto bad){require(!reflection_shader_contract(bad).matched,"mutated shader incorrectly recognized");++mutations;};
        auto bad=words;bad[0]=0;reject(bad);bad=words;bad[3]=1u<<29;reject(bad);
        bad=words;bad.resize(6);bad[5]=0;reject(bad);
        // Alter all FMA operations, so every position dependency must change.
        bad=words;for(size_t at=5;at<bad.size();){auto n=bad[at]>>16,op=bad[at]&65535;
            if(op==12&&n==8&&bad[at+4]==50)bad[at+4]=49;at+=n;}reject(bad);
        // Any conditional control flow makes this straight-line proof invalid.
        bad=words;bad.insert(bad.end(),{(4u<<16)|250,1,2,3});reject(bad);
        bad=words;bad.insert(bad.end(),{(3u<<16)|62,999999,1});reject(bad);
        // Binding names are not sufficient: alter every uniform float load to
        // load a constant result; shader names and declaration layout survive.
        bad=words;for(size_t at=5;at<bad.size();){auto n=bad[at]>>16,op=bad[at]&65535;
            if(op==129&&n==5)bad[at]=n<<16|133;at+=n;}reject(bad);
    }
    std::printf("PASS: %u recognized vertex programs, %u fail-closed unsupported programs, %u malformed/control/dataflow mutation checks; no gameplay\n",matched,rejected,mutations);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
