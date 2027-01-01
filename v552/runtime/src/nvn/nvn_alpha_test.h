#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace nx::nvn {
inline bool alpha_test_on(){
    static const bool on=[] {auto p=std::getenv("NX_ALPHA_TEST");return p&&std::strcmp(p,"1")==0;}();
    return on;
}
inline uint32_t alpha_function(uint32_t value){return alpha_test_on()&&value>=1&&value<=7?value:8;}
namespace replay {extern float g_alpha_ref;}
inline uint32_t alpha_reference_bits(){
    uint32_t bits=0;if(alpha_test_on())std::memcpy(&bits,&replay::g_alpha_ref,4);return bits;
}

// NVN compares colour output 0's alpha before attachment blending. Vulkan has
// no equivalent fixed-function state. Add a discard epilogue to the fragment
// entry point. The reference is a dynamic float bit pattern in the otherwise
// unused first word of the existing support buffer (set 0, binding 0).
// Comparisons 1..8 are NEVER, LESS, EQUAL, LEQUAL, GREATER, NOTEQUAL, GEQUAL, ALWAYS.
// Failure leaves the original module untouched.
inline bool patch_alpha_test(std::vector<uint32_t>& words,uint32_t func,std::string& error){
    if(func==0||func==8)return true;
    auto fail=[&](const char* message){error=message;return false;};
    if(func>8||words.size()<5||words[0]!=0x07230203||!words[3]||words[3]>(1u<<24))return fail("invalid alpha-test module");
    struct Inst{size_t at;uint32_t op,len;};
    std::vector<Inst> instructions;
    std::map<uint32_t,std::vector<uint32_t>> types;
    struct Var{uint32_t type,storage;};std::map<uint32_t,Var> vars;
    std::map<uint32_t,uint32_t> location,binding,set,offset0;
    uint32_t entry=0,bool_type=0;size_t first_function=words.size();
    for(size_t at=5;at<words.size();){
        uint32_t len=words[at]>>16,op=words[at]&0xffff;
        if(!len||len>words.size()-at)return fail("truncated alpha-test module");
        const auto w=words.data()+at;instructions.push_back({at,op,len});
        if(op==15&&len>=4&&w[1]==4){if(entry&&entry!=w[2])return fail("multiple fragment entry points");entry=w[2];}
        if(op>=20&&op<=33&&len>=2){types[w[1]]={w+2,w+len};if(op==20)bool_type=w[1];}
        if(op==59&&len>=4)vars[w[2]]={w[1],w[3]};
        if(op==71&&len==4){if(w[2]==30)location[w[1]]=w[3];if(w[2]==33)binding[w[1]]=w[3];if(w[2]==34)set[w[1]]=w[3];}
        if(op==72&&len==5&&w[2]==0&&w[3]==35)offset0[w[1]]=w[4];
        if(op==54&&first_function==words.size())first_function=at;
        at+=len;
    }
    if(!entry||first_function==words.size())return fail("no fragment entry point");
    uint32_t output=0,float_type=0,support=0,word_type=0;
    for(auto [id,v]:vars){
        auto ptr=types.find(v.type);if(ptr==types.end()||ptr->second.size()!=2)continue;
        if(v.storage==3&&location.count(id)&&location[id]==0){
            auto vec=types.find(ptr->second[1]);
            if(vec==types.end()||vec->second.size()!=2||vec->second[1]!=4)continue;
            auto scalar=types.find(vec->second[0]);
            if(scalar==types.end()||scalar->second!=std::vector<uint32_t>{32})continue;
            output=id;float_type=vec->second[0];
        }
        if(v.storage==2&&binding.count(id)&&binding[id]==0&&set.count(id)&&set[id]==0){
            auto structure=types.find(ptr->second[1]);
            if(structure==types.end()||structure->second.empty()||!offset0.count(ptr->second[1])||offset0[ptr->second[1]]!=0)continue;
            auto scalar=types.find(structure->second[0]);
            if(scalar==types.end()||scalar->second!=std::vector<uint32_t>{32,0})continue;
            support=id;word_type=structure->second[0];
        }
    }
    if(func!=1&&(!output||!support))return fail("alpha test needs float4 colour zero and support word zero");
    uint32_t next=words[3];
    auto id=[&](){return next++;};
    auto emit=[](std::vector<uint32_t>& out,uint32_t op,std::initializer_list<uint32_t> args){
        out.push_back((uint32_t(args.size()+1)<<16)|op);out.insert(out.end(),args.begin(),args.end());
    };
    std::vector<uint32_t> declarations;
    auto pointer=[&](uint32_t storage,uint32_t element){
        for(const auto& [t,args]:types)if(args==std::vector<uint32_t>{storage,element}){
            for(auto ins:instructions)if(ins.op==32&&words[ins.at+1]==t)return t;
        }
        uint32_t t=id();emit(declarations,32,{t,storage,element});return t;
    };
    uint32_t out_pointer=0,uniform_pointer=0,zero=0,three=0;
    if(func!=1){
        if(!bool_type){bool_type=id();emit(declarations,20,{bool_type});}
        out_pointer=pointer(3,float_type);uniform_pointer=pointer(2,word_type);
        zero=id();three=id();emit(declarations,43,{word_type,zero,0});emit(declarations,43,{word_type,three,3});
    }
    std::vector<uint32_t> result(words.begin(),words.begin()+5);
    uint32_t current=0;unsigned returns=0;
    for(auto ins:instructions){
        auto w=words.data()+ins.at;
        if(ins.at==first_function)result.insert(result.end(),declarations.begin(),declarations.end());
        if(ins.op==54)current=w[2];
        // Alpha rejection must also suppress depth/stencil updates.
        if(ins.op==16&&ins.len==3&&w[1]==entry&&w[2]==9)continue;
        if(current==entry&&ins.op==253){
            ++returns;
            if(func==1){emit(result,252,{});continue;}
            uint32_t ap=id(),a=id(),rp=id(),bits=id(),ref=id(),keep=id(),merge=id(),kill=id();
            emit(result,65,{out_pointer,ap,output,three});emit(result,61,{float_type,a,ap});
            emit(result,65,{uniform_pointer,rp,support,zero});emit(result,61,{word_type,bits,rp});
            emit(result,124,{float_type,ref,bits});
            const uint32_t compare[]={0,0,184,180,188,186,183,190};
            emit(result,compare[func],{bool_type,keep,a,ref});
            emit(result,247,{merge,0});emit(result,250,{keep,merge,kill});
            emit(result,248,{kill});emit(result,252,{});emit(result,248,{merge});
        }
        result.insert(result.end(),w,w+ins.len);
        if(ins.op==56)current=0;
    }
    if(!returns)return fail("fragment entry point has no return");
    result[3]=next;words.swap(result);return true;
}
}
