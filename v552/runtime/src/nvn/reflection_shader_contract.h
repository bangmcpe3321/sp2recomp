#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <span>
#include <string>
#include <tuple>
#include <vector>
namespace nx::nvn {
// Prove the gl_Position dependency graph matches the validated position-only
// model/view/projection expression. Extra vertex outputs do not affect this
// proof. No shader hashes, stage names, source text or numerical sampling.
// Branches/calls, dynamic pointers, skinning and unsupported position operations
// fail closed. This is geometry recognition, NOT a fragment/material translator.
struct ReflectionShaderContract {
    bool matched=false;uint32_t position_location=0,camera_bank=3,model_bank=4;
};
inline ReflectionShaderContract reflection_shader_contract(std::span<const uint32_t> words){
    if(words.size()<5||words.size()>65536||words[0]!=0x07230203||!words[3]||words[3]>262144)return {};
    using Path=std::vector<uint32_t>;
    struct Pointer{uint32_t root=0;Path path;};
    struct Instruction{uint32_t op;std::span<const uint32_t> a;};
    std::vector<Instruction> instructions;std::map<uint32_t,std::string> names;
    std::map<uint32_t,uint32_t> storage,constants,locations;std::map<uint32_t,Pointer> pointers;
    std::map<std::pair<uint32_t,Path>,uint32_t> memory;std::map<uint32_t,uint32_t> value;
    std::map<std::tuple<uint32_t,uint32_t,uint32_t,uint32_t>,uint32_t> intern;
    uint32_t position_type=0,position_member=0,output=0,input=0;std::map<uint32_t,uint32_t> pointer_types,variable_types;
    unsigned functions=0;bool vertex=false;uint32_t import=0;
    auto node=[&](uint32_t op,uint32_t a=0,uint32_t b=0,uint32_t c=0){
        auto key=std::tuple{op,a,b,c};auto it=intern.find(key);if(it!=intern.end())return it->second;
        uint32_t id=uint32_t(intern.size()+1);intern.emplace(key,id);return id;
    };
    auto string=[](std::span<const uint32_t> a,size_t start){
        std::string result;for(size_t i=start;i<a.size();++i)for(unsigned byte=0;byte<4;++byte){char c=char(a[i]>>(byte*8));if(!c)return result;result+=c;}return std::string();
    };
    for(size_t at=5;at<words.size();){
        uint32_t count=words[at]>>16,op=words[at]&65535;if(!count||count>words.size()-at)return {};
        auto a=words.subspan(at+1,count-1);at+=count;instructions.push_back({op,a});
        if(op==15){if(a.size()<3||a[0]!=0||vertex)return {};vertex=true;}
        if(op==5&&a.size()>=2)names[a[0]]=string(a,1);
        if(op==11&&a.size()>=2&&string(a,1)=="GLSL.std.450")import=a[0];
        if(op==71&&a.size()==3&&a[1]==30)locations[a[0]]=a[2];
        if(op==72&&a.size()==4&&a[2]==11&&a[3]==0){if(position_type)return {};position_type=a[0];position_member=a[1];}
        if(op==32&&a.size()==3)pointer_types[a[0]]=a[2];
        if(op==43&&a.size()==3)constants[a[1]]=a[2];
        if(op==59&&a.size()>=3){storage[a[1]]=a[2];variable_types[a[1]]=a[0];pointers[a[1]]={a[1],{}};}
        if(op==54&&++functions>1)return {};
        // No control-dependent stores or hidden function side effects admitted.
        if(op==57||op==245||op==246||op==247||op==249||op==250||op==251||op==252||op==254)return {};
    }
    if(!vertex||functions!=1||!position_type||!import)return {};
    for(auto [id,sc]:storage){
        if(sc==1&&locations.contains(id)&&locations[id]==0){if(input)return {};input=id;}
        if(sc==3&&pointer_types[variable_types[id]]==position_type){if(output)return {};output=id;}
    }
    if(!input||!output)return {};
    for(const auto& [id,bits]:constants)value[id]=node(1,bits);
    auto symbol=[&](const Pointer& p)->uint32_t{
        auto s=storage.find(p.root);if(s==storage.end())return 0;
        if(s->second==1&&p.root==input&&p.path.size()==1&&p.path[0]<4)return node(2,0,p.path[0]);
        if(s->second==2&&p.path.size()==3&&p.path[0]==0){
            auto it=names.find(p.root);if(it==names.end())return 0;
            // Names are translator binding metadata, not geometry classification.
            // The completed contract is also cross-checked against reflection.
            if(it->second=="vp_c3")return node(3,3,p.path[1],p.path[2]);
            if(it->second=="vp_c4")return node(3,4,p.path[1],p.path[2]);
        }
        auto it=memory.find({p.root,p.path});return it==memory.end()?0:it->second;
    };
    auto get=[&](uint32_t id){auto i=value.find(id);return i==value.end()?0:i->second;};
    for(auto instruction:instructions){auto a=instruction.a;const auto op=instruction.op;
        if(op==65&&a.size()>=4){
            auto it=pointers.find(a[2]);if(it==pointers.end())continue;auto p=it->second;bool valid=true;
            for(auto id:a.subspan(3)){auto index=constants.find(id);if(index==constants.end()||index->second>4096){valid=false;break;}p.path.push_back(index->second);}
            if(valid&&p.path.size()<=8)pointers[a[1]]=std::move(p);
        }else if(op==61&&a.size()>=3){auto p=pointers.find(a[2]);if(p!=pointers.end())value[a[1]]=symbol(p->second);
        }else if(op==62&&a.size()>=2){
            auto p=pointers.find(a[0]);if(p==pointers.end())return {};
            if(p->second.root==output&&(p->second.path.empty()||
                (p->second.path[0]==position_member&&(p->second.path.size()!=2||p->second.path[1]>=4))))return {};
            memory[{p->second.root,p->second.path}]=get(a[1]);
        }else if((op==129||op==133)&&a.size()==4){auto x=get(a[2]),y=get(a[3]);if(x&&y)value[a[1]]=node(op,x,y);
        }else if(op==12&&a.size()==7&&a[2]==import&&a[3]==50){auto x=get(a[4]),y=get(a[5]),z=get(a[6]);if(x&&y&&z)value[a[1]]=node(12,x,y,z);}
    }
    auto affine=[&](const std::array<uint32_t,3>& v,uint32_t bank,uint32_t row){
        uint32_t mul=node(133,v[0],node(3,bank,row,0));
        auto y=node(12,v[1],node(3,bank,row,1),mul);
        auto z=node(12,v[2],node(3,bank,row,2),y);
        return node(129,z,node(3,bank,row,3));
    };
    std::array<uint32_t,3> position{},world{},view{};
    for(unsigned i=0;i<3;++i)position[i]=node(2,0,i);
    for(unsigned i=0;i<3;++i)world[i]=affine(position,4,i);
    for(unsigned i=0;i<3;++i)view[i]=affine(world,3,i);
    for(unsigned i=0;i<4;++i){auto it=memory.find({output,Path{position_member,i}});if(it==memory.end()||!it->second||it->second!=affine(view,3,7+i))return {};}
    return {true,0,3,4};
}
// Reject opaque-AS admission for shaders that can discard or replace coverage.
// The caller must ALSO check native alpha test, blending, depth writes, etc.
inline bool reflection_fragment_has_full_coverage(std::span<const uint32_t> words){
    if(words.size()<5||words.size()>65536||words[0]!=0x07230203)return false;
    bool fragment=false;
    for(size_t at=5;at<words.size();){auto count=words[at]>>16,op=words[at]&65535;
        if(!count||count>words.size()-at)return false;
        auto a=words.subspan(at+1,count-1);at+=count;
        if(op==15){if(a.size()<3||a[0]!=4||fragment)return false;fragment=true;}
        if(op==252||op==4416||op==5380||op==57)return false; // kill, terminate, demote, hidden function
        if(op==16&&a.size()>=2&&(a[1]==12||a[1]==14||a[1]==15||a[1]==16))return false; // depth replacement modes
        if(op==71&&a.size()>=3&&a[1]==11&&(a[2]==20||a[2]==22))return false; // sample mask or FragDepth
    }
    return fragment;
}
} // namespace nx::nvn
