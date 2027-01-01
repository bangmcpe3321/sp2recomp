"""Integration test for v552/runtime/src/local_nex.cpp against LocalNexServer."""

from __future__ import annotations

import asyncio
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import threading

TOOLS_DIR = Path(__file__).resolve().parents[2]
REPO_ROOT = TOOLS_DIR.parent.parent
RUNTIME_INC = REPO_ROOT / "v552" / "runtime" / "include"
RUNTIME_SRC = REPO_ROOT / "v552" / "runtime" / "src"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from local_nex_server import (
    FLAG_ACK,
    FLAG_NEED_ACK,
    LocalNexServer,
    OPT_SUPPORTED_FUNCTIONS,
    PKT_SYN,
    PrudpLitePacket,
)
from local_nex_server.prudp_lite import WS_OP_BINARY

DRIVER_CPP = r'''
#include <winsock2.h>
#include <ws2tcpip.h>
#include <nx/runtime.h>
#include "local_nex.h"

#include <cassert>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

namespace nx {
std::map<std::string, HleFn>& hooks() {
    static std::map<std::string, HleFn> h;
    return h;
}
HleRegistrar::HleRegistrar(const char* name, HleFn fn) { hooks()[name] = fn; }
void log(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    puts("");
    va_end(args);
}
uint64_t find_symbol(const char*) { return 0; }
void call(CPU&, uint64_t) {}

struct GuestSockAddrIn {
    uint8_t sin_len;
    uint8_t sin_family;
    uint16_t sin_port;
    uint32_t sin_addr;
    uint8_t sin_zero[8];
};

struct GuestAddrInfo {
    int32_t ai_flags;      // +0x00
    int32_t ai_family;     // +0x04
    int32_t ai_socktype;   // +0x08
    int32_t ai_protocol;   // +0x0c
    uint32_t ai_addrlen;   // +0x10
    uint32_t _pad;         // +0x14
    uint64_t ai_canonname; // +0x18 (Switch/FreeBSD!)
    uint64_t ai_addr;      // +0x20 (Switch/FreeBSD!)
    uint64_t ai_next;      // +0x28
};
static_assert(sizeof(GuestAddrInfo) == 0x30);
static_assert(offsetof(GuestAddrInfo, ai_canonname) == 0x18);
static_assert(offsetof(GuestAddrInfo, ai_addr) == 0x20);
static_assert(offsetof(GuestAddrInfo, ai_next) == 0x28);

struct Fixture {
    uint32_t ip = 0;
    uint32_t mask = 0;
    uint32_t gw = 0;
    uint32_t dns1 = 0;
    uint32_t dns2 = 0;
    uint8_t proxy[0x188]{};
    char fqdn_in[256]{};
    char fqdn_out[256]{};
    uint8_t user_handle[16]{};
    uint8_t nsa_avail = 0;
    uint64_t nsa_id = 0;
    uint64_t token_len = 0;
    char token_buf[256]{};
    uint8_t async_ctx[32]{};
    uint8_t has_done = 0;
    int32_t friend_count = 99;
    uint8_t play_history_key[0x40]{};
    uint8_t ntc_task[0x81]{};
    GuestSockAddrIn ext_addr{};
    uint64_t res_ai = 0;
    uint8_t ssl_ctx[64]{};
    uint64_t ssl_ctx_id = 0;
    uint64_t ssl_pki_id = 0;
    uint8_t ssl_conn[64]{};
    uint64_t ssl_id = 0;
    int32_t ssl_io_size = 0;
    int32_t ssl_pending = 0;
    char tx_buf[4096]{};
    char rx_buf[4096]{};
} f;

VmInfo vm_query(uint64_t) { return {reinterpret_cast<uint64_t>(&f), sizeof(f), kMemHeap, 3}; }

uint64_t invoke(const char* name, std::initializer_list<uint64_t> args = {}) {
    CPU c{};
    size_t i = 0;
    for (uint64_t a : args) c.x[i++] = a;
    hooks().at(name)(c);
    return c.x[0];
}
}  // namespace nx

static std::vector<uint8_t> from_hex(const char* s) {
    std::vector<uint8_t> out;
    size_t n = std::strlen(s);
    for (size_t i = 0; i + 1 < n; i += 2) {
        auto val = [](char ch) -> uint8_t {
            if (ch >= '0' && ch <= '9') return uint8_t(ch - '0');
            if (ch >= 'a' && ch <= 'f') return uint8_t(ch - 'a' + 10);
            if (ch >= 'A' && ch <= 'F') return uint8_t(ch - 'A' + 10);
            return 0;
        };
        out.push_back(uint8_t((val(s[i]) << 4) | val(s[i + 1])));
    }
    return out;
}

static std::vector<uint8_t> build_ws_binary_frame(const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> frame;
    frame.push_back(0x80 | 0x02);  // FIN + binary opcode
    const uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
    if (payload.size() < 126) {
        frame.push_back(uint8_t(0x80 | payload.size()));
    } else {
        frame.push_back(0x80 | 126);
        frame.push_back(uint8_t((payload.size() >> 8) & 0xFF));
        frame.push_back(uint8_t(payload.size() & 0xFF));
    }
    frame.insert(frame.end(), mask, mask + 4);
    for (size_t i = 0; i < payload.size(); ++i) {
        frame.push_back(uint8_t(payload[i] ^ mask[i & 3]));
    }
    return frame;
}

int main(int argc, char** argv) {
    assert(argc == 2);
    const char* env_server = std::getenv("NX_LOCAL_NEX_SERVER");
    assert(env_server && *env_server);
    nx::local_nex::install(env_server);
    assert(nx::local_nex::enabled());

    using nx::f;
    using nx::invoke;

    // 1. nn::nifm
    assert(invoke("_ZN2nn4nifm10InitializeEv") == 0);
    assert(invoke("_ZN2nn4nifm18IsNetworkAvailableEv") == 1);
    assert(invoke("_ZN2nn4nifm11GetClientIdEv") == 1);
    assert(invoke("_ZN2nn4nifm28IsAnyInternetRequestAcceptedENS0_8ClientIdE", {1}) == 1);
    assert(invoke("_ZN2nn4nifm20SubmitNetworkRequestEv") == 0);
    assert(invoke("_ZN2nn4nifm22IsNetworkRequestOnHoldEv") == 0);
    assert(invoke("_ZN2nn4nifm20CancelNetworkRequestEv") == 0);
    assert(invoke("_ZN2nn4nifm26GetCurrentPrimaryIpAddressEP7in_addr",
                  {reinterpret_cast<uint64_t>(&f.ip)}) == 0);
    assert(f.ip == 0x0100007fu);
    assert(invoke("_ZN2nn4nifm22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_",
                  {reinterpret_cast<uint64_t>(&f.ip),
                   reinterpret_cast<uint64_t>(&f.mask),
                   reinterpret_cast<uint64_t>(&f.gw),
                   reinterpret_cast<uint64_t>(&f.dns1),
                   reinterpret_cast<uint64_t>(&f.dns2)}) == 0);
    assert(f.ip == 0x0100007fu && f.mask == htonl(0xff000000u));
    std::memset(f.proxy, 0xAA, sizeof(f.proxy));
    const uint64_t canary = 0xdeadbeefcafebabeull;
    std::memcpy(f.proxy + 0xaa, &canary, sizeof(canary));
    std::memcpy(f.proxy + 0xc0, &canary, sizeof(canary));
    assert(invoke("_ZN2nn4nifm22GetCurrentProxySettingEPNS0_12ProxySettingE",
                  {reinterpret_cast<uint64_t>(f.proxy)}) == 0);
    for (size_t i = 0; i < 0xaa; ++i) assert(f.proxy[i] == 0);
    uint64_t got_aa = 0, got_c0 = 0;
    std::memcpy(&got_aa, f.proxy + 0xaa, sizeof(got_aa));
    std::memcpy(&got_c0, f.proxy + 0xc0, sizeof(got_c0));
    assert(got_aa == canary);
    assert(got_c0 == canary);

    // 2. nn::nsd
    std::snprintf(f.fqdn_in, sizeof(f.fqdn_in), "g2df33d01-%%%%.s.n.srv.nintendo.net");
    assert(invoke("_ZN2nn3nsd9ResolveExEPNS0_4FqdnERKS1_",
                  {reinterpret_cast<uint64_t>(f.fqdn_out),
                   reinterpret_cast<uint64_t>(f.fqdn_in)}) == 0);
    assert(std::strcmp(f.fqdn_out, "g2df33d01-lp1.s.n.srv.nintendo.net") == 0);

    // 3. nn::account
    assert(invoke("_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE",
                  {reinterpret_cast<uint64_t>(&f.nsa_avail),
                   reinterpret_cast<uint64_t>(f.user_handle)}) == 0);
    assert(f.nsa_avail == 1);
    assert(invoke("_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE",
                  {reinterpret_cast<uint64_t>(&f.nsa_id),
                   reinterpret_cast<uint64_t>(f.user_handle)}) == 0);
    assert(f.nsa_id == 0x1234ABCD5678EF90ull);
    assert(invoke("_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE",
                  {reinterpret_cast<uint64_t>(&f.token_len),
                   reinterpret_cast<uint64_t>(f.token_buf),
                   sizeof(f.token_buf),
                   reinterpret_cast<uint64_t>(f.user_handle)}) == 0);
    assert(f.token_len > 10 && std::strncmp(f.token_buf, "eyJ", 3) == 0);
    assert(invoke("_ZN2nn7account12AsyncContext7HasDoneEPb",
                  {reinterpret_cast<uint64_t>(f.async_ctx),
                   reinterpret_cast<uint64_t>(&f.has_done)}) == 0);
    assert(f.has_done == 1);

    // 3a. nn::friends
    assert(invoke("_ZN2nn7friends10InitializeEv") == 0);
    assert(invoke("_ZN2nn7friends12SetAllocatorEPFPvmEPFvS1_mE", {0, 0}) == 0);
    assert(invoke("_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", {0, 0}) == 0);
    assert(invoke("_ZN2nn7friends12UserPresence11SetAppValueEPKcS3_", {0, 0, 0}) == 0);
    assert(invoke("_ZN2nn7friends12UserPresence6CommitEv", {0}) == 0);
    f.friend_count = 42;
    assert(invoke("_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE",
                  {reinterpret_cast<uint64_t>(&f.friend_count), 0, 0, 0, 0, 0}) == 0);
    assert(f.friend_count == 0);
    assert(invoke("_ZN2nn7friends16UpdateFriendInfoEPNS0_6FriendERKNS_7account3UidEPKNS3_23NetworkServiceAccountIdEi",
                  {0, 0, 0, 0}) == 0);
    std::memset(f.play_history_key, 0x5A, sizeof(f.play_history_key));
    assert(invoke("_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb",
                  {reinterpret_cast<uint64_t>(f.play_history_key), 0, 0}) == 0);
    for (size_t i = 0; i < sizeof(f.play_history_key); ++i) assert(f.play_history_key[i] == 0);
    assert(invoke("_ZN2nn7friends14AddPlayHistoryERKNS_7account3UidERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameESA_",
                  {0, 0, 0, 0}) == 0);
    assert(invoke("_ZN2nn7friends14ShowFriendListERKNS_7account3UidE", {0}) == 0);
    assert(invoke("_ZN2nn7friends28DeclareOpenOnlinePlaySessionERKNS_7account3UidE", {0}) == 0);
    assert(invoke("_ZN2nn7friends29DeclareCloseOnlinePlaySessionERKNS_7account3UidE", {0}) == 0);
    assert(invoke("_ZN2nn7friends17NotificationQueue10InitializeERKNS_7account3UidE", {0, 0}) == 0);
    assert(invoke("_ZN2nn7friends17NotificationQueue8FinalizeEv", {0}) == 0);
    assert(invoke("_ZN2nn7friends17NotificationQueue3PopEPNS0_16NotificationInfoE", {0, 0}) == 0x2EE202);

    // 3b. nn::time AsyncEnsureNetworkClockAvailabilityTask
    std::memset(f.ntc_task, 0xCC, sizeof(f.ntc_task));
    assert(invoke("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskC1Ev",
                  {reinterpret_cast<uint64_t>(f.ntc_task)}) == 0);
    assert(f.ntc_task[0] == 0 && f.ntc_task[0x80] == 0);
    assert(invoke("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask10InitializeENS_2os14EventClearModeE",
                  {reinterpret_cast<uint64_t>(f.ntc_task), 1}) == 0);
    assert(f.ntc_task[0x80] == 1);
    uint64_t ntc_ev = invoke("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask14GetFinishEventEv",
                             {reinterpret_cast<uint64_t>(f.ntc_task)});
    assert(ntc_ev != 0);
    assert(invoke("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9StartTaskEv",
                  {reinterpret_cast<uint64_t>(f.ntc_task)}) == 0);
    assert(invoke("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv",
                  {reinterpret_cast<uint64_t>(f.ntc_task)}) == 0);
    assert(invoke("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask6CancelEv",
                  {reinterpret_cast<uint64_t>(f.ntc_task)}) == 0);

    // 4. nn::socket strict loopback guard rejects 8.8.8.8:443
    assert(invoke("_ZN2nn6socket10InitializeEPvmmi", {0, 0, 0, 0}) == 0);
    int fd = int(invoke("_ZN2nn6socket6SocketEiii", {AF_INET, SOCK_STREAM, 0}));
    assert(fd >= 3);
    f.ext_addr.sin_len = sizeof(nx::GuestSockAddrIn);
    f.ext_addr.sin_family = AF_INET;
    f.ext_addr.sin_port = htons(443);
    f.ext_addr.sin_addr = 0x08080808u;  // 8.8.8.8
    assert(int64_t(invoke("_ZN2nn6socket7ConnectEiPK8sockaddrj",
                          {uint64_t(fd),
                           reinterpret_cast<uint64_t>(&f.ext_addr),
                           sizeof(nx::GuestSockAddrIn)})) == -1);
    assert(int(invoke("_ZN2nn6socket12GetLastErrnoEv")) == 61);  // ECONNREFUSED

    // 5. GetAddrInfo("g2df33d01-lp1.s.n.srv.nintendo.net", "443") -> 127.0.0.1:443
    //    Connect rewrites 443 -> auth_port, nnssl plaintext passthrough sends WS + PRUDPLite SYN
    char host_str[] = "g2df33d01-lp1.s.n.srv.nintendo.net";
    char svc_str[] = "443";
    std::memcpy(f.fqdn_in, host_str, sizeof(host_str));
    std::memcpy(f.fqdn_out, svc_str, sizeof(svc_str));
    assert(invoke("_ZN2nn6socket11GetAddrInfoEPKcS2_PK8addrinfoPPS3_",
                  {reinterpret_cast<uint64_t>(f.fqdn_in),
                   reinterpret_cast<uint64_t>(f.fqdn_out),
                   0,
                   reinterpret_cast<uint64_t>(&f.res_ai)}) == 0);
    assert(f.res_ai != 0);
    auto* ai = reinterpret_cast<nx::GuestAddrInfo*>(f.res_ai);
    assert(ai->ai_canonname != 0);
    assert(std::strcmp(reinterpret_cast<const char*>(ai->ai_canonname), host_str) == 0);
    auto* sa = reinterpret_cast<nx::GuestSockAddrIn*>(ai->ai_addr);
    assert(sa->sin_family == AF_INET);
    assert(sa->sin_addr == 0x0100007fu);
    assert(ntohs(sa->sin_port) == 443);

    // 5b. GetAddrInfo with NULL/empty service and hints.ai_socktype == 0 defaults to TCP
    {
        struct NullSvcFixture {
            nx::GuestAddrInfo hints{};
            uint64_t res = 0;
        };
        auto* nsf = reinterpret_cast<NullSvcFixture*>(f.tx_buf);
        *nsf = {};
        assert(invoke("_ZN2nn6socket11GetAddrInfoEPKcS2_PK8addrinfoPPS3_",
                      {reinterpret_cast<uint64_t>(f.fqdn_in),
                       0,
                       reinterpret_cast<uint64_t>(&nsf->hints),
                       reinterpret_cast<uint64_t>(&nsf->res)}) == 0);
        assert(nsf->res != 0);
        auto* ai2 = reinterpret_cast<nx::GuestAddrInfo*>(nsf->res);
        assert(ai2->ai_socktype == SOCK_STREAM);
        assert(ai2->ai_protocol == IPPROTO_TCP);
        assert(ai2->ai_canonname != 0);
        assert(std::strcmp(reinterpret_cast<const char*>(ai2->ai_canonname), host_str) == 0);
        assert(invoke("_ZN2nn6socket12FreeAddrInfoEP8addrinfo", {nsf->res}) == 0);
    }

    assert(int64_t(invoke("_ZN2nn6socket7ConnectEiPK8sockaddrj",
                          {uint64_t(fd),
                           ai->ai_addr,
                           ai->ai_addrlen})) == 0);

    // SSL context ID & ImportServerPki
    assert(invoke("nnsslContextCreate",
                  {reinterpret_cast<uint64_t>(f.ssl_ctx), 1}) == 0);
    assert(invoke("nnsslContextGetContextId",
                  {reinterpret_cast<uint64_t>(f.ssl_ctx),
                   reinterpret_cast<uint64_t>(&f.ssl_ctx_id)}) == 0);
    assert(f.ssl_ctx_id > 0);
    assert(invoke("_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE",
                  {reinterpret_cast<uint64_t>(f.ssl_ctx),
                   reinterpret_cast<uint64_t>(&f.ssl_pki_id),
                   reinterpret_cast<uint64_t>(f.tx_buf),
                   4, 1}) == 0);
    assert(f.ssl_pki_id > 0 && f.ssl_pki_id != f.ssl_ctx_id);

    // SSL plaintext passthrough (verified Result + int* out_size ABI)
    assert(invoke("nnsslConnectionCreate",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.ssl_ctx)}) == 0);
    assert(invoke("nnsslConnectionSetSocketDescriptor",
                  {reinterpret_cast<uint64_t>(f.ssl_conn), uint64_t(fd)}) == 0);
    assert(invoke("nnsslConnectionGetConnectionId",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(&f.ssl_id)}) == 0);
    assert(f.ssl_id >= 1);
    assert(invoke("nnsslConnectionDoHandshakeWithCertBuffer",
                  {reinterpret_cast<uint64_t>(f.ssl_conn), 0, 0, 0}) == 0);

    const char ws_req[] =
        "GET / HTTP/1.1\r\n"
        "Host: 127.0.0.1:443\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Protocol: NEX\r\n\r\n";
    std::memcpy(f.tx_buf, ws_req, sizeof(ws_req) - 1);
    f.ssl_io_size = -1;
    assert(invoke("nnsslConnectionWrite",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.tx_buf),
                   reinterpret_cast<uint64_t>(&f.ssl_io_size),
                   sizeof(ws_req) - 1}) == 0);
    assert(f.ssl_io_size == int32_t(sizeof(ws_req) - 1));

    f.ssl_io_size = -1;
    assert(invoke("nnsslConnectionRead",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.rx_buf),
                   reinterpret_cast<uint64_t>(&f.ssl_io_size),
                   sizeof(f.rx_buf) - 1}) == 0);
    int64_t nread = f.ssl_io_size;
    assert(nread > 0);
    f.rx_buf[nread] = '\0';
    assert(std::strstr(f.rx_buf, "HTTP/1.1 101 Switching Protocols") != nullptr);
    printf("WS handshake OK (%lld bytes)\n", (long long)nread);

    f.ssl_pending = -1;
    assert(invoke("nnsslConnectionPending",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(&f.ssl_pending)}) == 0);
    assert(f.ssl_pending >= 0);

    // Nonblocking read with no data available returns kSslResultWouldBlock (0x1987b)
    assert(invoke("_ZN2nn6socket5FcntlEiiz", {uint64_t(fd), 4, 0x800}) == 0);
    f.ssl_io_size = -1;
    assert(invoke("nnsslConnectionRead",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.rx_buf),
                   reinterpret_cast<uint64_t>(&f.ssl_io_size),
                   sizeof(f.rx_buf)}) == 0x1987bu);
    assert(f.ssl_io_size == 0);
    assert(invoke("_ZN2nn6socket5FcntlEiiz", {uint64_t(fd), 4, 0}) == 0);

    // nnsslConnectionSetIoMode(conn, 2) + nnsslConnectionPeek on a blocking loopback socket
    // (never calling fcntl(O_NONBLOCK)) must return 0x1987bu immediately without hanging.
    assert(invoke("nnsslConnectionSetIoMode",
                  {reinterpret_cast<uint64_t>(f.ssl_conn), 2}) == 0);
    f.ssl_io_size = -1;
    assert(invoke("nnsslConnectionPeek",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.rx_buf),
                   reinterpret_cast<uint64_t>(&f.ssl_io_size),
                   sizeof(f.rx_buf)}) == 0x1987bu);
    assert(f.ssl_io_size == 0);
    // Reset back to blocking mode (1) for the rest of the test.
    assert(invoke("nnsslConnectionSetIoMode",
                  {reinterpret_cast<uint64_t>(f.ssl_conn), 1}) == 0);

    // Send PRUDPLite v1 SYN packet in masked binary WS frame
    auto syn_bytes = from_hex(argv[1]);
    auto ws_frame = build_ws_binary_frame(syn_bytes);
    std::memcpy(f.tx_buf, ws_frame.data(), ws_frame.size());
    f.ssl_io_size = -1;
    assert(invoke("nnsslConnectionWrite",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.tx_buf),
                   reinterpret_cast<uint64_t>(&f.ssl_io_size),
                   ws_frame.size()}) == 0);
    assert(f.ssl_io_size == int32_t(ws_frame.size()));

    f.ssl_io_size = -1;
    assert(invoke("nnsslConnectionRead",
                  {reinterpret_cast<uint64_t>(f.ssl_conn),
                   reinterpret_cast<uint64_t>(f.rx_buf),
                   reinterpret_cast<uint64_t>(&f.ssl_io_size),
                   sizeof(f.rx_buf)}) == 0);
    nread = f.ssl_io_size;
    assert(nread >= 14);
    const auto* resp = reinterpret_cast<const uint8_t*>(f.rx_buf);
    // Unmasked binary WS frame: byte 0 = 0x82, byte 1 = payload len (<126)
    assert((resp[0] & 0x0F) == 0x02);
    size_t hdr_len = 2;
    if ((resp[1] & 0x7F) == 126) hdr_len = 4;
    assert(size_t(nread) > hdr_len + 12);
    const uint8_t* prudp = resp + hdr_len;
    // PRUDPLite v1 header: magic(0), opt_size(1), payload_size(2..3),
    // stream_types(4), src_port(5), dst_port(6), frag_id(7), type_flags(8..9), seq_id(10..11)
    assert(prudp[0] == 0x80);  // PRUDPLite magic
    printf("PRUDP_ACK_HEX=");
    for (size_t i = hdr_len; i < size_t(nread); ++i) printf("%02x", resp[i]);
    puts("");

    assert(invoke("nnsslConnectionDestroy", {reinterpret_cast<uint64_t>(f.ssl_conn)}) == 0);
    assert(invoke("_ZN2nn6socket5CloseEi", {uint64_t(fd)}) == 0);
    assert(invoke("_ZN2nn6socket12FreeAddrInfoEP8addrinfo", {f.res_ai}) == 0);

    // 6. Cancel-handle DNS hooks (nncs1 -> 127.0.0.1, nncs2 -> 127.0.0.2)
    uint64_t ch1 = invoke("nnsocketRequestCancelHandle");
    uint64_t ch2 = invoke("nnsocketRequestCancelHandle");
    assert(ch1 >= 1 && ch2 > ch1);
    struct GuestHostEnt {
        uint64_t h_name;
        uint64_t h_aliases;
        int32_t h_addrtype;
        int32_t h_length;
        uint64_t h_addr_list;
    };
    uint64_t he_ptr = invoke("nnsocketGetHostByNameCancel",
                             {reinterpret_cast<uint64_t>(f.fqdn_in), ch1});
    assert(he_ptr != 0);
    auto* he = reinterpret_cast<const GuestHostEnt*>(he_ptr);
    assert(he->h_addrtype == AF_INET);
    assert(he->h_length == 4);
    assert(he->h_addr_list != 0);
    auto* addr_list = reinterpret_cast<const uint64_t*>(he->h_addr_list);
    assert(addr_list[0] != 0 && addr_list[1] == 0);
    uint32_t resolved_ip = *reinterpret_cast<const uint32_t*>(addr_list[0]);
    assert(resolved_ip == 0x0100007fu);
    assert(invoke("nnsocketCancel", {ch1}) == 0);

    // 6b. GetAddrInfo & GetHostByNameCancel for nncs2 -> 127.0.0.2
    {
        char nncs2_host[] = "nncs2-lp1.n.n.srv.nintendo.net";
        std::memcpy(f.fqdn_in, nncs2_host, sizeof(nncs2_host));
        f.res_ai = 0;
        assert(invoke("_ZN2nn6socket11GetAddrInfoEPKcS2_PK8addrinfoPPS3_",
                      {reinterpret_cast<uint64_t>(f.fqdn_in),
                       0,
                       0,
                       reinterpret_cast<uint64_t>(&f.res_ai)}) == 0);
        assert(f.res_ai != 0);
        auto* nncs2_ai = reinterpret_cast<nx::GuestAddrInfo*>(f.res_ai);
        auto* nncs2_sa = reinterpret_cast<nx::GuestSockAddrIn*>(nncs2_ai->ai_addr);
        assert(nncs2_sa->sin_family == AF_INET);
        assert(nncs2_sa->sin_addr == 0x0200007fu);  // 127.0.0.2
        assert(invoke("_ZN2nn6socket12FreeAddrInfoEP8addrinfo", {f.res_ai}) == 0);

        uint64_t he2_ptr = invoke("nnsocketGetHostByNameCancel",
                                  {reinterpret_cast<uint64_t>(f.fqdn_in), ch2});
        assert(he2_ptr != 0);
        auto* he2 = reinterpret_cast<const GuestHostEnt*>(he2_ptr);
        auto* addr_list2 = reinterpret_cast<const uint64_t*>(he2->h_addr_list);
        assert(*reinterpret_cast<const uint32_t*>(addr_list2[0]) == 0x0200007fu);
    }

    // 7. UDP Select + RecvFrom(MSG_DONTWAIT=0x80) on blocking loopback socket
    {
        struct GuestTimeVal {
            int64_t tv_sec;
            int64_t tv_usec;
        };
        int udp_rx = int(invoke("_ZN2nn6socket6SocketEiii", {AF_INET, SOCK_DGRAM, IPPROTO_UDP}));
        int udp_tx = int(invoke("_ZN2nn6socket6SocketEiii", {AF_INET, SOCK_DGRAM, IPPROTO_UDP}));
        assert(udp_rx >= 3 && udp_tx >= 3);

        nx::GuestSockAddrIn bind_addr{};
        bind_addr.sin_len = sizeof(nx::GuestSockAddrIn);
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_addr = 0x0100007fu;
        bind_addr.sin_port = 0;
        std::memcpy(f.tx_buf, &bind_addr, sizeof(bind_addr));
        assert(int64_t(invoke("_ZN2nn6socket4BindEiPK8sockaddrj",
                              {uint64_t(udp_rx),
                               reinterpret_cast<uint64_t>(f.tx_buf),
                               sizeof(bind_addr)})) == 0);

        uint32_t name_len = sizeof(bind_addr);
        std::memcpy(f.tx_buf + 64, &name_len, sizeof(name_len));
        assert(int64_t(invoke("_ZN2nn6socket11GetSockNameEiP8sockaddrPj",
                              {uint64_t(udp_rx),
                               reinterpret_cast<uint64_t>(f.tx_buf),
                               reinterpret_cast<uint64_t>(f.tx_buf + 64)})) == 0);
        std::memcpy(&bind_addr, f.tx_buf, sizeof(bind_addr));
        assert(ntohs(bind_addr.sin_port) != 0);

        // RecvFrom with MSG_DONTWAIT (0x80) on empty blocking UDP socket returns -1 / errno=11 immediately.
        assert(int64_t(invoke("_ZN2nn6socket8RecvFromEiPvmiP8sockaddrPj",
                              {uint64_t(udp_rx),
                               reinterpret_cast<uint64_t>(f.rx_buf),
                               64,
                               0x80,
                               0,
                               0})) == -1);
        assert(int(invoke("_ZN2nn6socket12GetLastErrnoEv")) == 11);

        // Select on empty UDP socket with zero timeout returns 0 and clears bit.
        uint8_t* readfds = reinterpret_cast<uint8_t*>(f.tx_buf + 128);
        std::memset(readfds, 0, 128);
        readfds[udp_rx / 8] |= uint8_t(1u << (udp_rx % 8));
        GuestTimeVal* tv = reinterpret_cast<GuestTimeVal*>(f.tx_buf + 256);
        tv->tv_sec = 0;
        tv->tv_usec = 0;
        assert(int64_t(invoke("_ZN2nn6socket6SelectEiP6fd_setS2_S2_P7timeval",
                              {uint64_t(udp_rx + 1),
                               reinterpret_cast<uint64_t>(readfds),
                               0,
                               0,
                               reinterpret_cast<uint64_t>(tv)})) == 0);
        assert((readfds[udp_rx / 8] & uint8_t(1u << (udp_rx % 8))) == 0);

        // Send a loopback UDP datagram and verify Select (detail alias) reports readable.
        const char msg[] = "nncs";
        std::memcpy(f.tx_buf + 320, msg, 4);
        assert(int64_t(invoke("_ZN2nn6socket6SendToEiPKvmiPK8sockaddrj",
                              {uint64_t(udp_tx),
                               reinterpret_cast<uint64_t>(f.tx_buf + 320),
                               4,
                               0,
                               reinterpret_cast<uint64_t>(f.tx_buf),
                               sizeof(bind_addr)})) == 4);

        std::memset(readfds, 0, 128);
        readfds[udp_rx / 8] |= uint8_t(1u << (udp_rx % 8));
        tv->tv_sec = 1;
        tv->tv_usec = 0;
        assert(int64_t(invoke("_ZN2nn6socket6detail6SelectEiP6fd_setS3_S3_P7timeval",
                              {uint64_t(udp_rx + 1),
                               reinterpret_cast<uint64_t>(readfds),
                               0,
                               0,
                               reinterpret_cast<uint64_t>(tv)})) == 1);
        assert((readfds[udp_rx / 8] & uint8_t(1u << (udp_rx % 8))) != 0);

        assert(int64_t(invoke("nnsocketRecvFrom",
                              {uint64_t(udp_rx),
                               reinterpret_cast<uint64_t>(f.rx_buf),
                               64,
                               0x80,
                               0,
                               0})) == 4);
        assert(std::memcmp(f.rx_buf, msg, 4) == 0);

        // nfds == 0 sleep path returns 0.
        tv->tv_sec = 0;
        tv->tv_usec = 0;
        assert(int64_t(invoke("nnsocketSelect",
                              {0, 0, 0, 0, reinterpret_cast<uint64_t>(tv)})) == 0);

        // SendTo 127.0.0.2 succeeds (dual-loopback allowed).
        nx::GuestSockAddrIn nncs2_addr{};
        nncs2_addr.sin_len = sizeof(nx::GuestSockAddrIn);
        nncs2_addr.sin_family = AF_INET;
        nncs2_addr.sin_addr = 0x0200007fu;  // 127.0.0.2
        nncs2_addr.sin_port = bind_addr.sin_port;
        std::memcpy(f.tx_buf + 384, &nncs2_addr, sizeof(nncs2_addr));
        assert(int64_t(invoke("_ZN2nn6socket6SendToEiPKvmiPK8sockaddrj",
                              {uint64_t(udp_tx),
                               reinterpret_cast<uint64_t>(f.tx_buf + 320),
                               4,
                               0,
                               reinterpret_cast<uint64_t>(f.tx_buf + 384),
                               sizeof(nncs2_addr)})) == 4);

        // SendTo 8.8.8.8 is still rejected (loopback-only guard).
        nx::GuestSockAddrIn pub_addr{};
        pub_addr.sin_len = sizeof(nx::GuestSockAddrIn);
        pub_addr.sin_family = AF_INET;
        pub_addr.sin_addr = 0x08080808u;  // 8.8.8.8
        pub_addr.sin_port = htons(10025);
        std::memcpy(f.tx_buf + 448, &pub_addr, sizeof(pub_addr));
        assert(int64_t(invoke("_ZN2nn6socket6SendToEiPKvmiPK8sockaddrj",
                              {uint64_t(udp_tx),
                               reinterpret_cast<uint64_t>(f.tx_buf + 320),
                               4,
                               0,
                               reinterpret_cast<uint64_t>(f.tx_buf + 448),
                               sizeof(pub_addr)})) == -1);
        assert(int(invoke("_ZN2nn6socket12GetLastErrnoEv")) == 61);  // ECONNREFUSED

        assert(invoke("_ZN2nn6socket5CloseEi", {uint64_t(udp_rx)}) == 0);
        assert(invoke("_ZN2nn6socket5CloseEi", {uint64_t(udp_tx)}) == 0);
    }

    // 8. SIO_UDP_CONNRESET disabled: sending to unbound loopback port + RecvFrom(MSG_DONTWAIT)
    //    must return -1 with errno=11 (EAGAIN), NOT errno=104 (WSAECONNRESET).
    {
        int udp_cr = int(invoke("nnsocketSocket", {AF_INET, SOCK_DGRAM, IPPROTO_UDP}));
        assert(udp_cr >= 3);
        nx::GuestSockAddrIn dead_addr{};
        dead_addr.sin_len = sizeof(nx::GuestSockAddrIn);
        dead_addr.sin_family = AF_INET;
        dead_addr.sin_addr = 0x0100007fu;  // 127.0.0.1
        dead_addr.sin_port = htons(49999);
        std::memset(f.tx_buf + 512, 0x42, 16);
        std::memcpy(f.tx_buf + 544, &dead_addr, sizeof(dead_addr));
        assert(int64_t(invoke("nnsocketSendTo",
                              {uint64_t(udp_cr),
                               reinterpret_cast<uint64_t>(f.tx_buf + 512),
                               16,
                               0,
                               reinterpret_cast<uint64_t>(f.tx_buf + 544),
                               sizeof(dead_addr)})) == 16);
        Sleep(10);
        assert(int64_t(invoke("nnsocketRecvFrom",
                              {uint64_t(udp_cr),
                               reinterpret_cast<uint64_t>(f.rx_buf),
                               64,
                               0x80,
                               0,
                               0})) == -1);
        int err = int(invoke("_ZN2nn6socket12GetLastErrnoEv"));
        assert(err == 11);  // EAGAIN, NOT 104 (ECONNRESET)
        assert(invoke("_ZN2nn6socket5CloseEi", {uint64_t(udp_cr)}) == 0);
    }

    puts("PASS");
    return 0;
}
'''


