// Simulated IPC only. Never connects to a Discord account or starts the game.
#include <cassert>
#include <cstdarg>
#include <thread>
#include <cstdio>
#include <cstring>
#include "../../../runtime/src/discord_presence.cpp"
namespace nx {void log(const char*,...) {}}
using namespace nx::discord_presence;
void write_packet(HANDLE pipe,uint32_t op,std::string_view text,bool fragment=false){
    auto b=frame(op,text);DWORD n;
    if(fragment){
        assert(WriteFile(pipe,b.data(),3,&n,nullptr)&&n==3);Sleep(10);
        assert(WriteFile(pipe,b.data()+3,2,&n,nullptr)&&n==2);Sleep(10);
        assert(WriteFile(pipe,b.data()+5,DWORD(b.size()-5),&n,nullptr)&&n==b.size()-5);
    }else assert(WriteFile(pipe,b.data(),DWORD(b.size()),&n,nullptr)&&n==b.size());
}
std::string read_packet(HANDLE pipe,uint32_t expected){
    uint8_t h[8];DWORD n;
    assert(ReadFile(pipe,h,8,&n,nullptr)&&n==8);
    assert(word(h)==expected&&word(h+4)<=max_payload);
    std::string s(word(h+4),'\0');
    assert(ReadFile(pipe,s.data(),DWORD(s.size()),&n,nullptr)&&n==s.size());
    return s;
}
void session_test(unsigned scenario){
    std::wstring name=L"\\\\.\\pipe\\sp2-discord-fixture-"+std::to_wstring(GetCurrentProcessId());
    HANDLE server=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX,PIPE_TYPE_BYTE|PIPE_READMODE_BYTE|PIPE_WAIT,1,131072,131072,0,nullptr);
    assert(server!=INVALID_HANDLE_VALUE);
    stopping=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    client_id="123456789012345678";started=1700000000;running=true;
    std::thread mock([&]{
        assert(ConnectNamedPipe(server,nullptr)||GetLastError()==ERROR_PIPE_CONNECTED);
        auto hs=read_packet(server,0);
        assert(field(hs,"client_id")==client_id);
        if(scenario==2){
            uint8_t bad[8]={1,0,0,0,1,0,1,0};DWORD n;
            assert(WriteFile(server,bad,8,&n,nullptr));return;
        }
        if(scenario==3){write_packet(server,1,R"({"evt":"ERROR","data":{"message":"Bad app"}})");return;}
        std::string ping("ping\0payload",12);
        write_packet(server,3,ping,true);
        assert(read_packet(server,4)==ping);
        write_packet(server,1,R"({"cmd":"DISPATCH","evt":"READY","data":{"user":{"name":"fixture"}}})",true);
        auto activity=read_packet(server,1);
        assert(field(activity,"cmd")=="SET_ACTIVITY");
        assert(activity.find("Game running")!=std::string::npos);
        assert(activity.find("1700000000")!=std::string::npos);
        if(scenario==1)return; // Disconnect during an unacknowledged command.
        write_packet(server,1,"{\"nonce\":\""+field(activity,"nonce")+"\",\"cmd\":\"SET_ACTIVITY\"}");
        Sleep(20);
        SetEvent(stopping);
        auto cleared=read_packet(server,1);
        assert(cleared.find("\"activity\":null")!=std::string::npos);
    });
    HANDLE client=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
    assert(client!=INVALID_HANDLE_VALUE);
    const auto before=GetTickCount64();
    // Broken pipe is detected when the server handle is closed below.
    std::thread closer;
    if(scenario==1)closer=std::thread([&]{mock.join();DisconnectNamedPipe(server);});
    const bool ready=session(client);
    if(closer.joinable())closer.join();else mock.join();
    assert(ready==(scenario<2)&&GetTickCount64()-before<3000);
    CloseHandle(client);CloseHandle(server);CloseHandle(stopping);stopping=nullptr;
}
int main(){
    assert(std::string_view(default_client_id)=="1581938934848421910");
    assert(valid_client_id(default_client_id));
    assert(valid_client_id("123456789012345678")&&valid_client_id("18446744073709551615"));
    for(auto bad:{"","1","012345678901234567","18446744073709551616","12345678901234567x","123456789012345678901"})assert(!valid_client_id(bad));
    assert(field(R"({"data":{"evt":"READY"},"evt":"ERROR"})","evt")=="ERROR");
    assert(field(R"({"data":{"evt":"READY"}})","evt").empty());
    assert(field(R"({"evt":"READY","broken":")","evt").empty());
    assert(field(R"({ "evt" : "READY", "data": [true, {"a":"\u1234"}] })","evt")=="READY");
    auto bytes=frame(3,"abc");assert(word(bytes.data())==3&&word(bytes.data()+4)==3&&bytes.size()==11);
    assert(frame(1,std::string(max_payload+1,'x')).empty());
    _putenv_s("NX_DISCORD_PRESENCE","0");start();assert(!thread);
    _putenv_s("NX_DISCORD_PRESENCE","1");_putenv_s("NX_DISCORD_CLIENT_ID","invalid");start();assert(!thread);
    for(unsigned i=0;i<4;++i)session_test(i);
    puts("PASS config, bounds, top-level fields, fragmented frames, READY, ping/pong, PID/timestamp, clear, disconnect, oversize and error");
}
