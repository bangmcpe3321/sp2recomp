// Validation-only candidate memo. No Vulkan calls, cached guest bytes or skip path.
#pragma once
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
namespace nx::nvn {
inline uint64_t g_descriptor_input_epoch=1;
inline void descriptor_input_barrier(){++g_descriptor_input_epoch;}
inline bool descriptor_input_validation_on(){
    static const bool on=[](){const char* value=std::getenv("NX_DESCRIPTOR_INPUT_MEMO");return value&&!std::strcmp(value,"validate");}();return on;
}
struct DescriptorMemoInputs {
    uint64_t memory_epoch=0,submit_generation=0,replay_mark=0,resource_epoch=0,program=0,layout=0,dynamic=0;
    std::array<uint64_t,2> shaders{};
    std::array<uint64_t,6*18*2> uniforms{};
    std::array<uint64_t,6*16*2> storage{};
    uint32_t viewport_w=0,viewport_h=0,buffers=0;
    bool operator==(const DescriptorMemoInputs&)const=default;
};
struct DescriptorMemoBuffer {
    uint64_t buffer=0,offset=0,range=0;
    uint32_t set=0,binding=0,type=0,dynamic_offset=0;
    bool operator==(const DescriptorMemoBuffer&)const=default;
};
// Stable diagnostic bits; compare owned scalar values, never scratch pointers.
inline uint32_t descriptor_buffer_difference(const DescriptorMemoBuffer& a,const DescriptorMemoBuffer& b){
    return (a.buffer!=b.buffer?1u:0u)|(a.offset!=b.offset?2u:0u)|(a.range!=b.range?4u:0u)|
        (a.set!=b.set?8u:0u)|(a.binding!=b.binding?16u:0u)|(a.type!=b.type?32u:0u)|
        (a.dynamic_offset!=b.dynamic_offset?64u:0u);
}
struct DescriptorMemoOutputs {
    static constexpr size_t limit=128;
    std::array<DescriptorMemoBuffer,limit> buffers{};
    uint64_t dynamic=0;
    uint32_t count=0;
    bool operator==(const DescriptorMemoOutputs& other)const{
        if(count!=other.count||dynamic!=other.dynamic||count>limit)return false;
        for(size_t i=0;i<count;++i)if(!(buffers[i]==other.buffers[i]))return false;
        return true;
    }
};
class DescriptorInputMemo {
    DescriptorMemoInputs inputs_{};
    DescriptorMemoOutputs outputs_{};
    bool valid_=false;
public:
    uint64_t attempts=0,eligible=0,candidates=0,matches=0,mismatches=0,unstable=0;
    // Valid only until observe/invalidate. Used for bounded first-difference
    // reporting before observe replaces this owned snapshot; never for rendering.
    const DescriptorMemoOutputs* previous_outputs()const{return valid_?&outputs_:nullptr;}
    void invalidate(){valid_=false;}
    bool candidate(const DescriptorMemoInputs& inputs,bool allowed){
        ++attempts;if(!allowed){invalidate();return false;}
        ++eligible;const bool hit=valid_&&inputs_==inputs;if(hit)++candidates;return hit;
    }
    // The current production buffer builder ALWAYS ran before this method. Outputs own
    // values, never VkWriteDescriptorSet pointers into mutable scratch vectors.
    bool observe(const DescriptorMemoInputs& inputs,const DescriptorMemoOutputs& outputs,bool was_candidate,uint64_t current_epoch){
        if(inputs.memory_epoch!=current_epoch||outputs.count>outputs.limit||outputs.count!=inputs.buffers){++unstable;invalidate();return false;}
        bool same=true;
        if(was_candidate){same=valid_&&inputs_==inputs&&outputs_==outputs;if(same)++matches;else ++mismatches;}
        inputs_=inputs;outputs_=outputs;valid_=true;return same;
    }
};
inline DescriptorInputMemo& descriptor_input_memo(){static DescriptorInputMemo memo;return memo;}
}
