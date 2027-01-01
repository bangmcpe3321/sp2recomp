#include "discord_presence.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>
#include <nx/runtime.h>
#include "discord_presence_protocol.h"
#include "platform.h"
namespace nx::discord_presence {
namespace {
std::atomic<bool> began{false},running{false};
std::mutex lifecycle;
HANDLE stopping=nullptr,thread=nullptr;
std::string client_id;
uint64_t started=0;

// Pipe I/O belongs only to this worker. Overlapped operations have deadlines
// and are canceled before their buffers/events leave scope.
bool transfer(HANDLE pipe,void* data,DWORD bytes,bool write,bool shutdown=false) {
    OVERLAPPED operation{};
    operation.hEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!operation.hEvent)return false;
    DWORD done=0;
    BOOL ok=write?WriteFile(pipe,data,bytes,&done,&operation):ReadFile(pipe,data,bytes,&done,&operation);
    if(!ok&&GetLastError()==ERROR_IO_PENDING){
        HANDLE events[]={stopping,operation.hEvent};
        DWORD wait=shutdown?WaitForSingleObject(operation.hEvent,150):WaitForMultipleObjects(2,events,FALSE,1000);
        if(wait!=(shutdown?WAIT_OBJECT_0:WAIT_OBJECT_0+1)){
            CancelIoEx(pipe,&operation);
            GetOverlappedResult(pipe,&operation,&done,TRUE);
            ok=FALSE;
        }else ok=GetOverlappedResult(pipe,&operation,&done,FALSE);
    }
    CloseHandle(operation.hEvent);
    return ok&&done==bytes;
}
bool send(HANDLE pipe,uint32_t op,std::string_view payload,bool shutdown=false){
    auto bytes=frame(op,payload);
    return !bytes.empty()&&transfer(pipe,bytes.data(),DWORD(bytes.size()),true,shutdown);
}
bool receive(HANDLE pipe,void* data,DWORD length){
    auto* bytes=static_cast<uint8_t*>(data);
    const auto deadline=GetTickCount64()+1000;
    DWORD position=0;
    while(position<length){
        if(GetTickCount64()>deadline)return false;
        DWORD available=0;
        if(!PeekNamedPipe(pipe,nullptr,0,nullptr,&available,nullptr))return false;
        DWORD chunk=std::min<DWORD>(length-position,available?available:1);
        if(!transfer(pipe,bytes+position,chunk,false))return false;
        position+=chunk;
    }
    return true;
}
bool read(HANDLE pipe,uint32_t& op,std::string& payload){
    uint8_t header[8];
    if(!receive(pipe,header,8))return false;
    op=word(header);
    uint32_t length=word(header+4);
    if(op>4||length>max_payload)return false;
    payload.resize(length);
    return receive(pipe,payload.data(),length);
}
HANDLE connect_pipe(){
    for(unsigned i=0;i<10;++i){
        if(WaitForSingleObject(stopping,0)==WAIT_OBJECT_0)break;
        std::wstring name=L"\\\\.\\pipe\\discord-ipc-"+std::to_wstring(i);
        HANDLE pipe=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr);
        if(pipe!=INVALID_HANDLE_VALUE)return pipe;
    }
    return INVALID_HANDLE_VALUE;
}
bool session(HANDLE pipe){
    if(!send(pipe,0,"{\"v\":1,\"client_id\":\""+client_id+"\"}"))return false;
    bool ready=false,announced=false,last_running=false;
    std::string pending;
    uint64_t nonce=0,last_send=0;
    const auto connected=GetTickCount64();
    while(WaitForSingleObject(stopping,100)==WAIT_TIMEOUT){
        const auto now=GetTickCount64();
        DWORD available=0;
        if(!PeekNamedPipe(pipe,nullptr,0,nullptr,&available,nullptr))break;
        if(available){
            uint32_t op;std::string payload;
            if(!read(pipe,op,payload)||op==2)break;
            if(op==3){if(!send(pipe,4,payload))break;}
            else if(op==1){
                if(field(payload,"evt")=="ERROR")break;
                if(!ready&&field(payload,"evt")=="READY"&&field(payload,"cmd")=="DISPATCH")ready=true;
                if(!pending.empty()&&field(payload,"nonce")==pending)pending.clear();
            }else if(op!=4)break;
        }
        if(!ready){if(now-connected>5000)break;continue;}
        if(!pending.empty()){if(now-last_send>5000)break;continue;}
        const bool active=running.load(std::memory_order_relaxed);
        if(!announced||(active!=last_running&&now-last_send>=15000)){
            ++nonce;
            if(!send(pipe,1,activity(GetCurrentProcessId(),started,nonce,active)))break;
            pending=std::to_string(nonce);last_send=now;last_running=active;announced=true;
        }
    }
    if(ready&&WaitForSingleObject(stopping,0)==WAIT_OBJECT_0)
        send(pipe,1,activity(GetCurrentProcessId(),started,++nonce,false,true),true);
    return ready;
}
DWORD WINAPI worker(void*){
    unsigned reports=0;
    while(WaitForSingleObject(stopping,0)==WAIT_TIMEOUT){
        HANDLE pipe=connect_pipe();
        if(pipe!=INVALID_HANDLE_VALUE){
            try { session(pipe); }
            catch(...) {
                CloseHandle(pipe);
                nx::log("Discord presence: background worker disabled after a local error.");
                return 0;
            }
            CloseHandle(pipe);
        }
        if(WaitForSingleObject(stopping,5000)!=WAIT_TIMEOUT)break;
        if(++reports==1)nx::log("Discord presence: background connection available when Discord desktop is running.");
    }
    return 0;
}
}
void start(){
    std::lock_guard lock(lifecycle);
    const char* enabled=std::getenv("NX_DISCORD_PRESENCE");
    if(!enabled||std::string_view(enabled)!="1"||began.exchange(true))return;
    const char* id=std::getenv("NX_DISCORD_CLIENT_ID");
    const std::string_view value=id?id:default_client_id;
    if(!valid_client_id(value)){
        nx::log("Discord presence: disabled; a valid public application ID is required.");
        return;
    }
    try {client_id=value;}
    catch(...) {return;}
    started=uint64_t(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
    stopping=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if(!stopping)return;
    thread=CreateThread(nullptr,128*1024,worker,nullptr,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr);
    if(!thread){CloseHandle(stopping);stopping=nullptr;}
}
void presented(){
    if(began.load(std::memory_order_relaxed))running.store(true,std::memory_order_relaxed);
}
void stop(){
    std::lock_guard lock(lifecycle);
    if(!thread)return;
    SetEvent(stopping);
    if(WaitForSingleObject(thread,1500)==WAIT_OBJECT_0){
        CloseHandle(thread);thread=nullptr;
        CloseHandle(stopping);stopping=nullptr;
    }
    // If Windows delays cancellation, leave worker-owned state alive until
    // process exit. Never delay the game's exit indefinitely.
}
}
#endif
