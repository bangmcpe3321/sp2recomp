#pragma once
#include <array>
#include <cstdint>
#include <memory>
namespace nx::nvn {
// GPU-lock-only, bounded ownership for a frame assembled across submissions.
// A native allocation is counted once even when multiple guest views alias it.
// Owners may include exact views/samplers and upload snapshots, not guest pointers.
// No waits: the caller supplies the actual completed and pending fence serials.
class ReflectionFrameResources {
public:
    static constexpr uint64_t byte_limit=64ull<<20;
    static constexpr unsigned resource_limit=128;
private:
    struct Entry {uint64_t identity=0,bytes=0;std::shared_ptr<void> owner;};
    std::array<Entry,resource_limit> entries_{};
    uint64_t frame_=UINT64_MAX,serial_=0,bytes_=0;
    unsigned count_=0;
    void clear(){for(unsigned n=0;n<count_;++n)entries_[n]={};frame_=UINT64_MAX;serial_=bytes_=0;count_=0;}
public:
    bool begin(uint64_t frame,uint64_t completed){
        if(frame==UINT64_MAX)return false;
        if(frame_==frame)return true;
        if(serial_>completed)return false;
        clear();frame_=frame;return true;
    }
    bool retain(uint64_t identity,uint64_t bytes,const std::shared_ptr<void>& owner){
        if(frame_==UINT64_MAX||!identity||!bytes||!owner)return false;
        for(unsigned n=0;n<count_;++n)if(entries_[n].identity==identity)
            return entries_[n].bytes==bytes&&entries_[n].owner.get()==owner.get()&&
                !entries_[n].owner.owner_before(owner)&&!owner.owner_before(entries_[n].owner);
        if(count_==resource_limit||bytes>byte_limit-bytes_)return false;
        entries_[count_++]={identity,bytes,owner};bytes_+=bytes;return true;
    }
    // Call BEFORE recording the first command referencing retained resources,
    // including paths which may throw partway through command recording.
    bool seal(uint64_t serial){if(frame_==UINT64_MAX||!serial||serial<serial_)return false;serial_=serial;return true;}
    bool retire(uint64_t completed){if(serial_>completed)return false;clear();return true;}
    uint64_t bytes()const{return bytes_;}unsigned count()const{return count_;}
    uint64_t serial()const{return serial_;}
};
}
