// One bounded, submit-local snapshot of read-only buffer bindings. No guest bytes,
// scratch-vector pointers, textures, image state, or owning GPU allocations.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace nx::nvn {
inline uint64_t g_buffer_bindings_revision=1;
inline void prepared_buffer_bindings_changed(){++g_buffer_bindings_revision;}
template<typename Range>
void prepared_buffer_bind_range(Range& range,uint64_t address,uint64_t size){
    if(range.address!=address||range.size!=size)prepared_buffer_bindings_changed();
    range.address=address;range.size=size;
}
struct PreparedBufferScope {
    uint64_t memory=0, submit=0, mark=0, resources=0, program=0, layout=0, command_buffer=0, dynamic=0, revision=0;
    std::array<uint64_t,2> set_layouts{};
    uint32_t width=0,height=0;
    bool operator==(const PreparedBufferScope&)const=default;
};
struct PreparedBufferSource {
    uint64_t shader=0,address=0,bytes=0,minimum=0;
    uint32_t set=0,binding=0,type=0,source=0;
    bool operator==(const PreparedBufferSource&)const=default;
};
struct PreparedBufferOutputs {
    std::array<uint64_t,2> sets{};
    uint64_t dynamic=0;
    std::array<uint32_t,64> offsets{};
    bool operator==(const PreparedBufferOutputs& b)const {
        if(sets!=b.sets||dynamic!=b.dynamic)return false;
        for(uint64_t bits=dynamic;bits;bits&=bits-1){
            const unsigned i=unsigned(__builtin_ctzll(bits));if(offsets[i]!=b.offsets[i])return false;
        }
        return true;
    }
};
class PreparedBufferBindings {
public:
    static constexpr size_t limit=128;
    uint64_t probes=0,hits=0,stores=0,ineligible=0,unstable=0,checks=0,mismatches=0;
private:
    PreparedBufferScope old_scope_{},pending_scope_{};
    std::array<PreparedBufferSource,limit> old_sources_{},pending_sources_{};
    PreparedBufferOutputs outputs_{};
    size_t old_count_=0,pending_count_=0;
    bool valid_=false,pending_=false,candidate_=false;
    uint64_t admission_revision_=0,admission_layout_=0;
public:
    void invalidate(){valid_=pending_=candidate_=false;}
    void reject(){++ineligible;invalidate();}
    bool pending()const{return pending_;}
    // A changing binding stream uses the original path without rebuilding a
    // speculative source key. Duplicate binds do not change the revision.
    bool admit(uint64_t revision,uint64_t layout){
        if(admission_revision_!=revision||admission_layout_!=layout){
            admission_revision_=revision;admission_layout_=layout;invalidate();return false;
        }
        return true;
    }
    void begin(const PreparedBufferScope& scope){pending_scope_=scope;pending_count_=0;pending_=true;candidate_=false;}
    bool add(const PreparedBufferSource& source){
        if(!pending_||pending_count_==limit||source.set>=2){reject();return false;}
        pending_sources_[pending_count_++]=source;return true;
    }
    bool probe(){
        if(!pending_||!pending_count_){reject();return false;}
        ++probes;
        candidate_=valid_&&old_scope_==pending_scope_&&old_count_==pending_count_;
        if(candidate_)for(size_t i=0;i<old_count_;++i)
            if(!(old_sources_[i]==pending_sources_[i])){candidate_=false;break;}
        if(candidate_)++hits;else valid_=false;
        return candidate_;
    }
    const PreparedBufferOutputs& outputs()const{return outputs_;}
    void finish_reuse(const PreparedBufferScope& now){
        if(pending_&&!(pending_scope_==now)){++unstable;invalidate();}
        pending_=false;
    }
    // Called after normal texture/layout processing and final descriptor resolution.
    // Validation mode executes the full builder and compares its actual outputs.
    bool finish(const PreparedBufferOutputs& output,const PreparedBufferScope& now,bool validate){
        if(!pending_)return true;
        if(!(pending_scope_==now)){++unstable;invalidate();return true;}
        for(size_t i=0;i<pending_count_;++i)
            if(!output.sets[pending_sources_[i].set]){reject();return true;}
        if(candidate_&&validate){
            ++checks;
            if(!(outputs_==output)){++mismatches;invalidate();return false;}
        }
        if(!candidate_){
            old_scope_=pending_scope_;old_count_=pending_count_;
            for(size_t i=0;i<old_count_;++i)old_sources_[i]=pending_sources_[i];
            outputs_=output;valid_=true;++stores;
        }
        pending_=false;return true;
    }
};
}
