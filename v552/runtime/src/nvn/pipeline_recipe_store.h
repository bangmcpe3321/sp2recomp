// Versioned, bounded pipeline-state recipes. No process pointers or shader code.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>
namespace nx::nvn {
template<size_t StateBytes> class PipelineRecipeStore {
public:
    static constexpr uint32_t limit=8192,version=1;
    static constexpr size_t record_bytes=StateBytes+112,header_bytes=72;
    struct Record {
        std::array<uint8_t,StateBytes> state{};
        std::array<char,16> vertex{},fragment{};
        std::array<char,40> vertex_digest{},fragment_digest{};
    };
private:
    std::vector<Record> records_;
    std::unordered_set<std::string> keys_;
    static bool hex(const char* p,size_t n,bool empty=false){
        if(empty&&std::all_of(p,p+n,[](char c){return c==0;}))return true;
        return std::all_of(p,p+n,[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});
    }
    static uint64_t checksum(const uint8_t* p,size_t n){uint64_t h=1469598103934665603ull;for(size_t i=0;i<n;++i){h^=p[i];h*=1099511628211ull;}return h;}
    static void put32(std::vector<uint8_t>& out,size_t at,uint32_t n){for(unsigned i=0;i<4;++i)out[at+i]=uint8_t(n>>(i*8));}
    static uint32_t u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
    static std::string key(const Record& r){
        std::string s(record_bytes,'\0');size_t at=0;
        auto add=[&](const auto& a){std::memcpy(s.data()+at,a.data(),a.size());at+=a.size();};
        add(r.state);add(r.vertex);add(r.fragment);add(r.vertex_digest);add(r.fragment_digest);return s;
    }
public:
    const std::vector<Record>& records()const{return records_;}
    bool contains(const Record& record)const{return keys_.find(key(record))!=keys_.end();}
    static bool valid(const Record& r){
        const bool fragment=std::any_of(r.fragment.begin(),r.fragment.end(),[](char c){return c!=0;});
        return hex(r.vertex.data(),16)&&hex(r.vertex_digest.data(),40)&&
            hex(r.fragment.data(),16,!fragment)&&hex(r.fragment_digest.data(),40,!fragment)&&
            (fragment||std::all_of(r.fragment_digest.begin(),r.fragment_digest.end(),[](char c){return c==0;}));
    }
    bool add(const Record& r){
        if(!valid(r))return false;auto bytes=key(r);
        if(keys_.find(bytes)!=keys_.end())return true;
        if(records_.size()>=limit)return false;
        keys_.insert(std::move(bytes));records_.push_back(r);return true;
    }
    std::vector<uint8_t> encode(const std::string& settings)const{
        if(settings.size()!=40)return {};
        std::vector<uint8_t> out(header_bytes+records_.size()*record_bytes);
        std::memcpy(out.data(),"SP2PIPE1",8);put32(out,8,version);put32(out,12,StateBytes);
        put32(out,16,uint32_t(records_.size()));put32(out,20,uint32_t(record_bytes));
        std::memcpy(out.data()+24,settings.data(),40);
        size_t at=header_bytes;for(const auto& r:records_){auto bytes=key(r);std::memcpy(out.data()+at,bytes.data(),bytes.size());at+=bytes.size();}
        const uint64_t digest=checksum(out.data()+header_bytes,out.size()-header_bytes);
        for(unsigned i=0;i<8;++i)out[64+i]=uint8_t(digest>>(i*8));return out;
    }
    // Transactional decode: corrupt/incompatible input never replaces old data.
    bool decode(const std::vector<uint8_t>& bytes,const std::string& settings){
        if(settings.size()!=40||bytes.size()<header_bytes||std::memcmp(bytes.data(),"SP2PIPE1",8)||
           u32(bytes.data()+8)!=version||u32(bytes.data()+12)!=StateBytes||u32(bytes.data()+20)!=record_bytes||
           std::memcmp(bytes.data()+24,settings.data(),40))return false;
        const uint32_t count=u32(bytes.data()+16);
        if(count>limit||bytes.size()!=header_bytes+size_t(count)*record_bytes)return false;
        uint64_t expected=0;for(unsigned i=0;i<8;++i)expected|=uint64_t(bytes[64+i])<<(i*8);
        if(expected!=checksum(bytes.data()+header_bytes,bytes.size()-header_bytes))return false;
        PipelineRecipeStore fresh;size_t at=header_bytes;
        for(uint32_t i=0;i<count;++i){Record r;
            auto read=[&](auto& a){std::memcpy(a.data(),bytes.data()+at,a.size());at+=a.size();};
            read(r.state);read(r.vertex);read(r.fragment);read(r.vertex_digest);read(r.fragment_digest);
            if(!fresh.add(r))return false;
        }
        *this=std::move(fresh);return true;
    }
};
}
