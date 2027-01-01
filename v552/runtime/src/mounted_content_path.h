// Bind a mount to its canonical directory once. Every target is still resolved
// and checked on each access, including junction/symlink changes beneath it.
#pragma once
#include <algorithm>
#include <filesystem>
#include <string>
namespace nx {
class MountedContentPath {
    std::filesystem::path base_;
public:
    bool bind(const std::filesystem::path& root){
        std::error_code ec;auto base=std::filesystem::weakly_canonical(root,ec);
        if(ec||base.empty()||!base.is_absolute()){base_.clear();return false;}
        base_=std::move(base);return true;
    }
    std::filesystem::path resolve(std::string relative)const{
        namespace fs=std::filesystem;
        if(base_.empty())return {};
        std::replace(relative.begin(),relative.end(),'\\','/');
        if(relative.find(':')!=std::string::npos||relative.find('\0')!=std::string::npos)return {};
        fs::path rel;
        try{rel=fs::u8path(relative);}catch(const fs::filesystem_error&){return {};}
        if(rel.is_absolute()||rel.has_root_name())return {};
        for(const auto& part:rel){
            if(part=="..")return {};
            const auto& name=part.native();
            if(part!="."&&!name.empty()&&(name.back()=='.'||name.back()==' '))return {};
        }
        std::error_code ec;auto target=fs::weakly_canonical(base_/rel,ec);
        if(ec||target.empty())return {};
        auto actual=target.begin();
        for(auto expected=base_.begin();expected!=base_.end();++expected,++actual)
            if(actual==target.end()||*actual!=*expected)return {};
        return target;
    }
};
}
