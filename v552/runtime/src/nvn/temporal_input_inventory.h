// Bounded, metadata-only evidence for temporal upscaler research. GPU lock held.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <tuple>
namespace nx::nvn {
struct TemporalInputKey {
    uint64_t texture=0,color=0,depth=0,vs=0,fs=0;
    uint32_t role=0,slot=0,width=0,height=0,nvn_format=0,view_format=0,vk_format=0,aspect=0;
    uint32_t mip=0,layer=0,viewport_w=0,viewport_h=0,depth_state=0,native=0,hint=0,native_w=0,native_h=0;
    // A shader/pass change does not create another image. Keep its latest
    // representative use in Row instead of churning the bounded image index.
    auto fields()const{return std::tie(texture,role,width,height,nvn_format,view_format,mip,layer);}
    bool operator<(const TemporalInputKey& other)const{return fields()<other.fields();}
};
class TemporalInputInventory {
    struct Row {uint64_t first_frame,last_frame,first_draw,last_draw,count;TemporalInputKey latest;};
    std::map<TemporalInputKey,Row> rows_;
    std::deque<TemporalInputKey> order_;
    uint64_t evicted_=0;
public:
    static constexpr size_t limit=2048;
    size_t size()const{return rows_.size();}
    uint64_t evicted()const{return evicted_;}
    void observe(const TemporalInputKey& key,uint64_t frame,uint64_t draw){
        if(!key.texture)return;
        auto found=rows_.find(key);
        if(found!=rows_.end()){found->second.last_frame=frame;found->second.last_draw=draw;found->second.latest=key;++found->second.count;return;}
        if(rows_.size()==limit){rows_.erase(order_.front());order_.pop_front();++evicted_;}
        rows_.emplace(key,Row{frame,frame,draw,draw,1,key});order_.push_back(key);
    }
    bool write(FILE* file)const{
        if(!file)return false;
        std::fprintf(file,"first_frame,last_frame,first_draw,last_draw,count,role,slot,texture,color0,depth,vs,fs,width,height,nvn_format,view_format,vk_format,aspect,mip,layer,viewport_w,viewport_h,depth_state,native_image,native_width,native_height,hint,motion_verified\n");
        for(const auto& identity:order_){const auto& row=rows_.at(identity);const auto& key=row.latest;
            const char* role=key.role==0?"color_write":key.role==1?"depth_attachment":"sampled";
            const char* hint=key.hint==1?"depth_encoding_unverified":key.hint==2?"two_channel_float_unverified":"unclassified";
            std::fprintf(file,"%llu,%llu,%llu,%llu,%llu,%s,%u,%016llx,%016llx,%016llx,%016llx,%016llx,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%s,0\n",
                (unsigned long long)row.first_frame,(unsigned long long)row.last_frame,(unsigned long long)row.first_draw,(unsigned long long)row.last_draw,(unsigned long long)row.count,role,key.slot,
                (unsigned long long)key.texture,(unsigned long long)key.color,(unsigned long long)key.depth,(unsigned long long)key.vs,(unsigned long long)key.fs,
                key.width,key.height,key.nvn_format,key.view_format,key.vk_format,key.aspect,key.mip,key.layer,key.viewport_w,key.viewport_h,key.depth_state,key.native,key.native_w,key.native_h,hint);
        }return !std::ferror(file);
    }
};
inline const char* temporal_audit_path(){static const char* path=std::getenv("NX_TEMPORAL_AUDIT_PATH");return path&&*path?path:nullptr;}
// CPU category sampling uses multiples of 8. Offset this sparse capture so
// its metadata work cannot contaminate the same frame's category measurements.
inline bool temporal_audit_sample_frame(uint64_t frame){return frame%120==4;}
inline TemporalInputInventory& temporal_input_inventory(){static TemporalInputInventory inventory;return inventory;}
inline uint64_t temporal_shader_hash(const char* hash){
    if(!hash||std::strlen(hash)!=16)return 0;uint64_t key=0;
    for(unsigned i=0;i<16;++i){unsigned d=hash[i]>='0'&&hash[i]<='9'?unsigned(hash[i]-'0'):hash[i]>='a'&&hash[i]<='f'?unsigned(hash[i]-'a'+10):16;if(d==16)return 0;key=(key<<4)|d;}
    return key;
}
}
