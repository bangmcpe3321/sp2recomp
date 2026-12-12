// GPU-lock protected. Only retired, destroyed images may return memory here.
#pragma once
#include <map>
#include <vector>

namespace nx::nvn {
class ImageMemoryCache {
    struct Entry { VkDeviceMemory memory; uint64_t bytes; uint32_t type; uint64_t retired = 0; };
    std::vector<Entry> free_;
    std::map<VkDeviceMemory, Entry> active_;
    uint64_t bytes_ = 0, budget_;
    size_t limit_, burst_limit_;
    bool prefer_small_;
    // Always one FIFO. Extra slots only admit empty allocations after bulk
    // retirement, within the original byte budget. No image lifetime changes.
    static constexpr size_t releases_per_tick = 2;
    uint64_t epoch_ = 0;
    bool near_fit_ = false;
public:
    uint64_t hits=0,near_hits=0,misses=0;
    explicit ImageMemoryCache(uint64_t budget, size_t limit, bool near_fit=false, size_t burst_limit=0, bool prefer_small=false)
        : budget_(budget), limit_(limit), burst_limit_(burst_limit>limit?burst_limit:limit), prefer_small_(prefer_small), near_fit_(near_fit) {}
    uint64_t cached_bytes() const { return bytes_; }
    size_t cached_count() const { return free_.size(); }
    uint64_t allocation_bytes(VkDeviceMemory memory,uint64_t fallback)const{auto it=active_.find(memory);return it==active_.end()?fallback:it->second.bytes;}
    // The caller advances this at completed-submit maintenance boundaries. Only
    // already-unbound, retired allocations are in free_; active memory is untouched.
    uint64_t trim_idle(uint64_t epoch, uint64_t max_age, uint64_t slice = 16ull << 20) {
        epoch_ = epoch;
        uint64_t released = 0;
        size_t trimmed = 0;
        while (!free_.empty() && released < slice) {
            if (burst_limit_ > limit_ && trimmed >= releases_per_tick) break;
            const Entry& oldest = free_.front();
            if (free_.size() <= limit_ && (epoch < oldest.retired || epoch - oldest.retired < max_age)) break;
            ++trimmed;
            Entry e = oldest;
            free_.erase(free_.begin()); bytes_ -= e.bytes; released += e.bytes;
            nx::vk::p_vkFreeMemory(vk_device(), e.memory, nullptr);
        }
        return released;
    }
    // Paging relinquishes the allocation instead of parking it for reuse. Erase
    // its metadata before Vulkan can recycle the handle for a different size/type.
    void discard(VkDeviceMemory memory) {
        active_.erase(memory);
        nx::vk::p_vkFreeMemory(vk_device(), memory, nullptr);
    }
    void drain() {
        for (auto& e : free_) nx::vk::p_vkFreeMemory(vk_device(), e.memory, nullptr);
        free_.clear(); bytes_ = 0;
    }
    VkResult allocate(const VkMemoryAllocateInfo& ai, VkDeviceMemory* out) {
        // Specialized allocations (dedicated/export/device-address) have independent rules.
        if (!budget_ || !limit_ || ai.pNext) return nx::vk::p_vkAllocateMemory(vk_device(), &ai, nullptr, out);
        auto best=free_.end();
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            if(it->type!=ai.memoryTypeIndex||it->bytes<ai.allocationSize)continue;
            if(it->bytes!=ai.allocationSize&&(!near_fit_||it->bytes-ai.allocationSize>ai.allocationSize/4))continue;
            if(best==free_.end()||it->bytes<best->bytes)best=it;
            if(it->bytes==ai.allocationSize)break;
        }
        if(best!=free_.end()){
            Entry e = *best;
            free_.erase(best); bytes_ -= e.bytes;++hits;if(e.bytes!=ai.allocationSize)++near_hits;
            active_.emplace(e.memory, e); *out = e.memory;
            return VK_SUCCESS;
        }
        ++misses;
        VkResult result = nx::vk::p_vkAllocateMemory(vk_device(), &ai, nullptr, out);
        if (result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST && !free_.empty()) {
            drain();
            result = nx::vk::p_vkAllocateMemory(vk_device(), &ai, nullptr, out);
        }
        if (result == VK_SUCCESS) active_.emplace(*out, Entry{*out, ai.allocationSize, ai.memoryTypeIndex});
        return result;
    }
    void retire(VkDeviceMemory memory, bool bulk = false) {
        auto it = active_.find(memory);
        if (it == active_.end()) { nx::vk::p_vkFreeMemory(vk_device(), memory, nullptr); return; }
        Entry e = it->second; active_.erase(it);
        if (!e.bytes || e.bytes > budget_ || !limit_) {
            nx::vk::p_vkFreeMemory(vk_device(), memory, nullptr); return;
        }
        // FIFO eviction and an exact size/type match keep memory bounded across changing resolutions.
        // Avoid emptying hundreds of small entries to park a single large one.
        // When already over the steady limit, ordinary retirements can replace
        // one slot but cannot extend the burst.
        const size_t cap = bulk ? burst_limit_ : (free_.size() > limit_ ? free_.size() : limit_);
        if (burst_limit_ > limit_ && (bulk || free_.size() > limit_) && bytes_ > budget_ - e.bytes) {
            // Keep more immediately reusable allocations without increasing
            // the byte cap. Replacing a strictly larger unbound allocation
            // always makes room in one step. Preserve FIFO order of survivors.
            auto largest = free_.end();
            if (bulk && prefer_small_) {
                for (auto p = free_.begin(); p != free_.end(); ++p)
                    if (p->bytes > e.bytes && (largest == free_.end() || p->bytes > largest->bytes)) largest = p;
            }
            if (largest == free_.end()) {
                nx::vk::p_vkFreeMemory(vk_device(), memory, nullptr);
                return;
            }
            const Entry old = *largest;
            bytes_ -= old.bytes;
            free_.erase(largest);
            nx::vk::p_vkFreeMemory(vk_device(), old.memory, nullptr);
        }
        while (!free_.empty() && (free_.size() >= cap || bytes_ > budget_ - e.bytes)) {
            Entry old = free_.front(); free_.erase(free_.begin()); bytes_ -= old.bytes;
            nx::vk::p_vkFreeMemory(vk_device(), old.memory, nullptr);
        }
        e.retired = epoch_;
        free_.push_back(e); bytes_ += e.bytes;
    }
};
} // namespace nx::nvn
