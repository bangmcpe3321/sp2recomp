#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include <atomic>
#include <chrono>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
namespace nx {template<class... T>void log(const char*,T...) {}}
#include "shader_cache_pack.h"
int main(int argc,char**argv){
    if(argc<3)return 90;
    nx::nvn::ShaderCachePack pack;bool opened=pack.open(std::filesystem::absolute(argv[1]));
    if(std::string(argv[2])=="reject")return opened?1:0;
    if(!opened)return 2;
    std::string bytes,resources;
    if(std::string(argv[2])=="word-limit"){
        std::vector<uint32_t> words{999};
        return !pack.read("0000000000000001",bytes,resources)||pack.read_words("0000000000000001",words,resources)||words!=std::vector<uint32_t>{999}?17:0;
    }
    if(std::string(argv[2])=="audit"){
        const auto start=std::chrono::steady_clock::now();
        std::ifstream input(argv[1],std::ios::binary);input.seekg(64);
        std::vector<uint8_t> index(size_t(pack.count())*32);input.read(reinterpret_cast<char*>(index.data()),index.size());
        uint64_t total=0;unsigned compared=0;
        for(uint32_t i=0;i<pack.count();++i){
            uint64_t key=0;std::memcpy(&key,index.data()+size_t(i)*32,8);char hash[17];std::snprintf(hash,sizeof hash,"%016llx",static_cast<unsigned long long>(key));
            if(!pack.read(hash,bytes,resources))return 10;total+=bytes.size();
            if(i%97==0||i+1==pack.count()){
                auto base=std::filesystem::absolute(argv[1]).parent_path();auto path=base/(std::string(hash)+".spv");
                if(!std::filesystem::exists(path))path=base/"runtime"/hash/(std::string(hash)+".spv");
                std::ifstream original(path,std::ios::binary);if(!original)return 11;
                std::string expected((std::istreambuf_iterator<char>(original)),{});if(expected!=bytes)return 12;
                std::ifstream metadata(path.parent_path()/"results.tsv");std::string line;std::getline(metadata,line);
                auto split=[](std::string s){if(!s.empty()&&s.back()=='\r')s.pop_back();std::vector<std::string> fields;size_t begin=0,end;while((end=s.find('\t',begin))!=std::string::npos){fields.push_back(s.substr(begin,end-begin));begin=end+1;}fields.push_back(s.substr(begin));return fields;};
                auto columns=split(line);auto pos=std::find(columns.begin(),columns.end(),"resources");if(pos==columns.end())return 13;
                const auto r=pos-columns.begin();pos=std::find(columns.begin(),columns.end(),"hash");if(pos==columns.end())return 14;const auto h=pos-columns.begin();bool found=false;
                while(std::getline(metadata,line)){auto row=split(line);if(row.size()==columns.size()&&row[h]==hash){if(row[r]!=resources)return 15;found=true;break;}}
                if(!found)return 16;++compared;
            }
        }
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
        std::printf("PASS audit: %u stages, %llu SPIR-V bytes, %u source comparisons, %lld ms (cache state uncontrolled)\n",pack.count(),static_cast<unsigned long long>(total),compared,static_cast<long long>(ms));
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS_EX memory{};if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof memory))std::printf("Reader private bytes: %llu; working set includes mapped file pages: %llu\n",static_cast<unsigned long long>(memory.PrivateUsage),static_cast<unsigned long long>(memory.WorkingSetSize));
#endif
        return 0;
    }
    if(std::string(argv[2])=="corrupt"){
        std::vector<uint32_t> words{999};
        return pack.read("0000000000000001",bytes,resources)||pack.read_words("0000000000000001",words,resources)||words!=std::vector<uint32_t>{999}?3:0;
    }
    if(pack.count()!=2||!pack.read("0000000000000001",bytes,resources)||bytes.size()!=20||resources!="flat-resource")return 4;
    if(!pack.read("fedcba9876543210",bytes,resources)||bytes.size()!=20||!resources.empty())return 5;
    std::vector<uint32_t> words;
    if(!pack.read_words("fedcba9876543210",words,resources)||words.size()!=5||std::memcmp(words.data(),bytes.data(),20)||!resources.empty())return 9;
    if(pack.read("0000000000000002",bytes,resources)||pack.read("FEDCBA9876543210",bytes,resources))return 6;
    std::atomic<bool> failed=false;std::vector<std::thread> workers;
    for(int t=0;t<4;++t)workers.emplace_back([&](){for(int i=0;i<1000;++i){std::string b,r;std::vector<uint32_t> w;if(!pack.read("0000000000000001",b,r)||r!="flat-resource"||b.size()!=20||!pack.read_words("0000000000000001",w,r)||w.size()!=5||std::memcmp(w.data(),b.data(),20)||r!="flat-resource")failed=true;}});
    for(auto&thread:workers)thread.join();if(failed)return 7;
    pack.close();if(pack.read("0000000000000001",bytes,resources))return 8;
    return 0;
}
