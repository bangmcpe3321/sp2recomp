// Bounded completed-operation totals. Caller serializes add/snapshot.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>
namespace nx {
enum class FileMetadataKind:unsigned {Open,Entry,Size,Close,Directory,Count};
struct FileMetadataFrame {
    uint64_t frame=0;
    std::array<uint64_t,unsigned(FileMetadataKind::Count)> ns{},calls{};
    uint64_t total()const{uint64_t n=0;for(auto value:ns)n+=value;return n;}
};
class FileMetadataLedger {
    std::array<FileMetadataFrame,128> recent_{};
    std::array<FileMetadataFrame,64> slow_{};
    void retain(const FileMetadataFrame& frame){
        if(!frame.total())return;
        auto at=std::min_element(slow_.begin(),slow_.end(),[](const auto& a,const auto& b){return a.total()<b.total();});
        if(frame.total()>at->total())*at=frame;
    }
public:
    uint64_t operations=0,total_ns=0;
    void add(uint64_t frame,FileMetadataKind kind,uint64_t ns){
        const auto k=unsigned(kind);if(k>=unsigned(FileMetadataKind::Count))return;
        auto& slot=recent_[frame%recent_.size()];
        if(slot.frame!=frame){retain(slot);slot={};slot.frame=frame;}
        ++slot.calls[k];slot.ns[k]+=ns;++operations;total_ns+=ns;
    }
    std::vector<FileMetadataFrame> snapshot()const{
        std::vector<FileMetadataFrame> result;
        for(const auto& frame:slow_)if(frame.total())result.push_back(frame);
        for(const auto& frame:recent_)if(frame.total())result.push_back(frame);
        std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.total()>b.total();});
        if(result.size()>64)result.resize(64);return result;
    }
};
}
