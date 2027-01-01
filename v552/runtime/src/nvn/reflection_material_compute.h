#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <vector>
namespace nx::nvn {
enum class ReflectionMaterialFilter {LodZeroDiagnostic,DerivativeQuads};
struct ReflectionMaterialInput {uint32_t location=0,variable=0;bool fragcoord=false;};
struct ReflectionMaterialCompute {
    static constexpr uint32_t abi_version=1; // independent of input/launcher compatibility
    static constexpr uint32_t masked_abi_version=2;
    bool supported=false,requires_derivative_quads=false;
    bool input_validity_mask=false;
    uint32_t lod_zero_replacements=0;
    std::vector<ReflectionMaterialInput> inputs;
    std::vector<uint32_t> words;
    std::string reason;
};
// Convert side-effect-free fragment material math to explicit vec4 samples.
// Caller must provide all inputs, real descriptor resources, compatible texture
// footprints, and derivative device features before creating/executing a pipeline.
// This does not identify camera-independent lighting or scene/material semantics.
inline ReflectionMaterialCompute reflection_material_compute(std::span<const uint32_t> code,ReflectionMaterialFilter filter,bool validity_mask=false){
    ReflectionMaterialCompute result;
    auto reject=[&](const char* reason){ReflectionMaterialCompute r;r.reason=reason;return r;};
    if(filter!=ReflectionMaterialFilter::LodZeroDiagnostic&&filter!=ReflectionMaterialFilter::DerivativeQuads)return reject("unknown material filter mode");
    if(code.size()<5||code.size()>262144||code[0]!=0x07230203||!code[3]||code[3]>262144||code[4])return reject("module bounds/header");
    struct Instruction{uint32_t op;std::vector<uint32_t> a;};
    using List=std::vector<Instruction>;
    List ops;std::map<uint32_t,std::pair<uint32_t,std::vector<uint32_t>>> types;
    std::map<uint32_t,std::map<uint32_t,std::vector<uint32_t>>> decorations;
    std::map<uint32_t,std::pair<uint32_t,uint32_t>> variables;
    std::map<uint32_t,uint32_t> roots;uint32_t entry=0,functions=0,scalar=0,zero=0;
    const bool quads=filter==ReflectionMaterialFilter::DerivativeQuads;
    for(size_t at=5;at<code.size();){
        const uint32_t count=code[at]>>16,op=code[at]&65535;
        if(!count||count>code.size()-at)return reject("instruction bounds");
        std::vector<uint32_t> a(code.begin()+at+1,code.begin()+at+count);at+=count;
        if(op==57||op==63||op==64||op==99||op==252||op==4416||op==5380||op==5364||op==5365||
           (op>=218&&op<=242)||(!quads&&op>=207&&op<=215)||(op>=333&&op<=366))return reject("fragment behavior/side effect unsupported");
        if(op>=19&&op<=33){if(a.empty())return reject("type shape");types[a[0]]={op,{a.begin()+1,a.end()}};}
        if(op==22&&a==std::vector<uint32_t>{a[0],32})scalar=a[0];
        if(op==15){if(a.size()<3||a[0]!=4||entry)return reject("not one fragment entry");entry=a[1];}
        if(op==16&&(a.size()!=2||a[1]!=7))return reject("fragment execution mode unsupported");
        if(op==54&&++functions>1)return reject("multiple functions unsupported");
        if(op==71){if(a.size()<2)return reject("decoration bounds");decorations[a[0]][a[1]]={a.begin()+2,a.end()};}
        if(op==59){if(a.size()<3)return reject("variable bounds");variables[a[1]]={a[0],a[2]};roots[a[1]]=a[1];
            if(a[2]!=0&&a[2]!=1&&a[2]!=2&&a[2]!=3&&a[2]!=6&&a[2]!=7)return reject("original storage class unsupported");}
        if(op==65||op==66){if(a.size()<3||!roots.contains(a[2]))return reject("unknown pointer base");roots[a[1]]=roots[a[2]];}
        if(op==83&&a.size()==3&&types.contains(a[0])&&types[a[0]].first==32){if(!roots.contains(a[2]))return reject("unknown pointer copy");roots[a[1]]=roots[a[2]];}
        if(op==62){if(a.size()<2||!roots.contains(a[0])||!variables.contains(roots[a[0]]))return reject("unknown store destination");
            const auto storage=variables[roots[a[0]]].second;if(storage!=3&&storage!=6&&storage!=7)return reject("store to external resource");}
        if(op==25&&a.size()>=8&&a[6]!=1)return reject("storage image unsupported");
        ops.push_back({op,std::move(a)});
    }
    if(!entry||functions!=1||!scalar)return reject("missing fragment entry/scalar");
    std::set<uint32_t> private_vars,locations;uint32_t output=0;
    auto decorated=[&](uint32_t id,uint32_t kind)->const std::vector<uint32_t>*{auto d=decorations.find(id);if(d==decorations.end())return nullptr;auto k=d->second.find(kind);return k==d->second.end()?nullptr:&k->second;};
    for(const auto& [id,d]:decorations){auto set=d.find(34);if(set!=d.end()&&set->second==std::vector<uint32_t>{3})return reject("set 3 conflicts with material sample buffers");}
    for(const auto& [id,var]:variables){
        const auto storage=var.second;if(storage!=1&&storage!=3)continue;
        auto p=types.find(var.first);if(p==types.end()||p->second.first!=32||p->second.second.size()!=2)return reject("IO pointer type");
        auto t=types.find(p->second.second[1]);if(t==types.end()||t->second.first!=23||t->second.second!=std::vector<uint32_t>{scalar,4})return reject("only vec4 floating IO supported");
        const auto* location=decorated(id,30);const auto* builtin=decorated(id,11);private_vars.insert(id);
        if(storage==1){ReflectionMaterialInput input;input.variable=id;
            if(location&&location->size()==1){input.location=(*location)[0];if(input.location>=32)return reject("input location bounds");}
            else if(builtin&&*builtin==std::vector<uint32_t>{15}){input.location=UINT32_MAX;input.fragcoord=true;}
            else return reject("unsupported fragment builtin");
            if(!locations.insert(input.location).second)return reject("duplicate input location");result.inputs.push_back(input);
        }else{if(!location||*location!=std::vector<uint32_t>{0}||output)return reject("only one color output supported");output=id;}
    }
    if(!output||result.inputs.empty()||result.inputs.size()>32)return reject("material IO shape");
    std::sort(result.inputs.begin(),result.inputs.end(),[](auto& a,auto& b){return a.location<b.location;});
    uint32_t bound=code[3];auto id=[&](){return bound++;};
    List declarations,annotations,wrapper;
    auto emit=[](List& list,uint32_t op,std::initializer_list<uint32_t> a){list.push_back({op,{a}});};
    auto typ=[&](uint32_t op,std::initializer_list<uint32_t> a){std::vector<uint32_t> shape(a);for(const auto& [i,t]:types)if(t.first==op&&t.second==shape)return i;
        const uint32_t i=id();types[i]={op,shape};shape.insert(shape.begin(),i);declarations.push_back({op,std::move(shape)});return i;};
    const uint32_t u32=typ(21,{32,0}),void_type=typ(19,{}),vec4=typ(23,{scalar,4}),vec3=typ(23,{u32,3});
    const uint32_t function=typ(33,{void_type}),array=typ(29,{vec4}),block=typ(30,{array});
    const uint32_t block_pointer=typ(32,{12,block}),vector_pointer=typ(32,{12,vec4}),gid_pointer=typ(32,{1,vec3}),integer_pointer=typ(32,{1,u32});
    emit(annotations,71,{array,6,16});emit(annotations,71,{block,2});emit(annotations,72,{block,0,35,0});
    const uint32_t gid=id(),incoming=id(),outgoing=id(),main=id();uint32_t local_index=0;
    emit(declarations,59,{gid_pointer,gid,1});emit(annotations,71,{gid,11,quads?26u:28u});
    if(quads){local_index=id();emit(declarations,59,{integer_pointer,local_index,1});emit(annotations,71,{local_index,11,29});}
    emit(declarations,59,{block_pointer,incoming,12});emit(declarations,59,{block_pointer,outgoing,12});
    emit(annotations,71,{incoming,34,3});emit(annotations,71,{incoming,33,0});emit(annotations,71,{outgoing,34,3});emit(annotations,71,{outgoing,33,1});
    std::map<uint32_t,uint32_t> integers;
    auto constant=[&](uint32_t value){auto [at,inserted]=integers.emplace(value,0);if(inserted){at->second=id();emit(declarations,43,{u32,at->second,value});}return at->second;};
    uint32_t mask=0,mask_pointer=0,boolean=0,zero_vector=0;
    if(validity_mask){
        const auto mask_array=typ(29,{u32}),mask_block=typ(30,{mask_array}),mask_block_pointer=typ(32,{12,mask_block});mask_pointer=typ(32,{12,u32});boolean=typ(20,{});
        emit(annotations,71,{mask_array,6,4});emit(annotations,71,{mask_block,2});emit(annotations,72,{mask_block,0,35,0});mask=id();emit(declarations,59,{mask_block_pointer,mask,12});emit(annotations,71,{mask,34,3});emit(annotations,71,{mask,33,2});
        zero=id();emit(declarations,43,{scalar,zero,0});zero_vector=id();emit(declarations,44,{vec4,zero_vector,zero,zero,zero,zero});
    }
    emit(wrapper,54,{void_type,main,0,function});emit(wrapper,248,{id()});
    const uint32_t ip=id(),index=id(),base=id();uint32_t group_base=0;emit(wrapper,65,{integer_pointer,ip,gid,constant(0)});
    if(quads){const uint32_t group=id(),local=id();group_base=id();emit(wrapper,61,{u32,group,ip});emit(wrapper,61,{u32,local,local_index});emit(wrapper,132,{u32,group_base,group,constant(4)});emit(wrapper,128,{u32,index,group_base,local});}
    else emit(wrapper,61,{u32,index,ip});
    const uint32_t pointer=id();emit(wrapper,65,{vector_pointer,pointer,outgoing,constant(0),index});
    uint32_t merge=0,empty=0;
    if(validity_mask){
        uint32_t valid=0;
        // Every invocation reads the whole quad's mask, guaranteeing a uniform
        // branch even for malformed/partial masks. No texture derivatives are
        // evaluated on a rejected quad.
        for(unsigned lane=0;lane<(quads?4u:1u);lane++){
            const auto at=id(),p=id(),bits=id(),condition=id();emit(wrapper,128,{u32,at,quads?group_base:index,constant(lane)});emit(wrapper,65,{mask_pointer,p,mask,constant(0),at});emit(wrapper,61,{u32,bits,p});emit(wrapper,171,{boolean,condition,bits,constant(0)});
            if(valid){auto combined=id();emit(wrapper,167,{boolean,combined,valid,condition});valid=combined;}else valid=condition;
        }
        merge=id();empty=id();auto shade=id();emit(wrapper,247,{merge,0});emit(wrapper,250,{valid,shade,empty});emit(wrapper,248,{shade});
    }
    emit(wrapper,132,{u32,base,index,constant(uint32_t(result.inputs.size()))});
    for(uint32_t slot=0;slot<result.inputs.size();++slot){const uint32_t at=id(),pointer=id(),value=id();emit(wrapper,128,{u32,at,base,constant(slot)});emit(wrapper,65,{vector_pointer,pointer,incoming,constant(0),at});emit(wrapper,61,{vec4,value,pointer});emit(wrapper,62,{result.inputs[slot].variable,value});}
    emit(wrapper,57,{void_type,id(),entry});const uint32_t value=id();emit(wrapper,61,{vec4,value,output});emit(wrapper,62,{pointer,value});
    if(validity_mask){emit(wrapper,249,{merge});emit(wrapper,248,{empty});emit(wrapper,62,{pointer,zero_vector});emit(wrapper,249,{merge});emit(wrapper,248,{merge});}
    emit(wrapper,253,{});emit(wrapper,56,{});
    if(!quads){for(const auto& inst:ops)if(inst.op==43&&inst.a.size()==3&&inst.a[0]==scalar&&!inst.a[2]){zero=inst.a[1];break;}
        if(!zero){zero=id();emit(declarations,43,{scalar,zero,0});}}
    auto string_words=[](const char* text){std::vector<uint32_t> data;uint32_t word=0;unsigned bytes=0;for(;;){const uint8_t c=uint8_t(*text++);word|=uint32_t(c)<<(8*bytes++);if(bytes==4){data.push_back(word);word=0;bytes=0;}if(!c){if(bytes)data.push_back(word);break;}}return data;};
    List transformed;bool annotated=false,declared=false,extended=false;
    for(auto inst:ops){auto& a=inst.a;const auto op=inst.op;
        if(quads&&!extended&&op!=17){emit(transformed,17,{5288});transformed.push_back({10,string_words("SPV_NV_compute_shader_derivatives")});extended=true;}
        if(!annotated&&op>=19&&op<=39){transformed.insert(transformed.end(),annotations.begin(),annotations.end());annotated=true;}
        if(!declared&&op==54){transformed.insert(transformed.end(),declarations.begin(),declarations.end());declared=true;}
        if(op==15){std::vector<uint32_t> args{5,main};auto name=string_words("reflection_material_samples");args.insert(args.end(),name.begin(),name.end());
            if(code[1]>=0x00010400){for(auto [var,t]:variables)if(t.second!=7)args.push_back(var);args.insert(args.end(),{gid,incoming,outgoing});if(validity_mask)args.push_back(mask);}
            else args.push_back(gid);
            if(quads)args.push_back(local_index);transformed.push_back({15,std::move(args)});emit(transformed,16,{main,17,quads?2u:1u,quads?2u:1u,1});if(quads)emit(transformed,16,{main,5289});continue;}
        if(op==16)continue;
        if(op==71&&a.size()>=2&&private_vars.contains(a[0])&&std::set<uint32_t>{11,13,14,15,16,17,18,30,31,32}.contains(a[1]))continue;
        if(op==32){if(a.size()!=3)return reject("pointer type shape");if(a[1]==1||a[1]==3)a[1]=6;}
        if(op==59&&private_vars.contains(a[1]))a[2]=6;
        if(!quads&&(op==87||op==89)){const size_t fixed=op==87?4:5;if(a.size()!=fixed&&(a.size()!=fixed+1||a.back()))return reject("implicit image operands unsupported");a.resize(fixed);a.insert(a.end(),{2,zero});inst.op=op==87?88:90;++result.lod_zero_replacements;}
        transformed.push_back(std::move(inst));
    }
    transformed.insert(transformed.end(),wrapper.begin(),wrapper.end());
    result.words.assign(code.begin(),code.begin()+5);result.words[1]=std::max(code[1],0x00010300u);result.words[3]=bound;
    for(const auto& inst:transformed){if(inst.a.size()>=65535)return reject("instruction size overflow");result.words.push_back(uint32_t(inst.a.size()+1)<<16|inst.op);result.words.insert(result.words.end(),inst.a.begin(),inst.a.end());}
    if(result.words.size()>524288||bound>524288)return reject("converted module bounds");
    result.requires_derivative_quads=quads;result.input_validity_mask=validity_mask;result.supported=true;return result;
}
}
