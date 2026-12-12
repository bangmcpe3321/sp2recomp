// Bounded preparation-only writer using the existing validated shader-pack format.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
namespace nx::nvn {
class PreparedModuleStore {
public:
    static constexpr uint64_t byte_limit=128ull<<20;
    static constexpr size_t record_limit=4096;
    struct Entry {std::vector<uint32_t> words;std::string metadata;};
    enum class Admission {Added,Existing,Capacity,Invalid};
private:
    std::map<std::string,Entry> entries_;uint64_t bytes_=0,budget_=byte_limit;size_t limit_=record_limit;
public:
    explicit PreparedModuleStore(uint64_t budget=byte_limit,size_t limit=record_limit):budget_(budget<byte_limit?budget:byte_limit),limit_(limit<record_limit?limit:record_limit){}
    uint64_t bytes()const{return bytes_;}size_t count()const{return entries_.size();}
    const auto& entries()const{return entries_;}
    static bool hex_key(const std::string& key){if(key.size()!=40)return false;for(char c:key)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;return true;}
    Admission insert(const std::string& key,const std::vector<uint32_t>& words,bool patched){
        if(!hex_key(key)||words.size()<5||words.size()>(4u<<18)||words[0]!=0x07230203)return Admission::Invalid;
        const std::string short_key=key.substr(0,16),metadata="SP2MOD1:"+key+(patched?":1":":0");
        auto old=entries_.find(short_key);
        if(old!=entries_.end())return old->second.words==words&&old->second.metadata==metadata?Admission::Existing:Admission::Invalid;
        const uint64_t bytes=words.size()*4+metadata.size();
        if(entries_.size()>=limit_||bytes>budget_-bytes_)return Admission::Capacity;
        entries_.emplace(short_key,Entry{words,metadata});bytes_+=bytes;return Admission::Added;
    }
    bool add(const std::string& key,const std::vector<uint32_t>& words,bool patched){
        const auto result=insert(key,words,patched);return result==Admission::Added||result==Admission::Existing;
    }
    static bool metadata_matches(const std::string& key,size_t bytes,const std::string& metadata){
        return hex_key(key)&&bytes>=20&&bytes<=(4u<<20)&&bytes%4==0&&
               (metadata=="SP2MOD1:"+key+":0"||metadata=="SP2MOD1:"+key+":1");
    }
    static bool decode(const std::string& key,const std::string& bytes,const std::string& metadata,std::vector<uint32_t>& words,bool& patched){
        if(!metadata_matches(key,bytes.size(),metadata))return false;
        uint32_t magic=0;std::memcpy(&magic,bytes.data(),4);if(magic!=0x07230203)return false;
        words.resize(bytes.size()/4);std::memcpy(words.data(),bytes.data(),bytes.size());patched=metadata.back()=='1';return true;
    }
    static uint64_t checksum(const void* data,size_t bytes,uint64_t hash=14695981039346656037ull){
        const auto* p=static_cast<const uint8_t*>(data);while(bytes--){hash^=*p++;hash*=1099511628211ull;}return hash;
    }
    std::vector<uint8_t> index()const{
        std::vector<uint8_t> out(entries_.size()*32);size_t at=0;uint64_t offset=64+out.size();
        auto put=[&](uint64_t value,unsigned n){for(unsigned i=0;i<n;++i)out[at++]=uint8_t(value>>(i*8));};
        for(const auto& [key,e]:entries_){uint64_t id=0;for(char c:key)id=(id<<4)|(c<='9'?c-'0':c-'a'+10);
            const uint32_t n=uint32_t(e.words.size()*4),m=uint32_t(e.metadata.size());
            auto hash=checksum(e.words.data(),n);hash=checksum(e.metadata.data(),m,hash);
            put(id,8);put(offset,8);put(n,4);put(m,4);put(hash,8);offset+=n+m;
        }return out;
    }
    std::array<uint8_t,64> header(const std::vector<uint8_t>& index)const{
        std::array<uint8_t,64> out{};std::memcpy(out.data(),"SP2PACK1",8);
        auto put=[&](size_t at,uint64_t value,unsigned n){for(unsigned i=0;i<n;++i)out[at+i]=uint8_t(value>>(i*8));};
        put(8,1,4);put(12,entries_.size(),4);put(16,64+index.size(),8);put(24,64+index.size()+bytes_,8);put(32,checksum(index.data(),index.size()),8);return out;
    }
};
}
