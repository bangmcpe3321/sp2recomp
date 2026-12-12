// Link the actual tutorial_skip.cpp against a tiny checked guest-memory fixture.
#include <nx/runtime.h>
#include <nx/tutorial_skip.h>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif
namespace fs=std::filesystem;
namespace nx {
unsigned fixture_writes=0;VmInfo fixture_memory{};
void log(const char* format,...){va_list args;va_start(args,format);std::vprintf(format,args);std::puts("");va_end(args);}
[[noreturn]] void fatal(const char*,...){throw std::runtime_error("unexpected fatal");}
VmInfo vm_query(uint64_t){return fixture_memory;}
}
static void check(bool ok){if(!ok)throw std::runtime_error("tutorial test assertion");}
static std::string read(const fs::path& p){std::ifstream in(p,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
static void write(const fs::path& p,const std::string& s){fs::create_directories(p.parent_path());std::ofstream out(p,std::ios::binary);out<<s;check(bool(out));}
int main(int argc,char** argv){
    check(argc==3);const std::string mode=argv[1];const auto root=fs::absolute(fs::u8path(argv[2]));
    std::array<uint8_t,4096> actor{};nx::fixture_memory={uint64_t(actor.data()),actor.size(),3};
    auto tick=[&](){for(unsigned n=0;n<512;++n)nx::tutorial_skip_tick(nx::TutorialPhase::Aim,99,uint64_t(actor.data()));};
    if(mode=="off"||mode=="unprepared"){
        if(mode=="off"){nx::tutorial_skip_prepare(root.string());check(!nx::tutorial_skip_enabled());}
        tick();check(nx::fixture_writes==0&&!fs::exists(root));check(!nx::tutorial_skip_enabled());
        std::puts("PASS disabled/unprepared: no filesystem or goal writes");return 0;
    }
    const bool portable=std::getenv("RECOMPLAUNCHER_DATA")!=nullptr;
    const auto data=portable?fs::absolute(fs::u8path(std::getenv("RECOMPLAUNCHER_DATA"))):root;
    const auto saves=data/(portable?"saves":"user");const auto sentinel=saves/"nested/save.dat";
    const std::string content("SAVE\0PRESERVE\xff",14);
    fs::create_directories(data);
    if(mode!="empty") {write(sentinel,content);fs::create_directories(saves/"empty-dir");}
    if(mode=="blocked")write(data/"tutorial-skip-backups","BLOCK BACKUP DIRECTORY");
    if(mode=="traversal"){
        // Runner supplies a portable path containing an unresolved '..'.
    }
#ifdef _WIN32
    HANDLE held=INVALID_HANDLE_VALUE;
    if(mode=="locked") {held=CreateFileW(sentinel.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);check(held!=INVALID_HANDLE_VALUE);}
#endif
    nx::tutorial_skip_prepare(root.string());
#ifdef _WIN32
    if(held!=INVALID_HANDLE_VALUE)CloseHandle(held);
#endif
    const bool fallback=mode=="blocked"||mode=="locked"||mode=="linked"||mode=="traversal";
    if(fallback){
        check(!nx::tutorial_skip_enabled());tick();check(nx::fixture_writes==0&&read(sentinel)==content);
        if(fs::is_directory(data/"tutorial-skip-backups"))for(const auto& item:fs::recursive_directory_iterator(data/"tutorial-skip-backups"))check(item.path().filename()!="backup-complete.txt");
        std::puts("PASS backup refusal: normal startup permitted, skip disabled, existing save/goal unchanged");return 0;
    }
    check(nx::tutorial_skip_enabled());unsigned markers=0;
    for(const auto& entry:fs::directory_iterator(data/"tutorial-skip-backups")){
        check(fs::exists(entry.path()/"backup-complete.txt"));++markers;
        if(mode!="empty")check(read(entry.path()/(portable?"saves-before":"user-before")/"nested/save.dat")==content);
    }
    check(markers==1);nx::tutorial_skip_prepare(root.string());
    for(auto phase:{nx::TutorialPhase::Aim,nx::TutorialPhase::Shot,nx::TutorialPhase::Move}){
        actor.fill(0);const size_t offset=phase==nx::TutorialPhase::Move?0x66c:0x6e9;
        const auto writes=nx::fixture_writes;
        for(unsigned n=0;n<179;++n)nx::tutorial_skip_tick(phase,99,uint64_t(actor.data()));
        check(actor[offset]==0&&nx::fixture_writes==writes);
        nx::tutorial_skip_tick(phase,99,uint64_t(actor.data()));check(actor[offset]==1&&nx::fixture_writes==writes+1);
        for(unsigned n=0;n<20;++n)nx::tutorial_skip_tick(phase,99,uint64_t(actor.data()));check(nx::fixture_writes==writes+1);
    }
    if(mode!="empty")check(read(sentinel)==content);
    std::puts("PASS verified opt-in: exact save backup, idempotent preparation, all three guarded goals, source save unchanged");
}
