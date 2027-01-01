#pragma once
#include "reflection_vertex_compute.h"
namespace nx::nvn {
// Capture the same admitted outputs with native vertex fetch and the original
// vertex execution model. The caller must probe/enable transformFeedback and
// enforce physical-device limits, native attribute/index bounds and lifetimes.
// No world-space meaning, shader coverage or scene lifetime is inferred here.
inline ReflectionVertexCompute reflection_vertex_feedback(std::span<const uint32_t> code,std::span<const uint32_t> requested_outputs={}){
    auto result=reflection_vertex_compute(code);if(!result.supported)return result;
    const auto all=result.outputs;
    auto reject=[](const char* reason){ReflectionVertexCompute r;r.reason=reason;return r;};
    if(!requested_outputs.empty()){if(requested_outputs.size()>33)return reject("feedback output count");std::set<uint32_t> used;result.outputs.clear();for(auto location:requested_outputs){auto at=std::find_if(all.begin(),all.end(),[&](auto& o){return o.location==location;});if(at==all.end()||!used.insert(location).second)return reject("feedback output unavailable/duplicate");result.outputs.push_back(*at);}}
    struct Instruction{uint32_t op;std::vector<uint32_t> a;};std::vector<Instruction> ops,annotations,constants,initialization;
    auto emit=[](auto& list,uint32_t op,std::initializer_list<uint32_t> a){list.push_back(Instruction{op,{a}});};
    std::map<uint32_t,uint32_t> pointer_targets,variable_types;uint32_t scalar=0,vector=0,entry=0;
    for(size_t at=5;at<code.size();){auto count=code[at]>>16,op=code[at]&65535;std::vector<uint32_t> a(code.begin()+at+1,code.begin()+at+count);at+=count;
        if(op==22&&a.size()==2&&a[1]==32)scalar=a[0];if(op==32&&a.size()==3)pointer_targets[a[0]]=a[2];if(op==59&&a.size()==3)variable_types[a[1]]=a[0];if(op==15)entry=a[1];ops.push_back({op,std::move(a)});}
    for(auto& inst:ops)if(inst.op==23&&inst.a==std::vector<uint32_t>{inst.a[0],scalar,4})vector=inst.a[0];
    if(!scalar||!vector||!entry)return reject("feedback scalar/entry shape");
    const auto stride=uint32_t(result.outputs.size())*16;
    for(unsigned slot=0;slot<result.outputs.size();slot++){const auto& o=result.outputs[slot];if(o.member==UINT32_MAX){emit(annotations,71,{o.variable,36,0});emit(annotations,71,{o.variable,37,stride});emit(annotations,71,{o.variable,35,slot*16});}
        else{auto type=pointer_targets.at(variable_types.at(o.variable));emit(annotations,72,{type,o.member,36,0});emit(annotations,72,{type,o.member,37,stride});emit(annotations,72,{type,o.member,35,slot*16});}}
    uint32_t bound=code[3],zero=bound++,zero_vec=bound++;emit(constants,43,{scalar,zero,0});emit(constants,44,{vector,zero_vec,zero,zero,zero,zero});for(auto& o:all)if(o.member==UINT32_MAX)emit(initialization,62,{o.variable,zero_vec});
    std::vector<Instruction> transformed;bool capability=false,annotated=false,declared=false,pending=false;
    for(auto& inst:ops){auto op=inst.op;
        if(!capability&&op!=17){emit(transformed,17,{53});capability=true;}
        if(!annotated&&op>=19&&op<=39){transformed.insert(transformed.end(),annotations.begin(),annotations.end());annotated=true;}
        if(!declared&&op==54){transformed.insert(transformed.end(),constants.begin(),constants.end());declared=true;}
        if(pending&&op!=59&&op!=8&&op!=317){transformed.insert(transformed.end(),initialization.begin(),initialization.end());pending=false;}
        transformed.push_back(inst);if(op==15)emit(transformed,16,{entry,11});if(op==248)pending=true;
    }
    result.words.assign(code.begin(),code.begin()+5);result.words[3]=bound;for(auto& inst:transformed){result.words.push_back(uint32_t(inst.a.size()+1)<<16|inst.op);result.words.insert(result.words.end(),inst.a.begin(),inst.a.end());}
    return result;
}
}
