#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>
namespace nx::nvn {
struct ReflectionVertexInput {uint32_t location=0,variable=0;};
struct ReflectionVertexOutput {uint32_t location=0,variable=0,member=UINT32_MAX;};
struct ReflectionVertexCompute {
    static constexpr uint32_t abi_version=1;
    bool supported=false;
    std::vector<ReflectionVertexInput> inputs;
    std::vector<ReflectionVertexOutput> outputs; // requested order, or ascending with Position last
    std::vector<uint32_t> words;
    std::string reason;
};
// Evaluate an admitted straight-line vertex shader on explicit vec4 attributes.
// Original UBO bindings remain unchanged; set 3 contains packed input/output
// vec4 rows. This is not geometry/material admission or native format decoding.
// Unwritten varying components are initialized to zero: callers MUST prove that
// their fragment shader never consumes those originally undefined components.
// Builtin vertex inputs, textures, side effects and control flow fail closed.
inline ReflectionVertexCompute reflection_vertex_compute(std::span<const uint32_t> code,std::span<const uint32_t> requested_outputs={}){
    auto reject=[](const char* reason){ReflectionVertexCompute r;r.reason=reason;return r;};
    if(code.size()<5||code.size()>262144||code[0]!=0x07230203||!code[3]||code[3]>262144||code[4])return reject("vertex module bounds/header");
    struct Instruction {uint32_t op;std::vector<uint32_t> a;};using List=std::vector<Instruction>;
    List ops;std::map<uint32_t,std::pair<uint32_t,std::vector<uint32_t>>> types;
    std::map<uint32_t,std::pair<uint32_t,uint32_t>> variables;
    std::map<uint32_t,std::map<uint32_t,std::vector<uint32_t>>> decorations;
    std::map<uint32_t,std::vector<uint32_t>> positions;
    std::map<uint32_t,uint32_t> roots;uint32_t scalar=0,entry=0,functions=0,labels=0;
    for(size_t at=5;at<code.size();){uint32_t count=code[at]>>16,op=code[at]&65535;if(!count||count>code.size()-at)return reject("vertex instruction bounds");
        std::vector<uint32_t> a(code.begin()+at+1,code.begin()+at+count);at+=count;
        // The translator declares subgroup/image/draw-parameter capabilities
        // even when unused. Their corresponding instructions/resources/builtin
        // inputs are rejected below, so the compute module can drop them.
        if(op==17&&(a.size()!=1||!std::set<uint32_t>{1,25,32,33,46,47,50,61,62,63,64,65,66,67,68,4427}.contains(a[0])))return reject("vertex capability unsupported");
        if(op==57||op==63||op==64||(op>=86&&op<=120)||(op>=207&&op<=215)||(op>=218&&op<=242)||
           (op>=245&&op<=252&&op!=248)||op==254||(op>=333&&op<=366)||op==4416||op==5380)return reject("vertex behavior/side effect unsupported");
        if(op>=19&&op<=33){if(a.empty())return reject("vertex type shape");types[a[0]]={op,{a.begin()+1,a.end()}};}
        if(op==22&&a.size()==2&&a[1]==32)scalar=a[0];
        if(op==15){if(a.size()<3||a[0]!=0||entry)return reject("not one vertex entry");entry=a[1];}
        if(op==16)return reject("vertex execution mode unsupported");
        if(op==54&&++functions>1)return reject("multiple vertex functions unsupported");
        if(op==248&&++labels>1)return reject("vertex control flow unsupported");
        if(op==71){if(a.size()<2)return reject("vertex decoration bounds");decorations[a[0]][a[1]]={a.begin()+2,a.end()};}
        if(op==72&&a.size()==4&&a[2]==11&&a[3]==0)positions[a[0]].push_back(a[1]);
        if(op==59){if(a.size()!=3)return reject("vertex variable initializer/shape unsupported");variables[a[1]]={a[0],a[2]};roots[a[1]]=a[1];if(a[2]!=1&&a[2]!=2&&a[2]!=3&&a[2]!=6&&a[2]!=7)return reject("vertex resource class unsupported");}
        if(op==65||op==66){if(a.size()<3||!roots.contains(a[2]))return reject("vertex pointer base unsupported");roots[a[1]]=roots[a[2]];}
        if(op==83&&a.size()==3&&types.contains(a[0])&&types[a[0]].first==32){if(!roots.contains(a[2]))return reject("vertex pointer copy unsupported");roots[a[1]]=roots[a[2]];}
        if(op==62){if(a.size()<2||!roots.contains(a[0])||!variables.contains(roots[a[0]]))return reject("vertex store pointer unsupported");auto storage=variables[roots[a[0]]].second;if(storage!=3&&storage!=6&&storage!=7)return reject("vertex external store unsupported");}
        ops.push_back({op,std::move(a)});
    }
    if(!entry||functions!=1||labels!=1||!scalar)return reject("vertex entry/scalar shape");
    ReflectionVertexCompute result;std::set<uint32_t> private_vars,position_structs,input_locations,output_locations;unsigned position_count=0;
    for(auto& [id,d]:decorations)if(d.contains(34)&&d[34]==std::vector<uint32_t>{3})return reject("vertex set 3 conflict");
    auto vec4_type=[&](uint32_t t){auto at=types.find(t);return at!=types.end()&&at->second.first==23&&at->second.second==std::vector<uint32_t>{scalar,4};};
    for(auto [id,var]:variables){if(var.second!=1&&var.second!=3)continue;auto pointer=types.find(var.first);if(pointer==types.end()||pointer->second.first!=32||pointer->second.second.size()!=2)return reject("vertex IO pointer shape");auto type=pointer->second.second[1];private_vars.insert(id);
        auto d=decorations.find(id);const std::vector<uint32_t>* location=d!=decorations.end()&&d->second.contains(30)?&d->second.at(30):nullptr;
        if(location&&location->size()==1&&(*location)[0]<32&&vec4_type(type)){
            const uint32_t loc=(*location)[0];
            if(var.second==1){if(!input_locations.insert(loc).second)return reject("duplicate vertex input");result.inputs.push_back({loc,id});}
            else{if(!output_locations.insert(loc).second)return reject("duplicate vertex output");result.outputs.push_back({loc,id,UINT32_MAX});}
        }else if(var.second==3&&positions.contains(type)&&positions[type].size()==1){auto t=types.find(type);const auto member=positions[type][0];if(t==types.end()||t->second.first!=30||member>=t->second.second.size()||!vec4_type(t->second.second[member]))return reject("vertex Position type");position_structs.insert(type);result.outputs.push_back({UINT32_MAX,id,member});++position_count;}
        else return reject("vertex builtin/IO shape unsupported");
    }
    if(position_count!=1||result.inputs.empty()||result.inputs.size()>16||result.outputs.empty()||result.outputs.size()>33)return reject("vertex input/output count");
    std::sort(result.inputs.begin(),result.inputs.end(),[](auto& a,auto& b){return a.location<b.location;});std::sort(result.outputs.begin(),result.outputs.end(),[](auto& a,auto& b){return a.location<b.location;});
    const auto all_outputs=result.outputs;
    if(!requested_outputs.empty()){
        if(requested_outputs.size()>33)return reject("requested vertex output count");std::set<uint32_t> used;result.outputs.clear();
        for(auto location:requested_outputs){auto at=std::find_if(all_outputs.begin(),all_outputs.end(),[&](auto& output){return output.location==location;});if(at==all_outputs.end()||!used.insert(location).second)return reject("requested vertex output unavailable/duplicate");result.outputs.push_back(*at);}
    }
    uint32_t bound=code[3];auto id=[&](){return bound++;};List declarations,annotations,wrapper;
    auto emit=[](List& list,uint32_t op,std::initializer_list<uint32_t> a){list.push_back({op,{a}});};
    auto type=[&](uint32_t op,std::initializer_list<uint32_t> a){std::vector<uint32_t> shape(a);for(auto& [i,t]:types)if(t.first==op&&t.second==shape)return i;auto i=id();types[i]={op,shape};shape.insert(shape.begin(),i);declarations.push_back({op,std::move(shape)});return i;};
    auto u32=type(21,{32,0}),void_type=type(19,{}),v4=type(23,{scalar,4}),v3=type(23,{u32,3}),function=type(33,{void_type}),array=type(29,{v4}),block=type(30,{array});
    auto block_ptr=type(32,{12,block}),vector_ptr=type(32,{12,v4}),private_ptr=type(32,{6,v4}),gid_ptr=type(32,{1,v3}),integer_ptr=type(32,{1,u32});
    emit(annotations,71,{array,6,16});emit(annotations,71,{block,2});emit(annotations,72,{block,0,35,0});
    auto gid=id(),incoming=id(),outgoing=id(),main=id();emit(declarations,59,{gid_ptr,gid,1});emit(annotations,71,{gid,11,28});emit(declarations,59,{block_ptr,incoming,12});emit(declarations,59,{block_ptr,outgoing,12});
    emit(annotations,71,{incoming,34,3});emit(annotations,71,{incoming,33,0});emit(annotations,71,{outgoing,34,3});emit(annotations,71,{outgoing,33,1});
    std::map<uint32_t,uint32_t> integers;auto constant=[&](uint32_t n){auto [at,inserted]=integers.emplace(n,0);if(inserted){at->second=id();emit(declarations,43,{u32,at->second,n});}return at->second;};
    auto zero=id(),zero_vec=id();emit(declarations,43,{scalar,zero,0});emit(declarations,44,{v4,zero_vec,zero,zero,zero,zero});
    emit(wrapper,54,{void_type,main,0,function});emit(wrapper,248,{id()});auto pointer=id(),index=id(),base=id();emit(wrapper,65,{integer_ptr,pointer,gid,constant(0)});emit(wrapper,61,{u32,index,pointer});emit(wrapper,132,{u32,base,index,constant(uint32_t(result.inputs.size()))});
    for(unsigned slot=0;slot<result.inputs.size();slot++){auto at=id(),p=id(),value=id();emit(wrapper,128,{u32,at,base,constant(slot)});emit(wrapper,65,{vector_ptr,p,incoming,constant(0),at});emit(wrapper,61,{v4,value,p});emit(wrapper,62,{result.inputs[slot].variable,value});}
    for(auto& output:all_outputs)if(output.member==UINT32_MAX)emit(wrapper,62,{output.variable,zero_vec});
    emit(wrapper,57,{void_type,id(),entry});auto output_base=id();emit(wrapper,132,{u32,output_base,index,constant(uint32_t(result.outputs.size()))});
    for(unsigned slot=0;slot<result.outputs.size();slot++){auto& o=result.outputs[slot];auto source=o.variable;if(o.member!=UINT32_MAX){source=id();emit(wrapper,65,{private_ptr,source,o.variable,constant(o.member)});}auto at=id(),p=id(),value=id();emit(wrapper,61,{v4,value,source});emit(wrapper,128,{u32,at,output_base,constant(slot)});emit(wrapper,65,{vector_ptr,p,outgoing,constant(0),at});emit(wrapper,62,{p,value});}
    emit(wrapper,253,{});emit(wrapper,56,{});
    auto string_words=[](const char* text){std::vector<uint32_t> words;uint32_t word=0;unsigned bytes=0;for(;;){auto c=uint8_t(*text++);word|=uint32_t(c)<<(8*bytes++);if(bytes==4){words.push_back(word);word=0;bytes=0;}if(!c){if(bytes)words.push_back(word);return words;}}};
    List transformed;bool annotated=false,declared=false;
    for(auto inst:ops){auto& a=inst.a;auto op=inst.op;
        if(!annotated&&op>=19&&op<=39){transformed.insert(transformed.end(),annotations.begin(),annotations.end());annotated=true;}
        if(!declared&&op==54){transformed.insert(transformed.end(),declarations.begin(),declarations.end());declared=true;}
        if(op==17&&a[0]!=1)continue;
        if(op==15){std::vector<uint32_t> args{5,main};auto name=string_words("reflection_vertex_outputs");args.insert(args.end(),name.begin(),name.end());if(code[1]>=0x00010400){for(auto [variable,t]:variables)if(t.second!=7)args.push_back(variable);args.insert(args.end(),{gid,incoming,outgoing});}else args.push_back(gid);transformed.push_back({15,std::move(args)});emit(transformed,16,{main,17,1,1,1});continue;}
        if(op==71&&a.size()>=2&&((private_vars.contains(a[0])&&std::set<uint32_t>{11,13,14,15,16,17,18,30,31,32}.contains(a[1]))||(position_structs.contains(a[0])&&a[1]==2)))continue;
        if(op==72&&a.size()>=3&&position_structs.contains(a[0])&&std::set<uint32_t>{11,13,14,15,16,17,18,30,31,32}.contains(a[2]))continue;
        if(op==32){if(a.size()!=3)return reject("vertex pointer type shape");if(a[1]==1||a[1]==3)a[1]=6;}
        if(op==59&&private_vars.contains(a[1]))a[2]=6;
        transformed.push_back(std::move(inst));
    }
    transformed.insert(transformed.end(),wrapper.begin(),wrapper.end());result.words.assign(code.begin(),code.begin()+5);result.words[1]=std::max(code[1],0x00010300u);result.words[3]=bound;
    for(auto& inst:transformed){if(inst.a.size()>=65535)return reject("vertex instruction overflow");result.words.push_back(uint32_t(inst.a.size()+1)<<16|inst.op);result.words.insert(result.words.end(),inst.a.begin(),inst.a.end());}
    if(result.words.size()>524288||bound>524288)return reject("converted vertex bounds");result.supported=true;return result;
}
}