def win_to_wsl(p: Path) -> str:
    s = str(p.resolve())
    drive = s[0].lower()
    rest = s[2:].replace("\\", "/")
    return f"/mnt/{drive}{rest}"


def main() -> int:
    # Build PRUDPLite v1 SYN packet bytes using Phase 1 encoder
    syn_pkt = PrudpLitePacket(
        packet_type=PKT_SYN,
        flags=FLAG_NEED_ACK,
        stream_types=0xAF,
        src_port=15,
        dst_port=1,
        fragment_id=0,
        seq_id=0,
        options={OPT_SUPPORTED_FUNCTIONS: struct.pack("<I", 0)},
        payload=b"hello-nex",
    )
    syn_hex = syn_pkt.encode().hex()

    # Start LocalNexServer in a background asyncio thread
    loop = asyncio.new_event_loop()
    server = LocalNexServer(auth_port=0, secure_port=0)
    ready = threading.Event()
    stop_ev = asyncio.Event()
    errors: list[BaseException] = []

    def server_thread() -> None:
        asyncio.set_event_loop(loop)

        async def runner() -> None:
            try:
                await server.start()
                ready.set()
                await stop_ev.wait()
            except BaseException as exc:
                errors.append(exc)
                ready.set()
            finally:
                await server.stop()

        loop.run_until_complete(runner())
        loop.close()

    t = threading.Thread(target=server_thread, daemon=True)
    t.start()
    assert ready.wait(timeout=5.0), "LocalNexServer failed to start"
    assert not errors, f"LocalNexServer error: {errors[0]}"

    try:
        with tempfile.TemporaryDirectory(prefix="local-nex-runtime-") as tmp:
            tmp_path = Path(tmp)
            driver_cpp = tmp_path / "driver.cpp"
            exe_path = tmp_path / "driver.exe"
            driver_cpp.write_text(DRIVER_CPP, encoding="utf-8")

            cxx = Path(r"D:\nintendo\llvm-mingw-win\bin\x86_64-w64-mingw32-clang++.exe")
            assert cxx.is_file(), f"Missing native compiler: {cxx}"
            compile_cmd = [
                str(cxx),
                "-std=c++20",
                "-O2",
                "-DNX_BASE=0x7100000000ULL",
                f"-I{RUNTIME_INC}",
                f"-I{RUNTIME_SRC}",
                str(driver_cpp),
                str(RUNTIME_SRC / "local_nex.cpp"),
                "-lws2_32",
                "-static",
                "-o",
                str(exe_path),
            ]
            print("Compiling:", " ".join(compile_cmd))
            subprocess.run(compile_cmd, check=True)

            env = os.environ.copy()
            env.pop("NX_LAN_PEER", None)
            env["NX_LOCAL_NEX_SERVER"] = f"127.0.0.1:{server.actual_auth_port}"

            proc = subprocess.run(
                [str(exe_path), syn_hex],
                env=env,
                capture_output=True,
                text=True,
                timeout=15,
                check=False,
            )
            print(proc.stdout)
            if proc.stderr:
                print(proc.stderr, file=sys.stderr)
            assert proc.returncode == 0, f"driver failed with rc={proc.returncode}"
            assert "PASS" in proc.stdout

            # Decode and verify PRUDPLite v1 SYN|ACK response using Phase 1 decoder
            ack_line = [
                line for line in proc.stdout.splitlines() if line.startswith("PRUDP_ACK_HEX=")
            ]
            assert ack_line, "missing PRUDP_ACK_HEX line"
            ack_bytes = bytes.fromhex(ack_line[0].split("=", 1)[1])
            ack = PrudpLitePacket.decode(ack_bytes)
            assert ack.packet_type == PKT_SYN, f"unexpected pkt type: {ack.packet_type}"
            assert ack.flags & FLAG_ACK, f"missing FLAG_ACK in flags={ack.flags:#x}"
            assert ack.stream_types == 0xFA, f"expected swapped stream_types 0xFA, got {ack.stream_types:#x}"
            assert ack.src_port == 1 and ack.dst_port == 15
            assert ack.fragment_id == 0
            print(
                f"Verified SYN|ACK from LocalNexServer: st=0x{ack.stream_types:02x} "
                f"src={ack.src_port} dst={ack.dst_port} flags={ack.flags:#x}"
            )
    finally:
        loop.call_soon_threadsafe(stop_ev.set)
        t.join(timeout=5.0)

    print("test-local-nex-runtime: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
