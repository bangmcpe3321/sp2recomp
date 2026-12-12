// Immutable physical-device queries only. Exact keys confirm direct-map hits.
#pragma once
#include <array>
#include <cstdint>
namespace nx::nvn {
template<class Value,size_t Slots> class ImageCapsCache {
public:
    using Key=std::array<uint64_t,6>;
private:
    struct Entry {Key key{};Value value{};VkResult result=VK_SUCCESS;bool valid=false;};
    std::array<Entry,Slots> entries_{};
public:
    uint64_t hits=0,misses=0;
    template<class Query> VkResult get(const Key& key,Value* out,Query query){
        uint64_t hash=14695981039346656037ull;
        for(auto value:key){hash^=value;hash*=1099511628211ull;hash^=hash>>32;}
        auto& e=entries_[hash%Slots];
        if(e.valid&&e.key==key){++hits;*out=e.value;return e.result;}
        ++misses;Value value{};const VkResult result=query(&value);*out=value;
        // Allocation/driver errors are transient, not unsupported formats.
        if(result==VK_SUCCESS||result==VK_ERROR_FORMAT_NOT_SUPPORTED)e={key,value,result,true};
        return result;
    }
};
}
