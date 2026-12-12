#pragma once
#include <vector>
#include <stdexcept>
#include <utility>
// Selection must follow the acquired swapchain image, not the submission/frame.
// clear/reset destruction requires the caller's old-swapchain idle/retirement gate.
template<class Handle>
class PresentSemaphoreBank {
    std::vector<Handle> handles_;
public:
    template<class Create,class Destroy>
    bool reset(size_t images,Create&& create,Destroy&& destroy){
        if(!images)return false;
        std::vector<Handle> fresh(images,Handle{});
        for(size_t i=0;i<images;++i)if(!create(fresh[i])){
            for(auto handle:fresh)if(handle!=Handle{})destroy(handle);
            return false;
        }
        handles_.swap(fresh);
        for(auto old:fresh)if(old!=Handle{})destroy(old);
        return true;
    }
    Handle image(size_t acquired) const {
        if(acquired>=handles_.size())throw std::out_of_range("Invalid acquired swapchain image");
        return handles_[acquired];
    }
    template<class Destroy>void clear(Destroy&& destroy){for(auto handle:handles_)if(handle!=Handle{})destroy(handle);handles_.clear();}
    size_t size()const{return handles_.size();}
};
