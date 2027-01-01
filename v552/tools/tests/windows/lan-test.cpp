// Runs only synthetic loopback UDP. No emulator startup, console or game assets.
#include <winsock2.h>
#include <nx/runtime.h>
#include "lan.h"
#include "ipc.h"
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <thread>

namespace nx {
std::map<uint32_t,std::shared_ptr<KObject>> kernelObjects;
std::atomic<unsigned> inputNotifications{};
uint32_t handle_add(std::shared_ptr<KObject> object){static uint32_t next=100;kernelObjects[next]=std::move(object);return next++;}
void handle_close(uint32_t h){kernelObjects.erase(h);}
void notify_all(){++inputNotifications;}
uint64_t find_symbol(const char* name){
    assert(std::string(name)=="_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE");
    return 1;
}
void call(CPU& c,uint64_t target){
    assert(target==1 && c.x[2]==1 && c.x[3]==1 && kernelObjects.contains(uint32_t(c.x[1])));
    st<uint32_t>(c.x[0],uint32_t(c.x[1]));
}
namespace lan {
std::string errorText;
unsigned errorDialogs=0;
int injectBindError=0;
void test_error_dialog(const char* text){errorText=text;++errorDialogs;}
int test_bind_socket(SOCKET socket,const sockaddr* address,int size){
    if(injectBindError){WSASetLastError(injectBindError);return SOCKET_ERROR;}
    if(ntohs(reinterpret_cast<const sockaddr_in*>(address)->sin_port)==49152){
        WSASetLastError(WSAEACCES);
        return SOCKET_ERROR;
    }
    return bind(socket,address,size);
}
}
std::map<std::string,ServiceFactory> serviceFactories;
void register_service(const std::string& name, ServiceFactory f) { serviceFactories[name]=std::move(f); }
uint32_t Service::handle(IpcCtx& ctx) { return cmds.at(ctx.cmd)(ctx); }
std::map<std::string,HleFn>& hooks() { static std::map<std::string,HleFn> h; return h; }
HleRegistrar::HleRegistrar(const char* name,HleFn fn) { hooks()[name]=fn; }
void log(const char* format,...) {
    va_list args; va_start(args,format); vprintf(format,args); puts(""); va_end(args);
}
struct Addr { uint8_t len=16, family=2; uint16_t port=0; uint32_t ip=0; uint8_t pad[8]{}; };
struct Event { int fd; short events,revents; };
struct Fixture {
    Addr a,b,from,to;
    uint32_t size=16,ip=0,mask=0,yes=1;
    Event poll[2]{};
    char data[10]="test", received[10]{};
    uint8_t random[64]{}, random2[64]{};
    uint32_t errorVariant[3]{};
    struct { uint32_t fd=0,pad=0,ip=0; uint16_t port=0; } socketObject;
    struct { uint32_t ip=0; uint16_t port=0; } sourceAddress;
    uint32_t receiveObject[4]{};
    uint64_t actualCount=0;
    alignas(16) uint8_t guestStack[1024]{};
    uint32_t inputParameter[2]{}, inputObject[3]{};
    uint8_t inputEvent[32]{};
    uint64_t inputBuffer[5]{};
    uint8_t inputData[2048]{};
} f;
VmInfo vm_query(uint64_t) { return {uint64_t(&f),sizeof f,kMemHeap,3}; }
int invoke(const char* name,std::initializer_list<uint64_t> args={}) {
    CPU c{};
    std::copy(args.begin(),args.end(),c.x);
    hooks().at(std::string("_ZN2nn")+name)(c);
    return int(c.x[0]);
}
}
using namespace nx;
#ifdef NX_LAN_GUEST_FIXTURE
constexpr uint64_t NXB=nx::kModuleBase;
void main_01B06B80(nx::CPU& c){std::memset(reinterpret_cast<void*>(c.x[0]),int(c.x[1]),size_t(c.x[2]));}
void main_01B07A90(nx::CPU& c){nx::hooks().at("_ZN2nn6socket8RecvFromEiPvmiP8sockaddrPj")(c);}
void main_01B07AA0(nx::CPU& c){nx::hooks().at("_ZN2nn6socket10GetSockOptEiiiPvPj")(c);}
void main_01B07AB0(nx::CPU& c){nx::hooks().at("_ZN2nn6socket12GetLastErrnoEv")(c);}
void main_01B07A00(nx::CPU& c){c.x[0]=ntohl(uint32_t(c.x[0]));}
void main_01B07A20(nx::CPU& c){c.x[0]=ntohs(uint16_t(c.x[0]));}
#include "guest-receive.inc"
#include "guest-input-getters.inc"
int actualGuestReceive(uint64_t fd){
    f.receiveObject[3]=uint32_t(fd);
    nx::CPU cpu{};
    cpu.x[0]=uint64_t(f.receiveObject);cpu.x[1]=uint64_t(f.received);
    cpu.x[2]=sizeof f.received;cpu.x[4]=uint64_t(&f.actualCount);cpu.x[5]=1;
    cpu.x[31]=uint64_t(f.guestStack+sizeof f.guestStack);
    main_015FCF5C(cpu);
    return int(cpu.x[0]);
}
#endif
int main() {
    const char* mode="4nifm19SetLocalNetworkModeEb";
    const char* sock="6socket6SocketEiii";
    const char* closeFd="6socket5CloseEi";
    const char* bindFd="6socket4BindEiPK8sockaddrj";
    const char* name="6socket11GetSockNameEiP8sockaddrPj";
    const char* sendTo="6socket6SendToEiPKvmiPK8sockaddrj";
    const char* recvFrom="6socket8RecvFromEiPvmiP8sockaddrPj";
    const char* poll="6socket4PollEP6pollfdmi";
    const char* err="6socket12GetLastErrnoEv";
    auto before=hooks();
    const char* invalidPeers[]={nullptr,"","invalid","203.0.113.1","255.255.255.255"};
    for (const char* bad:invalidPeers) {
        lan::install(bad);
        assert(hooks()==before);
    }
    lan::install("127.0.0.1");
    const char* inputOpen="5audio11OpenAudioInEPNS0_7AudioInEPNS_2os11SystemEventEPKcRKNS0_16AudioInParameterE";
    const char* inputStart="5audio12StartAudioInEPNS0_7AudioInE";
    const char* inputStop="5audio11StopAudioInEPNS0_7AudioInE";
    const char* inputClose="5audio12CloseAudioInEPNS0_7AudioInE";
    const char* inputAppend="5audio19AppendAudioInBufferEPNS0_7AudioInEPNS0_13AudioInBufferE";
    const char* inputReleased="5audio24GetReleasedAudioInBufferEPNS0_7AudioInE";
    auto object=uint64_t(f.inputObject),event=uint64_t(f.inputEvent),param=uint64_t(f.inputParameter),buffer=uint64_t(f.inputBuffer);
    invoke("5audio26InitializeAudioInParameterEPNS0_16AudioInParameterE",{param});
    assert(f.inputParameter[0]==0 && f.inputParameter[1]==0xbabe0000);
    assert(invoke(inputOpen,{1,event,0,param})!=0);
    assert(invoke(inputOpen,{object,event,0,param})==0);
    assert(f.inputObject[0]==48000 && f.inputObject[1]==2 && f.inputObject[2]==2);
#ifdef NX_LAN_GUEST_FIXTURE
    CPU metadata{};metadata.x[0]=object;input_fixture::sdk_00186118(metadata);assert(metadata.x[0]==48000);
    metadata.x[0]=object;input_fixture::sdk_00186120(metadata);assert(metadata.x[0]==2);
    metadata.x[0]=object;input_fixture::sdk_00186128(metadata);assert(metadata.x[0]==2);
    auto sdkTable=VirtualAlloc(reinterpret_cast<void*>(input_fixture::NXB+0x770000),65536,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(sdkTable==reinterpret_cast<void*>(input_fixture::NXB+0x770000));
    memcpy(reinterpret_cast<void*>(input_fixture::NXB+0x774200),input_fixture::sampleSizes,sizeof input_fixture::sampleSizes);
    input_fixture::sdk_00177F04(metadata);assert(metadata.x[0]==2);
    assert(VirtualFree(sdkTable,0,MEM_RELEASE));
    puts("PASS: actual SDK audio-input getters and GetSampleByteSize accept PCM16");
#endif
    assert(invoke(inputOpen,{object,event,0,param})!=0);
    f.inputBuffer[1]=uint64_t(f.inputData);f.inputBuffer[2]=2048;f.inputBuffer[3]=1920;
    memset(f.inputData,0xaa,sizeof f.inputData);
    assert(invoke(inputAppend,{object,buffer})==0);
    assert(invoke(inputAppend,{object,buffer})!=0);
    Sleep(15);
    assert(f.inputData[0]==0xaa && invoke(inputReleased,{object})==0);
    assert(invoke(inputStart,{object})==0);
    uint64_t returned=0;
    for(int i=0;i<100&&!returned;i++){Sleep(2);returned=uint32_t(invoke(inputReleased,{object}));}
    // The existing invoke helper returns int, so compare the low guest address.
    assert(returned==uint32_t(buffer));
    assert(inputNotifications.load()>0);
    for(unsigned i=0;i<sizeof f.inputData;i++)assert(f.inputData[i]==(i<1920?0:0xaa));
    f.inputBuffer[3]=2049;
    assert(invoke(inputAppend,{object,buffer})!=0);
    f.inputBuffer[3]=1920;
    assert(invoke(inputAppend,{object,buffer})==0);
    assert(invoke(inputStop,{object})==0);
    assert(uint32_t(invoke(inputReleased,{object}))==uint32_t(buffer));
    memset(f.inputData,0xbb,sizeof f.inputData);
    assert(invoke(inputAppend,{object,buffer})==0);
    assert(invoke(inputClose,{object})==0);
    Sleep(15);
    assert(f.inputData[0]==0xbb && invoke(inputReleased,{object})==0 && invoke(inputStart,{object})!=0);
    handle_close(ld<uint32_t>(event));
    puts("PASS: paced silent input metadata, event attachment, buffers, stop and close");
    f.errorVariant[0]=1;f.errorVariant[1]=0x1234;
    assert(invoke("3err9ShowErrorERKNS0_18ErrorResultVariantE",{uint64_t(f.errorVariant)})==0);
    assert(lan::errorDialogs==1 && lan::errorText.find("0x00001234")!=std::string::npos);
    f.errorVariant[0]=2;f.errorVariant[1]=0x12345678;f.errorVariant[2]=0xabcdef01;
    assert(invoke("3err9ShowErrorERKNS0_18ErrorResultVariantE",{uint64_t(f.errorVariant)})==0);
    assert(lan::errorText.find("0xabcdef0112345678")!=std::string::npos);
    assert(invoke("3err9ShowErrorERKNS0_18ErrorResultVariantE",{1})==0);
    assert(lan::errorText.find("unreadable")!=std::string::npos);
    assert(invoke("3err9ShowErrorENS_6ResultE",{0x4567})==0);
    assert(lan::errorText.find("0x00004567")!=std::string::npos);
    assert(invoke("3err9ShowErrorENS0_9ErrorCodeE",{0x9988776655443322})==0);
    assert(lan::errorText.find("0x9988776655443322")!=std::string::npos);
    assert(invoke("3err9ShowErrorENS0_9ErrorCodeE",{0x0000000600000a3a})==0);
    assert(lan::errorText.find("2618-0006")!=std::string::npos);
    auto randomService=serviceFactories.at("csrng")();
    IpcCtx ctx{};
    ctx.b.push_back({uint64_t(f.random),sizeof f.random});
    assert(randomService->handle(ctx)==0);
    ctx.b[0]={uint64_t(f.random2),sizeof f.random2};
    assert(randomService->handle(ctx)==0);
    assert(memcmp(f.random,f.random2,64)!=0);
    uint8_t zero[64]{};
    assert(memcmp(f.random,zero,64)!=0);
    ctx.b[0]={1,64};
    assert(randomService->handle(ctx)!=0);
    ctx.b[0]={uint64_t(f.random),UINT64_MAX};
    assert(randomService->handle(ctx)!=0);
    assert(invoke(sock,{2,2,0})==-1 && invoke(err)==100);
    assert(invoke(mode,{1})==0);
    assert(invoke("4nifm18IsNetworkAvailableEv")==1);
    assert(invoke("4nifm22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_",{uint64_t(&f.ip),uint64_t(&f.mask)})==0);
    assert(f.ip==htonl(INADDR_LOOPBACK) && f.mask==htonl(0xff000000));
    assert(invoke(sock,{2,1,6})==-1);
    uint64_t a=invoke(sock,{2,2,0}), b=invoke(sock,{2,2,17});
    assert(a!=b && a<100 && b<100);
    assert(invoke(bindFd,{a,1,16})==-1 && invoke(err)==14);
    assert(invoke(bindFd,{a,uint64_t(&f.a),16})==0);
    assert(invoke(bindFd,{b,uint64_t(&f.b),16})==0);
    assert(invoke(name,{a,uint64_t(&f.a),uint64_t(&f.size)})==0);
    assert(invoke(name,{b,uint64_t(&f.b),uint64_t(&f.size)})==0);
    assert(f.a.ip==f.ip && f.b.ip==f.ip && f.a.port!=f.b.port);
    assert(invoke("6socket5FcntlEiiz",{b,4,4})==0);
    assert(invoke("6socket5FcntlEiiz",{b,3})==4);
    assert(invoke("6socket10SetSockOptEiiiPKvj",{a,0xffff,0x20,uint64_t(&f.yes),4})==0);
    auto receive=[&](uint64_t flag) {
        return invoke(recvFrom,{b,uint64_t(f.received),10,flag,uint64_t(&f.from),uint64_t(&f.size)});
    };
    assert(receive(0)==-1 && invoke(err)==11);
#ifdef NX_LAN_GUEST_FIXTURE
    auto stats=VirtualAlloc(reinterpret_cast<void*>(NXB+0x2e70000),65536,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(stats==reinterpret_cast<void*>(NXB+0x2e70000));
    auto realErrno=hooks().at("_ZN2nn6socket12GetLastErrnoEv");
    hooks()["_ZN2nn6socket12GetLastErrnoEv"]=[](CPU& c){c.x[0]=35;};
    assert(actualGuestReceive(b)==1); // Old mapping takes the game's failure path.
    hooks()["_ZN2nn6socket12GetLastErrnoEv"]=realErrno;
    assert(actualGuestReceive(b)==2); // Correct mapping takes its retry path.
    puts("PASS: actual v5.5.2 receive wrapper rejects errno 35 and retries errno 11");
#endif
    f.poll[0]={int(b),1,0};
    assert(invoke(poll,{uint64_t(f.poll),1,10})==0);
    assert(invoke(poll,{uint64_t(f.poll),65,0})==-1);
    // A different loopback source must be discarded even on MSG_PEEK.
    SOCKET other=socket(AF_INET,SOCK_DGRAM,0);
    assert(other!=INVALID_SOCKET);
    sockaddr_in src{},dest{};
    src.sin_family=dest.sin_family=AF_INET;
    src.sin_addr.s_addr=htonl(0x7f000002);
    dest.sin_addr.s_addr=f.ip;
    dest.sin_port=f.b.port;
    assert(bind(other,reinterpret_cast<sockaddr*>(&src),sizeof src)==0);
    assert(sendto(other,"skip",4,0,reinterpret_cast<sockaddr*>(&dest),sizeof dest)==4);
    assert(invoke(poll,{uint64_t(f.poll),1,500})==1);
    assert(receive(2)==-1 && invoke(err)==11 && f.received[0]==0 && f.from.ip==0);
    assert(invoke(poll,{uint64_t(f.poll),1,0})==0);
    closesocket(other);
    f.to=f.b;
    auto deliver=[&](uint64_t n) { return invoke(sendTo,{a,uint64_t(f.data),n,0,uint64_t(&f.to),16}); };
    f.to.ip=htonl(0x7f000002);
    assert(deliver(4)==-1 && invoke(err)==13);
    assert(deliver(65508)==-1);
    f.to.ip=INADDR_BROADCAST;
    assert(deliver(4)==4);
#ifdef NX_LAN_GUEST_FIXTURE
    assert(actualGuestReceive(b)==0 && f.actualCount==4);
    assert(!memcmp(f.received,"test",4));
    assert(actualGuestReceive(b)==2);
    assert(deliver(4)==4);
    assert(VirtualFree(stats,0,MEM_RELEASE));
#endif
    assert(invoke(poll,{uint64_t(f.poll),1,500})==1 && f.poll[0].revents==1);
    assert(receive(2)==4 && receive(0)==4 && !memcmp(f.received,"test",4));
    assert(f.from.ip==f.ip && f.from.port==f.a.port && f.from.family==2);
    assert(invoke("6socket7ConnectEiPK8sockaddrj",{b,uint64_t(&f.a),16})==0);
    assert(invoke("6socket4SendEiPKvmi",{b,uint64_t(f.data),4,0})==4);
    assert(invoke("6socket4RecvEiPvmi",{a,uint64_t(f.received),2,0x80})==2);
    assert(invoke(closeFd,{b})==0 && invoke(closeFd,{b})==-1);
    assert(invoke(poll,{uint64_t(f.poll),1,50})==1 && f.poll[0].revents==32);
    std::thread waiter([&] {
        assert(invoke("6socket4RecvEiPvmi",{a,uint64_t(f.received),4,0})==-1 && invoke(err)==9);
    });
    Sleep(50);
    assert(invoke(closeFd,{a})==0);
    waiter.join();
    // Inject the observed UDP 49152 denial. Ordinary callers must still
    // receive EACCES. Only the verified v5.5.2 wrapper can choose an OS port.
    uint64_t reserved=invoke(sock,{2,2,0});
    f.to.ip=f.ip; f.to.port=htons(49152);
    const std::pair<int,int> mappings[]={{WSAEWOULDBLOCK,11},{WSAEADDRINUSE,98},{WSAENETDOWN,100},
        {WSAENETUNREACH,101},{WSAECONNRESET,104},{WSAETIMEDOUT,110},{WSAECONNREFUSED,111}};
    for(auto [host,guest]:mappings){
        lan::injectBindError=host;
        assert(invoke(bindFd,{reserved,uint64_t(&f.to),16})==-1 && invoke(err)==guest);
    }
    lan::injectBindError=0;
    assert(invoke(bindFd,{reserved,uint64_t(&f.to),16})==-1 && invoke(err)==13);
    f.sourceAddress.ip=ntohl(f.ip); f.sourceAddress.port=49152;
    f.socketObject.fd=uint32_t(reserved); f.socketObject.ip=ntohl(f.ip); f.socketObject.port=49152;
    CPU bindContext{};
    bindContext.x[0]=reserved; bindContext.x[1]=uint64_t(&f.to); bindContext.x[2]=16;
    bindContext.x[20]=reserved; bindContext.x[21]=uint64_t(&f.sourceAddress);
    bindContext.x[22]=uint64_t(&f.socketObject); bindContext.x[30]=kModuleBase+0x1a63f4c;
    bindContext.x[30]-=4;
    hooks().at(std::string("_ZN2nn")+bindFd)(bindContext);
    assert(bindContext.x[0]==uint64_t(-1) && f.sourceAddress.port==49152 && f.socketObject.port==49152);
    bindContext.x[0]=reserved;bindContext.x[30]+=4;
    hooks().at(std::string("_ZN2nn")+bindFd)(bindContext);
    assert(bindContext.x[0]==0);
    assert(f.sourceAddress.port!=49152 && f.socketObject.port==f.sourceAddress.port);
    assert(f.to.port==htons(f.sourceAddress.port));
    f.size=16;
    assert(invoke(name,{reserved,uint64_t(&f.from),uint64_t(&f.size)})==0 && f.from.port==f.to.port);
    assert(invoke(closeFd,{reserved})==0);
    for(int i=0;i<64;i++) assert(invoke(sock,{2,2,0})>0);
    assert(invoke(sock,{2,2,0})==-1 && invoke(err)==24);
    assert(invoke(mode,{0})==0 && invoke("4nifm18IsNetworkAvailableEv")==0);
    assert(invoke(mode,{1})==0 && invoke(sock,{2,2,0})>0);
    assert(invoke("6socket8FinalizeEv")==0);
    puts("PASS: v5.5.2 LAN guest API and UDP loopback");
}
