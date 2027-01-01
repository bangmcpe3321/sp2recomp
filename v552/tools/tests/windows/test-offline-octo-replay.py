"""Check explicit replay handoff with the original scene registry and non-forced queue."""
import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
PINS = {
    '01980078': 'f2080c9d188eb5924256adb754b88b072f69ccb38060c245801b16ba8d0f9003',
    '0197FE88': '4c971b268848a3ba877c5e0aff0fbbfd39e54e700a63e7292982f9c9789f2099',
}
SOURCE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/offline_octo_replay.h>
#include <nx/offline_octo_round_ui.h>
#define NXB NX_BASE
static unsigned registry_count=2, queue_state=0, lookups=0, queue_calls=0;
static uint64_t scene_names[2];
static bool throw_queue=false, cancel_lookup=false;
namespace nx {
bool local_festival_enabled() { return false; }
void log(const char*, ...) {}
void call(CPU& c, uint64_t target) {
    if(target==1)c.x[0]=registry_count;
    else if(target==2){assert(c.x[1]<2);c.x[0]=reinterpret_cast<uint64_t>(&scene_names[c.x[1]]);}
    else if(target==3){} // SafeString's original no-op ensure boundary.
    else if(target==4)c.x[0]=queue_state;
    else assert(false);
}
}
void main_01B06B90(nx::CPU& c){std::memcpy(reinterpret_cast<void*>(c.x[0]),reinterpret_cast<const void*>(c.x[1]),c.x[2]);}
void main_01980078(nx::CPU&);
void main_0197FE88(nx::CPU&);
BODIES
static void lookup(nx::CPU& c){++lookups;main_01980078(c);if(cancel_lookup)assert(nx::offline_octo_series_request(false));}
static void queue(nx::CPU& c){++queue_calls;assert(c.x[2]==0&&c.x[3]==0);if(throw_queue)throw std::runtime_error("queue");main_0197FE88(c);}
static void mode(nx::CPU& c){c.x[0]=15;c.x[17]=0xdead;}
int main(){
    auto image=VirtualAlloc(reinterpret_cast<void*>(NXB),0x2d00000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(image==reinterpret_cast<void*>(NXB));
    auto addr=[](auto& value){return reinterpret_cast<uint64_t>(&value);};
    std::array<uint8_t,0x700> app{};
    std::array<uint8_t,0x1500> status{};
    std::array<uint8_t,0xbe8> owner{};
    std::array<uint8_t,0x20> stage{};
    std::array<uint8_t,64> destination{},parameter{};
    std::array<uint8_t,512> stack{};
    std::array<uint64_t,4> registry_vt{0,0,1,2}, string_vt{0,0,0,3}, state_vt{0,0,4,0};
    uint64_t registry=addr(registry_vt), state_object=addr(state_vt);
    uint64_t app_pointer=addr(app),status_pointer=addr(status),registry_pointer=addr(registry);
    nx::st<uint64_t>(NXB+0x2cfeea0,addr(app_pointer));
    nx::st<uint64_t>(NXB+0x2cfcf88,addr(status_pointer));
    nx::st<uint64_t>(NXB+0x2cfefc0,addr(registry_pointer));
    nx::st<uint64_t>(NXB+0x2cfce28,addr(string_vt)-0x10);
    nx::st<uint64_t>(NXB+0x2cfcf80,NXB+0x1000); // NUL terminator.
    std::strcpy(reinterpret_cast<char*>(NXB+0x2416df5),"MissionOcta");
    uint64_t empty_string[2]{addr(string_vt),NXB+0x1000};
    nx::st<uint64_t>(NXB+0x2cfe340,reinterpret_cast<uint64_t>(empty_string));
    scene_names[0]=reinterpret_cast<uint64_t>("BaseCampOcta");
    scene_names[1]=NXB+0x2416df5;
    _putenv_s("RECOMPLAUNCHER_DATA","synthetic-isolated");
    _putenv_s("NX_OFFLINE_OCTO","1");_putenv_s("NX_OFFLINE_OCTO_LIFECYCLE","1");
    using E=nx::OfflineOctoRoundEvent;
    auto& rounds=nx::offline_octo_round_service().rounds;
    auto setup=[&]{
        app.fill(0);status.fill(0);owner.fill(0);destination.fill('#');parameter.fill('!');
        nx::st<uint64_t>(addr(status)+0x50,reinterpret_cast<uint64_t>("Fld_OctAmida01Hoko_OctMsn"));
        nx::st<uint64_t>(addr(status)+0x280,addr(destination));nx::st<uint32_t>(addr(status)+0x288,64);
        nx::st<uint64_t>(addr(app)+0x6e0,addr(state_object));nx::st<uint64_t>(addr(app)+0x358,addr(parameter));
        nx::st<uint32_t>(addr(app)+0x360,64);nx::st<uint64_t>(addr(owner)+0x538,addr(stage));
        nx::st<uint64_t>(addr(stage)+0x10,reinterpret_cast<uint64_t>("Fld_OctAmida01Hoko_OctMsn"));
        rounds={};nx::offline_octo_replay_service().request={};
        nx::offline_octo_replay_service().status=nx::OfflineOctoReplayStatus::None;lookups=queue_calls=0;
        registry_count=2;throw_queue=cancel_lookup=false;
        nx::offline_octo_round_record(addr(owner),E::Constructed);
        nx::offline_octo_round_record(addr(owner),E::Progress);
    };
    auto finish=[&](int kind){nx::offline_octo_round_record(addr(owner),E::ResultWritten,kind);
        nx::offline_octo_round_record(addr(owner),kind?E::Goal:E::ContinueMenu);};
    nx::CPU cpu{};for(unsigned i=0;i<32;++i)cpu.x[i]=0xabc000+i;
    cpu.x[31]=addr(stack)+stack.size();
    auto consume=[&]{return nx::offline_octo_replay_exit(cpu,addr(owner),mode,lookup,queue);};
    auto label=[&]{return nx::offline_octo_replay_label(nx::offline_octo_round_snapshot());};
    setup();assert(label()&&std::wcsstr(label(),L"F8"));
    assert(nx::offline_octo_replay_request());assert(std::wcsstr(label(),L"ARMED"));
    const auto before_early=cpu;const auto map_early=destination;
    assert(!consume()&&queue_calls==0&&destination==map_early&&!std::memcmp(&cpu,&before_early,sizeof(cpu)));
    setup();assert(nx::offline_octo_replay_request());finish(0);
    assert(!label()&&!nx::offline_octo_replay_request());assert(!consume()&&queue_calls==0);
    for(int kind:{1,2})for(unsigned busy:{0u,1u,3u})for(bool early:{false,true}){
        setup();queue_state=busy;
        if(early){assert(nx::offline_octo_replay_request());assert(std::wcsstr(label(),L"ARMED"));}
        finish(kind);if(!early)assert(nx::offline_octo_replay_request());
        assert(!nx::offline_octo_replay_request());
        wchar_t text[192];assert(nx::format_offline_octo_round(text,192,nx::offline_octo_round_snapshot(),label()));
        assert(std::wcsstr(text,L"ARMED"));
        const auto original=cpu;const auto map=destination;const auto original_owner=owner;
        assert(consume());const bool accepted=busy==0||busy==3;
        auto expected=original;expected.x[0]=accepted;assert(!std::memcmp(&expected,&cpu,sizeof(cpu)));
        assert(lookups==1&&queue_calls==1&&owner==original_owner);
        assert(nx::ld<uint8_t>(addr(app)+0x34c)==accepted);
        assert(nx::ld<uint8_t>(addr(app)+0x34d)==0);
        if(accepted){assert(nx::ld<uint32_t>(addr(app)+0x344)==1);assert(parameter[0]==0);
            assert(!std::strcmp(reinterpret_cast<char*>(destination.data()),"Fld_OctAmida01Hoko_OctMsn"));}
        else assert(destination==map);
        assert(std::wcsstr(label(),accepted?L"queued":L"rejected"));
        assert(!consume()&&queue_calls==1);
        if(!accepted){assert(nx::offline_octo_replay_request());assert(std::wcsstr(label(),L"ARMED"));}
    }
     for(unsigned invalid=0;invalid<10;++invalid){
        setup();finish(1);assert(nx::offline_octo_replay_request());
        if(invalid==0)nx::offline_octo_round_record(addr(owner),E::Constructed);
        if(invalid==1)nx::st<uint8_t>(addr(app)+0x34c,1);
        if(invalid==2)registry_count=1;
        if(invalid==3)nx::st<uint32_t>(addr(status)+0x288,2);
        if(invalid==4)nx::st<uint64_t>(addr(owner)+0x538,0);
        if(invalid==5)nx::st<uint64_t>(addr(status)+0x50,reinterpret_cast<uint64_t>("OtherMap"));
        if(invalid==6)nx::st<uint64_t>(addr(app)+0x6e0,0);
        if(invalid==7)nx::st<uint64_t>(addr(app)+0x358,0);
        if(invalid==8)nx::st<uint64_t>(addr(stage)+0x10,0);
        if(invalid==9)nx::st<uint64_t>(addr(stage)+0x10,reinterpret_cast<uint64_t>("Fld_OctForestBattle_OctMsn"));
        const auto before=cpu;const auto map=destination;
        assert(!consume()&&!std::memcmp(&before,&cpu,sizeof(cpu))&&destination==map&&queue_calls==0);
    }
    setup();finish(1);assert(nx::offline_octo_replay_request());throw_queue=true;
    const auto original=cpu;const auto map=destination;
    try{consume();assert(false);}catch(const std::runtime_error&){}
    assert(!std::memcmp(&original,&cpu,sizeof(cpu))&&destination==map);
    assert(!consume());
    setup();finish(1);assert(nx::offline_octo_replay_request());
    assert(!nx::offline_octo_replay_exit(cpu,addr(owner)+8,mode,lookup,queue));
    assert(nx::offline_octo_replay_service().request.owner==addr(owner));
    setup();assert(nx::offline_octo_replay_request());
    nx::offline_octo_round_record(addr(owner),E::Constructed);
    assert(!label());nx::offline_octo_round_record(addr(owner),E::Progress);
    assert(std::wcsstr(label(),L"F8"));assert(nx::offline_octo_replay_request());
    assert(std::wcsstr(label(),L"ARMED"));
    using S=nx::OfflineOctoSeriesPhase;
    for(unsigned selection=0;selection<3;++selection){
        setup();queue_state=0;
        for(unsigned i=0;i<selection;++i)assert(nx::offline_octo_series_request(true));
        const unsigned target=selection==0?1:selection==1?3:5;
        assert(rounds.series().target==target);
        assert(nx::offline_octo_series_request(false));
        assert(!nx::offline_octo_series_request(true)&&!nx::offline_octo_replay_request());
        for(unsigned i=0;i<target;++i){
            assert(rounds.series().phase==S::Playing&&rounds.series().completed==i);
            finish(i%2+1);finish(i%2+1); // Duplicate terminal callbacks cannot advance the series.
            assert(rounds.series().completed==i+1);
            wchar_t text[512];const auto card=nx::offline_octo_round_scorecard();
            assert(nx::format_offline_octo_round(text,512,card.current,nullptr,&card.score,&card.series));
            assert(std::wcsstr(text,L"Arena series"));
            const auto before=cpu;const auto previous_calls=queue_calls;
            if(i+1==target){
                assert(rounds.series().phase==S::Complete&&!consume());
                assert(queue_calls==previous_calls&&!std::memcmp(&before,&cpu,sizeof(cpu)));
            }else{
                assert(consume()&&queue_calls==previous_calls+1);
                assert(rounds.series().phase==S::AwaitingStart);
                nx::offline_octo_round_record(addr(owner),E::Destroyed);
                nx::offline_octo_round_record(addr(owner),E::Constructed);
                nx::offline_octo_round_record(addr(owner),E::Progress);
                assert(rounds.series().phase==S::Playing);
                app[0x34c]=0;
            }
        }
    }
    for(unsigned stop=0;stop<7;++stop){
        setup();queue_state=0;assert(nx::offline_octo_series_request(true));
        assert(nx::offline_octo_series_request(false));
        if(stop==0){finish(0);assert(rounds.series().phase==S::Stopped&&!consume());}
        if(stop==1){assert(nx::offline_octo_series_request(false));finish(1);assert(!consume());}
        if(stop==2){finish(1);assert(nx::offline_octo_series_request(false));assert(!consume());}
        if(stop==3){finish(1);queue_state=1;const auto previous=destination;
            assert(consume()&&rounds.series().phase==S::Stopped&&destination==previous);assert(!consume());}
        if(stop==4){nx::offline_octo_round_record(addr(owner),E::Constructed);
            assert(rounds.series().phase==S::Stopped);}
        if(stop==5){finish(1);assert(consume());nx::offline_octo_round_record(addr(owner),E::Constructed);
            nx::offline_octo_round_record(addr(owner),E::Constructed);assert(rounds.series().phase==S::Stopped);}
        if(stop==6){finish(1);assert(consume());assert(nx::offline_octo_series_request(false));
            nx::offline_octo_round_record(addr(owner),E::Constructed);
            nx::offline_octo_round_record(addr(owner),E::Progress);assert(rounds.series().phase==S::Stopped);}
    }
    setup();assert(nx::offline_octo_replay_request());assert(nx::offline_octo_series_request(false));
    assert(nx::offline_octo_series_request(false));finish(1);assert(!consume()); // No stale F8 after cancellation.
    setup();assert(nx::offline_octo_series_request(true));assert(nx::offline_octo_series_request(false));
    finish(1);throw_queue=true;try{consume();assert(false);}catch(const std::runtime_error&){}
    assert(rounds.series().phase==S::Stopped);
    setup();assert(nx::offline_octo_series_request(true));assert(nx::offline_octo_series_request(false));
    finish(1);cancel_lookup=true;const auto before_cancel=cpu;const auto map_cancel=destination;
    assert(!consume()&&queue_calls==0&&rounds.series().phase==S::Stopped);
    assert(destination==map_cancel&&!std::memcmp(&cpu,&before_cancel,sizeof(cpu)));
    for(unsigned i=0;i<100;++i){
        setup();
        std::thread replay([]{nx::offline_octo_replay_request();});
        std::thread series([]{assert(nx::offline_octo_series_request(false));});
        replay.join();series.join();
        assert(rounds.series().phase==S::Playing);
        assert(nx::offline_octo_replay_service().status==nx::OfflineOctoReplayStatus::None);
    }
    static_assert(nx::kOfflineOctoArenas.size()==7);
    for(const char* arena:nx::kOfflineOctoArenas){
        setup();queue_state=0;
        nx::st<uint64_t>(addr(status)+0x50,reinterpret_cast<uint64_t>(arena));
        nx::st<uint64_t>(addr(stage)+0x10,reinterpret_cast<uint64_t>(arena));
        assert(nx::offline_octo_series_request(true)&&nx::offline_octo_series_request(false));
        finish(1);assert(consume()&&queue_calls==1);
        assert(!std::strcmp(reinterpret_cast<const char*>(destination.data()),arena));
        assert(rounds.series().phase==S::AwaitingStart);
        assert(nx::offline_octo_arena(arena));
    }
    assert(!nx::offline_octo_arena(nullptr)&&!nx::offline_octo_arena("OtherMap"));
    assert(!nx::offline_octo_arena("Fld_OctForestBattle_OctMsnExtra"));
    assert(!nx::offline_octo_arena("Fld_OctShowdown_OctMsn")&&!nx::offline_octo_arena("Fld_OctBomb_OctMsn"));
    // Reject replay while SaveMgr indicates an in-flight save commit.
    {
        std::array<uint8_t,0x360> save_mgr{};
        uint64_t save_mgr_ptr=addr(save_mgr);
        nx::st<uint64_t>(NXB+0x2cfea98,addr(save_mgr_ptr));
        setup();queue_state=0;finish(1);assert(nx::offline_octo_replay_request());
        save_mgr[0x34c]=1;
        const auto before_save=cpu;const auto map_save=destination;
        assert(!consume()&&queue_calls==0&&destination==map_save&&!std::memcmp(&cpu,&before_save,sizeof(cpu)));
        setup();queue_state=0;finish(1);assert(nx::offline_octo_replay_request());
        save_mgr[0x34c]=0;
        assert(consume()&&queue_calls==1);
        nx::st<uint64_t>(NXB+0x2cfea98,0);
    }
    setup();_putenv_s("NX_OFFLINE_OCTO_LIFECYCLE","0");assert(!nx::offline_octo_replay_request());
    assert(!consume()&&queue_calls==0);
    std::puts("PASS finite 1/3/5-clear series, duplicate results, failure/cancel/busy/exception stops, reconstruction, original registry/queue, F8 regression and CPU/map rollback");
}
'''


def wsl(path):
    path = Path(path).resolve()
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('replay_patch', ROOT / 'v552/patch_offline_octo_replay.py')
    patch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patch)
    text = (args.generated / 'code_312.cpp').read_text()
    changed = patch.patch_text(text)
    assert patch.patch_text(changed) == changed
    assert changed.replace(patch.INCLUDE, '').replace(patch.ENTRY, '').replace(patch.ADAPTER, patch.ANCHOR) == text
    for malformed in [changed.replace(patch.ENTRY, ''), changed.replace(patch.ADAPTER, patch.ADAPTER * 2),
                      text.replace(patch.ANCHOR, patch.ANCHOR.replace('019F3F88', '019F3F08'))]:
        try:
            patch.patch_text(malformed)
        except ValueError:
            pass
        else:
            raise AssertionError('Modified or partial adapter accepted')
    original = (args.generated / 'code_529.cpp').read_text()
    bodies = []
    for name, digest in PINS.items():
        body = re.search(r'^void main_' + name + r'\(.*?^}\n', original, re.M | re.S)[0]
        assert hashlib.sha256(body.encode()).hexdigest() == digest, name
        bodies.append(body)
    subprocess.run(['powershell.exe', '-NoProfile', '-Command',
        "$p=Get-CimInstance Win32_Process | Where-Object { $_.Name -match 'sp2-v552|pipeline-native-driver' }; if($p){throw 'Game/driver active; refusing compilation'}"], check=True)
    with tempfile.TemporaryDirectory(prefix='sp2-replay-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temporary:
        source, binary = Path(temporary) / 'test.cpp', Path(temporary) / 'test.exe'
        source.write_text(SOURCE.replace('BODIES', '\n'.join(bodies)))
        result = subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'), wsl(source), '-o', wsl(binary)],
            capture_output=True, text=True)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        environment = {key: value for key, value in os.environ.items() if not key.startswith('NX_') and key != 'RECOMPLAUNCHER_DATA'}
        subprocess.run([str(binary)], env=environment, check=True)


if __name__ == '__main__':
    main()
