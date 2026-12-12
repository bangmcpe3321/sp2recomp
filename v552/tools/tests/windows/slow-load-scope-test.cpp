// Deterministic threshold, clock rollback and concurrent output-cap checks.
#include <atomic>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
namespace nx {
inline std::atomic<uint64_t> g_frame{1};
namespace plat {inline thread_local uint64_t now=0;uint64_t monotonic_ns(){return now;}}
std::mutex log_lock;
std::vector<std::string> lines;
void log(const char* format,...){
    char text[1024];va_list args;va_start(args,format);std::vsnprintf(text,sizeof text,format,args);va_end(args);
    std::lock_guard lock(log_lock);lines.emplace_back(text);
}
}
#include "slow_load_scope.h"
int main(){
    using namespace nx;
    {SlowLoadScope scope(SlowLoadKind::Shader,"fast",12);plat::now=99'999'999;}
    assert(lines.empty());
    assert(g_load_work_calls[0]==1&&g_load_work_ns[0]==99'999'999);
    {SlowLoadScope scope(SlowLoadKind::Shader,"threshold",16);plat::now+=100'000'000;g_frame=2;}
    assert(lines.size()==1&&lines[0].find("frames 1->2")!=std::string::npos);
    assert(lines[0].find("100.0 ms")!=std::string::npos);
    {SlowLoadScope scope(SlowLoadKind::Shader,"clock rollback",16);plat::now=1;}
    assert(lines.size()==1);
    std::vector<std::thread> workers;
    for(unsigned n=0;n<8;++n)workers.emplace_back([]{
        for(unsigned j=0;j<100;++j){
            SlowLoadScope scope(SlowLoadKind::Shader,"bounded",20);plat::now+=101'000'000;
        }
    });
    for(auto& worker:workers)worker.join();
    assert(lines.size()==16&&g_slow_load_reports[0]==801);
    for(auto kind:{SlowLoadKind::Yaz0Snapshot,SlowLoadKind::Yaz0Decode}){
        for(unsigned n=0;n<20;++n){SlowLoadScope scope(kind,"asset.szs",4096);plat::now+=200'000'000;}
    }
    assert(lines.size()==48);
    load_work_note_present(100,0,0); // establish a fresh interval boundary
    {SlowLoadScope scope(SlowLoadKind::Shader,"aggregate fast",4);plat::now+=1'000'000;}
    load_work_note_present(101,300'000'000,10'000'000);
    assert(lines.size()==49&&lines.back().find("shader 1.0 ms/1 calls")!=std::string::npos);
    for(unsigned i=0;i<30;++i)load_work_note_present(102+i,300'000'000,0);
    assert(lines.size()==64); // separate 16-gap cap
    for(auto& line:lines)assert(line.size()<1024);
    std::puts("PASS load timing threshold, frame attribution, clock rollback, concurrent cap and independent categories");
}
