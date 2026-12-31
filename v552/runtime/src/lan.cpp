#include "lan.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include <nx/runtime.h>
#include "ipc.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <cstdio>

namespace nx::lan {
#ifdef NX_LAN_TEST
void test_error_dialog(const char* text);
int test_bind_socket(SOCKET socket,const sockaddr* address,int size);
#endif
namespace {
// The v5.5.2 imports use the old BSD ABI, not the enum-based socket wrappers
// in hle_net.cpp. Never pass a Windows SOCKET or WSAPOLLFD to the guest.
struct Address {
    uint8_t len, family;
    uint16_t port;
    uint32_t ip;
    uint8_t pad[8];
};
struct PollFd { int32_t fd; int16_t events, returned; };
static_assert(sizeof(Address)==16 && sizeof(PollFd)==8);
constexpr int maxSockets=64, maxPacket=65507;
constexpr uint32_t noNetwork=(3400u<<9)|110u;
constexpr int badFd=9, denied=13, fault=14, invalid=22, wouldBlock=11, netDown=100;
thread_local int lastError=0;
uint32_t localIp=0, peerIp=0, mask=0; // network byte order
std::atomic<bool> active{false};
std::atomic<unsigned> tx{}, rx{}, drops{}, discovery{};
std::atomic<unsigned> errors{}, waits{}, pollCalls{};
std::mutex tableLock;

bool privateIp(uint32_t ip) {
    uint32_t n=ntohl(ip);
    uint32_t a=n>>24, b=(n>>16)&0xff;
    return a==10 || (a==172 && b>=16 && b<=31) || (a==192 && b==168) ||
           a==26 || (a==100 && b>=64 && b<=127);
}

bool configure(const char* text) {
    if (InetPtonA(AF_INET,text,&peerIp)!=1) return false;
    if (peerIp==htonl(INADDR_LOOPBACK)) {
        localIp=peerIp;
        mask=htonl(0xff000000);
        return true;
    }
    if (!privateIp(peerIp)) return false;
    MIB_IPFORWARDROW route{};
    if (GetBestRoute(peerIp,0,&route)!=NO_ERROR || route.dwForwardType!=MIB_IPROUTE_TYPE_DIRECT) return false;
    ULONG size=0;
    if (GetIpAddrTable(nullptr,&size,FALSE)!=ERROR_INSUFFICIENT_BUFFER || size>1024*1024) return false;
    std::vector<unsigned char> bytes(size);
    auto* table=reinterpret_cast<MIB_IPADDRTABLE*>(bytes.data());
    if (GetIpAddrTable(table,&size,FALSE)!=NO_ERROR) return false;
    for (DWORD i=0;i<table->dwNumEntries;i++) {
        auto& row=table->table[i];
        if (row.dwAddr==peerIp) return false;
        if (row.dwIndex!=route.dwForwardIfIndex || !privateIp(row.dwAddr) || !row.dwMask ||
            ((peerIp^row.dwAddr)&row.dwMask) || !(peerIp&~row.dwMask) ||
            (peerIp|row.dwMask)==INADDR_BROADCAST) continue;
        localIp=row.dwAddr;
        mask=row.dwMask;
    }
    return localIp!=0;
}

bool region(uint64_t p, uint64_t n, unsigned access) {
    if (!n) return true;
    if (!p || p>UINT64_MAX-n) return false;
    auto r=vm_query(p);
    return (r.perm&access)==access && p>=r.addr && n<=r.size && p-r.addr<=r.size-n;
}

template<class T> bool readAt(uint64_t p, T& out) {
    if (!region(p,sizeof out,1)) return false;
    std::memcpy(&out,reinterpret_cast<void*>(p),sizeof out);
    return true;
}
template<class T> bool writeAt(uint64_t p, const T& value) {
    if (!region(p,sizeof value,2)) return false;
    std::memcpy(reinterpret_cast<void*>(p),&value,sizeof value);
    return true;
}
void fail(CPU& c, int error) {
    if (error!=wouldBlock && errors.fetch_add(1)<32)
        log("lan: API failure errno=%d x0=%llx x1=%llx x2=%llx x3=%llx lr=%llx",
            error,(unsigned long long)c.x[0],(unsigned long long)c.x[1],
            (unsigned long long)c.x[2],(unsigned long long)c.x[3],(unsigned long long)c.x[30]);
    lastError=error;
    c.x[0]=uint64_t(-1);
}
void hostError(CPU& c,int e) {
    // v5.5.2's raw socket overloads expose the C errno numbers. In particular,
    // main+15fd068 compares EAGAIN with 11 and ENETDOWN with 100.
    int error=5;
    switch(e) {
        case WSAEINTR: case WSA_OPERATION_ABORTED: error=4;break;
        case WSAEBADF: error=9;break;
        case WSAEACCES: error=13;break;
        case WSAEFAULT: error=14;break;
        case WSAEINVAL: error=22;break;
        case WSAEMFILE: error=24;break;
        case WSAEWOULDBLOCK: error=11;break;
        case WSAEINPROGRESS: error=115;break;
        case WSAEALREADY: error=114;break;
        case WSAENOTSOCK: error=88;break;
        case WSAEDESTADDRREQ: error=89;break;
        case WSAEMSGSIZE: error=90;break;
        case WSAEPROTOTYPE: error=91;break;
        case WSAENOPROTOOPT: error=92;break;
        case WSAEPROTONOSUPPORT: error=93;break;
        case WSAESOCKTNOSUPPORT: error=94;break;
        case WSAEOPNOTSUPP: error=95;break;
        case WSAEPFNOSUPPORT: error=96;break;
        case WSAEAFNOSUPPORT: error=97;break;
        case WSAEADDRINUSE: error=98;break;
        case WSAEADDRNOTAVAIL: error=99;break;
        case WSAENETDOWN: error=100;break;
        case WSAENETUNREACH: error=101;break;
        case WSAENETRESET: error=102;break;
        case WSAECONNABORTED: error=103;break;
        case WSAECONNRESET: error=104;break;
        case WSAENOBUFS: error=105;break;
        case WSAEISCONN: error=106;break;
        case WSAENOTCONN: error=107;break;
        case WSAESHUTDOWN: error=108;break;
        case WSAETOOMANYREFS: error=109;break;
        case WSAETIMEDOUT: error=110;break;
        case WSAECONNREFUSED: error=111;break;
        case WSAEHOSTDOWN: error=112;break;
        case WSAEHOSTUNREACH: error=113;break;
    }
    fail(c,error);
}
void unsupported(CPU& c) { fail(c,95); }
void success(CPU& c) { c.x[0]=0; }
void available(CPU& c) { c.x[0]=active.load(); }
void result(CPU& c) { c.x[0]=active ? 0 : noNetwork; }
void ipConfig(CPU& c) {
    if (!active) { c.x[0]=noNetwork; return; }
    const uint32_t values[]={localIp,mask,0,0,0};
    for (int i=0;i<5;i++) if (c.x[i] && !region(c.x[i],4,2)) { c.x[0]=noNetwork; return; }
    for (int i=0;i<5;i++) if (c.x[i]) writeAt(c.x[i],values[i]);
    success(c);
}
void primaryIp(CPU& c) { c.x[0]=active && writeAt(c.x[0],localIp) ? 0 : noNetwork; }

struct RandomService final : Service {
    RandomService():Service("csrng") {
        cmds[0]=[](IpcCtx& ctx)->uint32_t {
            const auto b=ctx.out_buf(0);
            if (b.size>ULONG_MAX || !region(b.addr,b.size,2)) return (1u<<9)|110u;
            if (b.size && BCryptGenRandom(nullptr,reinterpret_cast<PUCHAR>(b.addr),
                                          ULONG(b.size),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
                return (1u<<9)|110u;
            static std::atomic<unsigned> calls{};
            if (calls.fetch_add(1)<8) log("lan: csrng supplied %llu bytes",(unsigned long long)b.size);
            return 0;
        };
    }
};

void showError(CPU& c, unsigned state, uint64_t value, bool valid=true) {
    char message[384]{};
    if(!valid)
        std::snprintf(message,sizeof message,"The game requested an error dialog with unreadable error data.\nSee game.log for details.");
    else if(state==1)
        std::snprintf(message,sizeof message,"Splatoon 2 reported error %04u-%04u (Result 0x%08x).\n\nThe LAN operation failed. Close this dialog to return control to the game.",
            2000u+(unsigned(value)&511u),(unsigned(value)>>9)&8191u,unsigned(value));
    else
        std::snprintf(message,sizeof message,"Splatoon 2 reported error %04u-%04u (ErrorCode 0x%016llx, state %u).\n\nThe LAN operation failed. Close this dialog to return control to the game.",
            unsigned(value),unsigned(value>>32),(unsigned long long)value,state);
    log("lan: game error state=%u value=%llx valid=%d lr=%llx",state,(unsigned long long)value,int(valid),(unsigned long long)c.x[30]);
#ifdef NX_LAN_TEST
    test_error_dialog(message);
#else
    MessageBoxA(nullptr,message,"Splatoon 2 - LAN error",MB_OK|MB_ICONERROR|MB_SETFOREGROUND|MB_TASKMODAL);
#endif
    c.x[0]=0; // ShowError returns void.
}

void showErrorVariant(CPU& c) {
    // v5.5.2 SDK 10fc80/10fc94 and 10fcd0/10fcd8/10fce0 confirm
    // a 32-bit state at +0 followed by Result/ErrorCode at unaligned +4.
    uint32_t state=0;
    uint64_t value=0;
    const uint64_t ptr=c.x[0];
    bool valid=readAt(ptr,state) && ptr<=UINT64_MAX-4;
    if(valid && state==1) {
        uint32_t result=0;
        valid=readAt(ptr+4,result);
        value=result;
    } else if(valid && state==2) valid=readAt(ptr+4,value);
    else valid=false;
    showError(c,state,value,valid);
}

struct Endpoint {
    SOCKET handle=INVALID_SOCKET;
    std::atomic<bool> closed{false}, nonblocking{false};
    std::atomic<bool> broadcast{false};
    std::mutex io;
    bool bound=false;
    int fd=0;
    ~Endpoint() { if (handle!=INVALID_SOCKET) closesocket(handle); }
};
using Ref=std::shared_ptr<Endpoint>;
std::array<Ref,maxSockets> sockets;
int nextId=3;

void setMode(CPU& c) {
    std::lock_guard guard(tableLock);
    bool enable=bool(c.x[0]&1);
    active=enable;
    if (!enable) for (auto& s:sockets) if (s) { s->closed=true; s.reset(); }
    log("lan: local mode %s tx=%u rx=%u discovery=%u filtered=%u",enable?"on":"off",
        tx.load(),rx.load(),discovery.load(),drops.load());
    success(c);
}
void finalize(CPU& c) { c.x[0]=0; setMode(c); }
Ref lookup(int fd) {
    std::lock_guard guard(tableLock);
    for (auto& s:sockets) if (s && s->fd==fd) return s;
    return {};
}
Ref endpoint(CPU& c) {
    auto s=lookup(int(c.x[0]));
    if (!s) fail(c,active ? badFd : netDown);
    return s;
}
void openSocket(CPU& c) {
    std::lock_guard guard(tableLock);
    if (!active) return fail(c,netDown);
    if (int(c.x[0])!=2 || int(c.x[1])!=2 || (int(c.x[2])!=0 && int(c.x[2])!=17)) {
        log("lan: unsupported socket family=%d type=%d protocol=%d",int(c.x[0]),int(c.x[1]),int(c.x[2]));
        return fail(c,93);
    }
    for (auto& slot:sockets) if (!slot) {
        auto s=std::make_shared<Endpoint>();
        s->handle=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        if (s->handle==INVALID_SOCKET) return hostError(c,WSAGetLastError());
        u_long on=1;
        if (ioctlsocket(s->handle,FIONBIO,&on)) return hostError(c,WSAGetLastError());
        // A wait holds a reference, so closing a descriptor cannot recycle
        // the host handle underneath another thread's poll/recv.
        if (nextId==INT_MAX) return fail(c,24);
        s->fd=nextId++;
        slot=s;
        c.x[0]=s->fd;
        log("lan: UDP socket %d",s->fd);
        return;
    }
    fail(c,24);
}
void closeSocket(CPU& c) {
    std::lock_guard guard(tableLock);
    for (auto& s:sockets) if (s && s->fd==int(c.x[0])) {
        s->closed=true;
        s.reset();
        return success(c);
    }
    fail(c,badFd);
}
void fcntlGuest(CPU& c) {
    auto s=endpoint(c);
    if (!s) return;
    switch (int(c.x[1])) {
        case 3: c.x[0]=s->nonblocking ? 4 : 0; return;
        case 4:
            s->nonblocking=bool(c.x[2]&4);
            log("lan: fd=%d F_SETFL=%llx nonblocking=%d",s->fd,(unsigned long long)c.x[2],int(s->nonblocking.load()));
            return success(c);
        default: return fail(c,invalid);
    }
}
bool parseAddress(CPU& c,uint64_t ptr,uint32_t len,sockaddr_in& a) {
    Address raw{};
    if (len<sizeof raw) { fail(c,invalid); return false; }
    if (!readAt(ptr,raw)) { fail(c,fault); return false; }
    if (raw.family!=2 && !(raw.len==2 && raw.family==0)) { fail(c,97); return false; }
    a.sin_family=AF_INET;
    a.sin_addr.s_addr=raw.ip;
    a.sin_port=raw.port;
    return true;
}
bool canReturnAddress(uint64_t p,uint64_t size) {
    uint32_t capacity;
    return readAt(size,capacity) && region(size,4,2) && region(p,std::min(capacity,16u),2);
}
bool returnAddress(uint64_t p,uint64_t size,const sockaddr_in& a) {
    uint32_t capacity;
    if (!readAt(size,capacity)) return false;
    Address out{16,2,a.sin_port,a.sin_addr.s_addr,{}};
    unsigned n=std::min(capacity,16u);
    if (!region(p,n,2)) return false;
    if (n) std::memcpy(reinterpret_cast<void*>(p),&out,n);
    return writeAt(size,16u);
}
bool bindLocal(CPU& c,Endpoint& s,uint16_t port) {
    sockaddr_in a{};
    a.sin_family=AF_INET;
    a.sin_addr.s_addr=localIp;
    a.sin_port=port;
    const auto* address=reinterpret_cast<sockaddr*>(&a);
#ifdef NX_LAN_TEST
    int rc=test_bind_socket(s.handle,address,sizeof a);
#else
    int rc=bind(s.handle,address,sizeof a);
#endif
    if (rc) {
        int e=WSAGetLastError();
        log("lan: bind failed port=%u wsa=%d",ntohs(port),e);
        hostError(c,e);
        return false;
    }
    s.bound=true;
    log("lan: bound fd=%d port=%u",s.fd,ntohs(port));
    return true;
}
void bindGuest(CPU& c) {
    auto s=endpoint(c);
    sockaddr_in a{};
    if (!s || !parseAddress(c,c.x[1],uint32_t(c.x[2]),a)) return;
    if (a.sin_addr.s_addr && a.sin_addr.s_addr!=localIp) return fail(c,99);
    std::lock_guard guard(s->io);
    if (s->bound) return fail(c,invalid);
    if (bindLocal(c,*s,a.sin_port)) return success(c);
    // Only this v5.5.2 wrapper retains the requested address in x21 and a
    // copy in its socket object x22+8. Keep both guest ports in agreement
    // with Windows when an excluded dynamic port cannot be bound.
    // Fixed discovery/game ports and other call sites retain bind errors.
    uint16_t original=ntohs(a.sin_port), sourcePort=0, cachedPort=0;
    uint32_t sourceIp=0, cachedIp=0, objectFd=0;
    const uint64_t source=c.x[21], object=c.x[22], raw=c.x[1];
    if(lastError!=denied || original<49152 || c.x[30]!=kModuleBase+0x1a63f4c ||
       int(c.x[20])!=s->fd || source>UINT64_MAX-6 || object>UINT64_MAX-14 || raw>UINT64_MAX-4 ||
       !readAt(object,objectFd) || int(objectFd)!=s->fd ||
       !readAt(source,sourceIp) || !readAt(object+8,cachedIp) ||
       sourceIp!=ntohl(a.sin_addr.s_addr) || cachedIp!=sourceIp ||
       !readAt(source+4,sourcePort) || !readAt(object+12,cachedPort) ||
       sourcePort!=original || cachedPort!=original ||
       !region(source+4,2,2) || !region(object+12,2,2) || !region(raw+2,2,2)) return;
    if(!bindLocal(c,*s,0)) return;
    sockaddr_in chosen{}; int size=sizeof chosen;
    if(getsockname(s->handle,reinterpret_cast<sockaddr*>(&chosen),&size))
        return hostError(c,WSAGetLastError());
    uint16_t actual=ntohs(chosen.sin_port);
    writeAt(source+4,actual);
    writeAt(object+12,actual);
    writeAt(raw+2,chosen.sin_port);
    log("lan: v5.5.2 dynamic bind %u -> %u; guest source, cached endpoint and socket agree",original,actual);
    success(c);
}
void socketName(CPU& c, bool remote) {
    auto s=endpoint(c);
    if (!s) return;
    sockaddr_in a{};
    int len=sizeof a;
    auto* addr=reinterpret_cast<sockaddr*>(&a);
    if (remote ? getpeername(s->handle,addr,&len) : getsockname(s->handle,addr,&len))
        return hostError(c,WSAGetLastError());
    if (!returnAddress(c.x[1],c.x[2],a)) return fail(c,fault);
    success(c);
}
bool destination(CPU& c,sockaddr_in& a) {
    auto& ip=a.sin_addr.s_addr;
    if (!a.sin_port) { fail(c,invalid); return false; }
    if (ip==INADDR_BROADCAST || ip==(localIp|~mask)) {
        ip=peerIp;
        if (++discovery==1) log("lan: first discovery redirected to configured peer");
    }
    if (ip!=peerIp) { fail(c,denied); return false; }
    return true;
}
void connectGuest(CPU& c) {
    auto s=endpoint(c);
    sockaddr_in a{};
    if (!s || !parseAddress(c,c.x[1],uint32_t(c.x[2]),a) || !destination(c,a)) return;
    std::lock_guard guard(s->io);
    if (!s->bound && !bindLocal(c,*s,0)) return;
    if (connect(s->handle,reinterpret_cast<sockaddr*>(&a),sizeof a)) return hostError(c,WSAGetLastError());
    success(c);
}
void sendGuest(CPU& c,bool addressed) {
    auto s=endpoint(c);
    if (!s) return;
    if (c.x[2]>maxPacket) return fail(c,90);
    if (!region(c.x[1],c.x[2],1)) return fail(c,fault);
    if (int(c.x[3])&~0x80) return unsupported(c);
    sockaddr_in a{};
    if (addressed && (!parseAddress(c,c.x[4],uint32_t(c.x[5]),a) || !destination(c,a))) return;
    std::lock_guard guard(s->io);
    if (!s->bound && !bindLocal(c,*s,0)) return;
    if (s->closed) return fail(c,badFd);
    auto data=c.x[2] ? reinterpret_cast<const char*>(c.x[1]) : "";
    int count=sendto(s->handle,data,int(c.x[2]),0,addressed ? reinterpret_cast<sockaddr*>(&a) : nullptr,addressed ? sizeof a : 0);
    if (count<0) return hostError(c,WSAGetLastError());
    if (++tx<=16) log("lan: UDP tx fd=%d port=%u bytes=%d",s->fd,addressed?ntohs(a.sin_port):0,count);
    c.x[0]=count;
}

void receiveGuest(CPU& c,bool addressed) {
    auto s=endpoint(c);
    if (!s) return;
    const int flags=int(c.x[3]);
    if (flags&~0x82) return unsupported(c);
    bool giveAddress=addressed && c.x[4];
    auto capacity=std::min<uint64_t>(c.x[2],maxPacket);
    if (!region(c.x[1],capacity,2) || (giveAddress && !canReturnAddress(c.x[4],c.x[5]))) return fail(c,fault);
    // Stage the entire datagram so unrelated packets can never reach guest memory.
    thread_local std::vector<char> buf(maxPacket);
    const auto started=std::chrono::steady_clock::now();
    bool reportedWait=false;
    for (int rejected=0;!s->closed;) {
        sockaddr_in from{};
        int len=sizeof from;
        std::unique_lock guard(s->io);
        int count=recvfrom(s->handle,buf.data(),int(buf.size()),flags&2 ? MSG_PEEK : 0,
                           reinterpret_cast<sockaddr*>(&from),&len);
        if (count<0) {
            int e=WSAGetLastError();
            if (e!=WSAEWOULDBLOCK || s->nonblocking || (flags&0x80)) return hostError(c,e);
            guard.unlock();
            if (!reportedWait && std::chrono::steady_clock::now()-started>std::chrono::seconds(2)) {
                reportedWait=true;
                if(waits.fetch_add(1)<8) log("lan: receive waiting >2s fd=%d flags=%x lr=%llx",
                    s->fd,flags,(unsigned long long)c.x[30]);
            }
            WSAPOLLFD poll{s->handle,POLLRDNORM,0};
            if (WSAPoll(&poll,1,25)<0) return hostError(c,WSAGetLastError());
            continue;
        }
        if (from.sin_addr.s_addr!=peerIp) {
            if (flags&2) recv(s->handle,buf.data(),int(buf.size()),0);
            ++drops;
            if (++rejected==16) return fail(c,wouldBlock);
            continue;
        }
        auto bytes=std::min<size_t>(capacity,count);
        if (!region(c.x[1],bytes,2) || (giveAddress && !returnAddress(c.x[4],c.x[5],from))) return fail(c,fault);
        if (bytes) std::memcpy(reinterpret_cast<void*>(c.x[1]),buf.data(),bytes);
        if (++rx<=16) log("lan: UDP rx fd=%d from-port=%u bytes=%d copied=%zu flags=%x",
            s->fd,ntohs(from.sin_port),count,bytes,flags);
        c.x[0]=bytes;
        return;
    }
    fail(c,badFd);
}

void pollGuest(CPU& c) {
    using namespace std::chrono;
    if (c.x[1]>maxSockets) return fail(c,invalid);
    if(pollCalls.fetch_add(1)<8) log("lan: poll count=%llu timeout=%d",
        (unsigned long long)c.x[1],int(c.x[2]));
    const size_t count=c.x[1], bytes=count*sizeof(PollFd);
    if (!region(c.x[0],bytes,3)) return fail(c,fault);
    std::array<PollFd,maxSockets> guest{};
    std::array<WSAPOLLFD,maxSockets> host{};
    std::array<Ref,maxSockets> refs{};
    std::array<int,maxSockets> index{};
    if (bytes) std::memcpy(guest.data(),reinterpret_cast<void*>(c.x[0]),bytes);
    unsigned used=0,ready=0;
    for (size_t i=0;i<count;i++) {
        auto& g=guest[i];
        g.returned=0;
        if (g.fd<0) continue;
        auto s=lookup(g.fd);
        if (!s) { g.returned=0x20; ++ready; continue; }
        refs[used]=s;
        index[used]=int(i);
        short events=0;
        if (g.events&0x41) events|=POLLRDNORM;
        if (g.events&4) events|=POLLWRNORM;
        host[used++]={s->handle,events,0};
    }
    int timeout=int(c.x[2]);
    auto start=steady_clock::now();
    for (;;) {
        auto elapsed=duration_cast<milliseconds>(steady_clock::now()-start).count();
        int wait=ready ? 0 : timeout<0 ? 25 : int(std::clamp<int64_t>(timeout-elapsed,0,25));
        if (!used) std::this_thread::sleep_for(milliseconds(wait));
        else if (WSAPoll(host.data(),used,wait)<0) return hostError(c,WSAGetLastError());
        for (unsigned i=0;i<used;i++) {
            auto& g=guest[index[i]];
            short e=host[i].revents;
            if (e&POLLRDNORM) g.returned|=g.events&0x41;
            if (e&POLLWRNORM) g.returned|=4;
            if (e&POLLERR) g.returned|=8;
            if (e&POLLHUP) g.returned|=16;
            if ((e&POLLNVAL) || refs[i]->closed) g.returned=32;
            if (g.returned) ++ready;
        }
        if (ready || !active || (timeout>=0 && steady_clock::now()-start>=milliseconds(timeout))) break;
    }
    if (!region(c.x[0],bytes,2)) return fail(c,fault);
    for (size_t i=0;i<count;i++)
        std::memcpy(reinterpret_cast<void*>(c.x[0]+i*sizeof(PollFd)+offsetof(PollFd,returned)),&guest[i].returned,2);
    c.x[0]=ready;
}

void option(CPU& c,bool set) {
    auto s=endpoint(c);
    if (!s) return;
    if (int(c.x[1])!=0xffff) return unsupported(c);
    int opt=int(c.x[2]);
    if (opt!=SO_BROADCAST && opt!=SO_RCVBUF && opt!=SO_SNDBUF && opt!=SO_ERROR &&
        opt!=SO_REUSEADDR && opt!=SO_TYPE) return unsupported(c);
    int value=0,len=sizeof value;
    if (set) {
        if (uint32_t(c.x[4])<4 || !readAt(c.x[3],value)) return fail(c,fault);
        if (opt==SO_BROADCAST) {
            // All guest broadcasts are rewritten to unicast before sendto.
            s->broadcast=value!=0;
            return success(c);
        }
        if ((opt==SO_RCVBUF || opt==SO_SNDBUF) && (value<0 || value>16*1024*1024)) return fail(c,invalid);
        if (setsockopt(s->handle,SOL_SOCKET,opt,reinterpret_cast<char*>(&value),len)) return hostError(c,WSAGetLastError());
    } else {
        uint32_t capacity;
        if (!readAt(c.x[4],capacity) || capacity<4 || !region(c.x[4],4,2) || !region(c.x[3],4,2)) return fail(c,fault);
        if (opt==SO_BROADCAST) value=s->broadcast;
        else if (getsockopt(s->handle,SOL_SOCKET,opt,reinterpret_cast<char*>(&value),&len)) return hostError(c,WSAGetLastError());
        if (opt==SO_ERROR && value) {
            CPU translated{};
            hostError(translated,value);
            value=lastError;
        }
        writeAt(c.x[3],value);
        writeAt(c.x[4],4u);
    }
    success(c);
}
} // namespace

void install(const char* peer) {
    if (!peer || !*peer) return;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2,2),&data)) { log("lan: Winsock unavailable, staying offline"); return; }
    if (!configure(peer)) {
        WSACleanup();
        log("lan: invalid or non-local peer, staying offline");
        return;
    }
    register_service("csrng",[]{return std::make_shared<RandomService>();});
    install_silent_input();
    HleRegistrar("_ZN2nn3err9ShowErrorERKNS0_18ErrorResultVariantE",showErrorVariant);
    HleRegistrar("_ZN2nn3err9ShowErrorENS0_9ErrorCodeE",[](CPU& c){showError(c,2,c.x[0]);});
    HleRegistrar("_ZN2nn3err9ShowErrorENS_6ResultE",[](CPU& c){showError(c,1,uint32_t(c.x[0]));});
    log("lan: v1.0.7-dev.1 single-peer UDP ready (%s), waiting for local mode",
        peerIp==htonl(INADDR_LOOPBACK) ? "loopback" : "direct LAN");
    // Register only for this explicit opt-in, after static HLE registration and
    // before relocation. The base offline import table is otherwise unchanged.
    HleRegistrar("_ZN2nn4nifm19SetLocalNetworkModeEb",setMode);
    HleRegistrar("_ZN2nn4nifm18IsNetworkAvailableEv",available);
    HleRegistrar("_ZN2nn4nifm26GetCurrentPrimaryIpAddressEP7in_addr",primaryIp);
    HleRegistrar("_ZN2nn4nifm22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_",ipConfig);
    HleRegistrar("_ZN2nn4nifm26HandleNetworkRequestResultEv",result);
    HleRegistrar("_ZN2nn6socket10InitializeEPvmmi",success);
    HleRegistrar("_ZN2nn6socket8FinalizeEv",finalize);
    HleRegistrar("_ZN2nn6socket6SocketEiii",openSocket);
    HleRegistrar("_ZN2nn6socket4BindEiPK8sockaddrj",bindGuest);
    HleRegistrar("_ZN2nn6socket5CloseEi",closeSocket);
    HleRegistrar("_ZN2nn6socket12GetLastErrnoEv",[](CPU& c){ c.x[0]=lastError; });
    HleRegistrar("_ZN2nn6socket5FcntlEiiz",fcntlGuest);
    HleRegistrar("_ZN2nn6socket4PollEP6pollfdmi",pollGuest);
    HleRegistrar("_ZN2nn6socket6SendToEiPKvmiPK8sockaddrj",[](CPU& c){sendGuest(c,true);});
    HleRegistrar("_ZN2nn6socket8RecvFromEiPvmiP8sockaddrPj",[](CPU& c){receiveGuest(c,true);});
    HleRegistrar("_ZN2nn6socket7ConnectEiPK8sockaddrj",connectGuest);
    HleRegistrar("_ZN2nn6socket4SendEiPKvmi",[](CPU& c){sendGuest(c,false);});
    HleRegistrar("_ZN2nn6socket4RecvEiPvmi",[](CPU& c){receiveGuest(c,false);});
    HleRegistrar("_ZN2nn6socket11GetSockNameEiP8sockaddrPj",[](CPU& c){socketName(c,false);});
    HleRegistrar("_ZN2nn6socket11GetPeerNameEiP8sockaddrPj",[](CPU& c){socketName(c,true);});
    HleRegistrar("_ZN2nn6socket10GetSockOptEiiiPvPj",[](CPU& c){option(c,false);});
    HleRegistrar("_ZN2nn6socket10SetSockOptEiiiPKvj",[](CPU& c){option(c,true);});
    HleRegistrar("_ZN2nn6socket6AcceptEiP8sockaddrPj",unsupported);
    HleRegistrar("_ZN2nn6socket8ShutdownEii",unsupported);
    HleRegistrar("_ZN2nn6socket11GetAddrInfoEPKcS2_PK8addrinfoPPS3_",[](CPU& c){c.x[0]=4;});
    HleRegistrar("_ZN2nn6socket13GetHostByNameEPKc",success);
}
} // namespace nx::lan
#endif
