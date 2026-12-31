#include "local_nex.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
#include <windows.h>
#define SECURITY_WIN32
#include <sspi.h>
#include <schannel.h>
#include <wincrypt.h>
#include <nx/runtime.h>
#include "rustendo.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace nx::local_nex {
namespace {

constexpr uint32_t kLoopbackNet = 0x0100007fu;       // 127.0.0.1 in network byte order (LE host)
constexpr uint32_t kNncs2LoopbackNet = 0x0200007fu;  // 127.0.0.2 in network byte order (LE host)
constexpr uint32_t kPlaceholderServerNet = 0x010012c6u;  // 198.18.0.1
constexpr uint32_t kPlaceholderNatNet = 0x020012c6u;     // 198.18.0.2

std::atomic<bool> g_rustendo_mode{false};
std::string g_rustendo_server_host;
std::string g_rustendo_nat_host;
uint32_t g_rustendo_server_net = kPlaceholderServerNet;
uint32_t g_rustendo_nat_net = kPlaceholderNatNet;
uint32_t g_online_local_ip_net = 0;
bool g_rustendo_server_is_v6 = false;
bool g_rustendo_nat_is_v6 = false;
sockaddr_in6 g_rustendo_server_v6{};
sockaddr_in6 g_rustendo_nat_v6{};
std::mutex g_sch_cred_mu;
CredHandle g_sch_cred{};
bool g_sch_cred_ok = false;

bool is_loopback_net(uint32_t net_addr) {
    return (ntohl(net_addr) & 0xff000000u) == 0x7f000000u;
}

bool is_allowed_net(uint32_t net_addr) {
    if (is_loopback_net(net_addr)) return true;
    if (!g_rustendo_mode.load()) return false;
    return net_addr == g_rustendo_server_net || net_addr == g_rustendo_nat_net;
}

// Online mode permits UDP traffic (Legacy Pia P2P peers, Pia relay, NNCS, NEX) to
// remote IPv4 endpoints while keeping TCP restricted to resolved provider hosts
// and local-NEX mode strictly loopback-only.
bool is_allowed_for_socket(uint32_t net_addr, int sock_type) {
    if (is_allowed_net(net_addr)) return true;
    if (g_rustendo_mode.load() && sock_type == SOCK_DGRAM && net_addr != 0) return true;
    return false;
}

uint32_t probe_outbound_local_ipv4(uint32_t dst_net) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return kLoopbackNet;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = (dst_net != 0 && !is_loopback_net(dst_net)) ? dst_net : htonl(0x01010101u);
    dst.sin_port = htons(443);
    uint32_t out = kLoopbackNet;
    if (connect(s, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst)) == 0) {
        sockaddr_in local{};
        int len = sizeof(local);
        if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0 &&
            local.sin_addr.s_addr != 0) {
            out = local.sin_addr.s_addr;
        }
    }
    closesocket(s);
    return out;
}

bool ends_with_ci(const std::string& s, const char* suffix) {
    size_t slen = std::strlen(suffix);
    if (s.size() < slen) return false;
    size_t off = s.size() - slen;
    for (size_t i = 0; i < slen; ++i) {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

uint32_t resolve_host_net(const std::string& node) {
    if (!g_rustendo_mode.load()) {
        return (node.find("nncs2") != std::string::npos) ? kNncs2LoopbackNet : kLoopbackNet;
    }
    if (node.find("nncs2") != std::string::npos) return g_rustendo_nat_net;
    if (node.find("nncs1") != std::string::npos || ends_with_ci(node, ".nintendo.net") ||
        node == g_rustendo_server_host) {
        return g_rustendo_server_net;
    }
    if (node == g_rustendo_nat_host) return g_rustendo_nat_net;
    return g_rustendo_server_net;
}

const char* loopback_ip_str(uint32_t net_addr) {
    if (!g_rustendo_mode.load())
        return (net_addr == kNncs2LoopbackNet) ? "127.0.0.2" : "127.0.0.1";
    thread_local char buf[INET_ADDRSTRLEN]{};
    in_addr a{};
    a.s_addr = net_addr;
    InetNtopA(AF_INET, &a, buf, sizeof(buf));
    return buf;
}
constexpr uint64_t kFakeNsaId = 0x1234ABCD5678EF90ull;
constexpr char kFakeJwt[] =
    "eyJhbGciOiJSUzI1NiJ9.eyJzdWIiOiIxMjM0YWJjZDU2NzhlZjkwIn0.localnex";

constexpr int kErrBadFd = 9;
constexpr int kErrAgain = 11;
constexpr int kErrFault = 14;
constexpr int kErrInvalid = 22;
constexpr int kErrConnRefused = 61;  // BSD Switch ECONNREFUSED per Phase 2 contract

constexpr uint32_t kSslResultErr = 0xda7bu;
constexpr uint32_t kSslResultNull = 0xe27bu;
constexpr uint32_t kSslResultWouldBlock = 0x1987bu;

constexpr int kFGetFl = 3;
constexpr int kFSetFl = 4;
constexpr int kONonBlock = 0x800;

constexpr int kMaxSockets = 128;
constexpr int kMaxSslConns = 64;
constexpr int kAddrInfoPoolSize = 32;
constexpr int kMaxNtcTasks = 16;

struct GuestSockAddrIn {
    uint8_t sin_len;
    uint8_t sin_family;
    uint16_t sin_port;  // network byte order
    uint32_t sin_addr;  // network byte order
    uint8_t sin_zero[8];
};
static_assert(sizeof(GuestSockAddrIn) == 16);

struct GuestPollFd {
    int32_t fd;
    int16_t events;
    int16_t revents;
};
static_assert(sizeof(GuestPollFd) == 8);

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

struct GuestHostEnt {
    uint64_t h_name;
    uint64_t h_aliases;
    int32_t h_addrtype;
    int32_t h_length;
    uint64_t h_addr_list;
};

struct AddrInfoSlot {
    bool in_use = false;
    GuestAddrInfo info{};
    GuestSockAddrIn addr{};
    char canon[256]{};
};

struct SocketEntry {
    int fd = -1;
    SOCKET handle = INVALID_SOCKET;
    int type = SOCK_STREAM;
    int host_family = AF_INET;
    bool nonblocking = false;
    std::atomic<bool> closed{false};
};

struct SslConnEntry {
    bool in_use = false;
    uint32_t id = 0;
    uint64_t conn_ptr = 0;
    int fd = -1;
    bool nonblocking = false;
    bool tls_active = false;
    bool handshake_done = false;
    bool ctxt_init = false;
    bool spki_verified = false;
    std::string hostname;
    CtxtHandle ctxt{};
    SecPkgContext_StreamSizes stream_sizes{};
    std::vector<char> enc_in;
    std::vector<char> dec_out;
};

std::atomic<bool> g_active{false};
uint16_t g_auth_port = 0;
thread_local int g_last_errno = 0;

std::mutex g_sock_mu;
std::array<std::shared_ptr<SocketEntry>, kMaxSockets> g_sockets{};

std::mutex g_ssl_mu;
std::array<SslConnEntry, kMaxSslConns> g_ssl_conns{};
uint32_t g_next_ssl_id = 1;

struct NtcEventSlot {
    bool in_use = false;
    bool initialized = false;
    uint64_t task_ptr = 0;
    alignas(16) uint8_t event[0x80]{};
};

std::mutex g_ai_mu;
std::array<AddrInfoSlot, kAddrInfoPoolSize> g_ai_pool{};

std::mutex g_ntc_mu;
std::array<NtcEventSlot, kMaxNtcTasks> g_ntc_events{};
std::atomic<bool> g_ntc_start_logged{false};
std::atomic<uint32_t> g_trace_nsd{0};
std::atomic<uint32_t> g_trace_nifm_submit{0};
std::atomic<uint32_t> g_trace_nifm_submit_wait{0};
std::atomic<uint32_t> g_trace_nifm_handle_result{0};
std::atomic<uint32_t> g_trace_acc_is_nsa_avail{0};
std::atomic<uint32_t> g_trace_acc_ensure_nsa_avail{0};
std::atomic<uint32_t> g_trace_acc_get_nsa_id{0};
std::atomic<uint32_t> g_trace_acc_ensure_token_async{0};
std::atomic<uint32_t> g_trace_acc_token{0};
std::atomic<uint32_t> g_trace_getaddrinfo{0};
std::atomic<uint32_t> g_trace_socket{0};
std::atomic<uint32_t> g_trace_bind{0};
std::atomic<uint32_t> g_trace_connect{0};
std::atomic<uint32_t> g_trace_gethostbyname{0};
std::atomic<uint32_t> g_trace_ssl_ctx_create{0};
std::atomic<uint32_t> g_trace_ssl_ctx_get_id{0};
std::atomic<uint32_t> g_trace_ssl_import_pki{0};
std::atomic<uint32_t> g_trace_ssl_conn_create{0};
std::atomic<uint32_t> g_trace_ssl_conn_set_fd{0};
std::atomic<uint32_t> g_trace_ssl_set_io_mode{0};
std::atomic<uint32_t> g_trace_ssl_handshake{0};
std::atomic<uint32_t> g_trace_ssl_write{0};
std::atomic<uint32_t> g_trace_ssl_read{0};
std::atomic<uint32_t> g_trace_ssl_pending{0};
std::atomic<uint32_t> g_trace_poll{0};
std::atomic<uint32_t> g_trace_select{0};
std::atomic<uint32_t> g_trace_send{0};
std::atomic<uint32_t> g_trace_recv{0};
std::atomic<uint32_t> g_trace_sendto{0};
std::atomic<uint32_t> g_trace_sendto_other{0};
std::atomic<uint32_t> g_trace_recvfrom{0};
std::atomic<uint64_t> g_next_ssl_ctx_id{1};
std::atomic<uint32_t> g_next_cancel_handle{1};

// Static storage for GetHostByName (single loopback entry).
char g_hostent_name[256] = "127.0.0.1";
uint32_t g_hostent_addr = kLoopbackNet;
uint64_t g_hostent_aliases[1] = {0};
uint64_t g_hostent_addr_list[2] = {0, 0};
GuestHostEnt g_hostent{};

// Static buffer for InetNtoa.
thread_local char g_ntoa_buf[32]{};

bool in_static_pool(uint64_t p, uint64_t n) {
    auto ai_base = reinterpret_cast<uint64_t>(g_ai_pool.data());
    auto ai_end = ai_base + sizeof(g_ai_pool);
    if (p >= ai_base && p <= ai_end && n <= (ai_end - p)) return true;
    auto ntc_base = reinterpret_cast<uint64_t>(g_ntc_events.data());
    auto ntc_end = ntc_base + sizeof(g_ntc_events);
    return p >= ntc_base && p <= ntc_end && n <= (ntc_end - p);
}

bool region(uint64_t p, uint64_t n, unsigned access) {
    if (!n) return true;
    if (!p || p > UINT64_MAX - n) return false;
    if ((access & 2) == 0 && in_static_pool(p, n)) return true;
    auto r = vm_query(p);
    return (r.perm & access) == access && p >= r.addr && n <= r.size &&
           p - r.addr <= r.size - n;
}

template <class T>
bool read_at(uint64_t p, T& out) {
    if (!region(p, sizeof(T), 1)) return false;
    std::memcpy(&out, reinterpret_cast<const void*>(p), sizeof(T));
    return true;
}

template <class T>
bool write_at(uint64_t p, const T& val) {
    if (!region(p, sizeof(T), 2)) return false;
    std::memcpy(reinterpret_cast<void*>(p), &val, sizeof(T));
    return true;
}

bool read_cstr(uint64_t p, std::string& out, size_t max_len = 512) {
    if (!p) return false;
    out.clear();
    for (size_t i = 0; i < max_len; ++i) {
        char ch = 0;
        if (!read_at(p + i, ch)) return false;
        if (!ch) return true;
        out.push_back(ch);
    }
    return true;
}

int map_wsa_errno(int e) {
    switch (e) {
        case WSAEINTR: case WSA_OPERATION_ABORTED: return 4;
        case WSAEBADF: return 9;
        case WSAEACCES: return 13;
        case WSAEFAULT: return 14;
        case WSAEINVAL: return 22;
        case WSAEMFILE: return 24;
        case WSAEWOULDBLOCK: return kErrAgain;
        case WSAEINPROGRESS: return 115;
        case WSAEALREADY: return 114;
        case WSAENOTSOCK: return 88;
        case WSAEDESTADDRREQ: return 89;
        case WSAEMSGSIZE: return 90;
        case WSAEPROTOTYPE: return 91;
        case WSAENOPROTOOPT: return 92;
        case WSAEPROTONOSUPPORT: return 93;
        case WSAESOCKTNOSUPPORT: return 94;
        case WSAEOPNOTSUPP: return 95;
        case WSAEPFNOSUPPORT: return 96;
        case WSAEAFNOSUPPORT: return 97;
        case WSAEADDRINUSE: return 98;
        case WSAEADDRNOTAVAIL: return 99;
        case WSAENETDOWN: return 100;
        case WSAENETUNREACH: return 101;
        case WSAENETRESET: return 102;
        case WSAECONNABORTED: return 103;
        case WSAECONNRESET: return 104;
        case WSAENOBUFS: return 105;
        case WSAEISCONN: return 106;
        case WSAENOTCONN: return 107;
        case WSAESHUTDOWN: return 108;
        case WSAETIMEDOUT: return 110;
        case WSAECONNREFUSED: return kErrConnRefused;
        default: return 5;
    }
}

void fail(CPU& c, int err) {
    g_last_errno = err;
    c.x[0] = uint64_t(-1);
}

void host_fail(CPU& c, int wsa_err) { fail(c, map_wsa_errno(wsa_err)); }
void ok(CPU& c) { c.x[0] = 0; }
void one(CPU& c) { c.x[0] = 1; }

std::shared_ptr<SocketEntry> lookup_fd(int fd) {
    if (fd < 3 || fd >= 3 + kMaxSockets) return nullptr;
    std::lock_guard<std::mutex> lk(g_sock_mu);
    auto s = g_sockets[fd - 3];
    if (!s || s->closed.load()) return nullptr;
    return s;
}

int alloc_fd(SOCKET handle, int type) {
    std::lock_guard<std::mutex> lk(g_sock_mu);
    for (int i = 0; i < kMaxSockets; ++i) {
        if (!g_sockets[i] || g_sockets[i]->closed.load()) {
            auto e = std::make_shared<SocketEntry>();
            e->fd = i + 3;
            e->handle = handle;
            e->type = type;
            g_sockets[i] = e;
            return e->fd;
        }
    }
    return -1;
}

bool parse_server_env(const char* env_value, uint16_t& out_port) {
    std::string s(env_value);
    auto colon = s.rfind(':');
    if (colon == std::string::npos) return false;
    std::string host = s.substr(0, colon);
    std::string port_str = s.substr(colon + 1);
    if (host != "127.0.0.1") return false;
    if (port_str.empty() || port_str.size() > 5) return false;
    unsigned long port = 0;
    for (char ch : port_str) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
        port = port * 10 + unsigned(ch - '0');
    }
    if (port < 1 || port > 65535) return false;
    out_port = static_cast<uint16_t>(port);
    return true;
}

void write_guest_sockaddr(uint64_t dst, uint64_t len_ptr, const sockaddr_in& src) {
    if (!dst || !len_ptr) return;
    uint32_t cap = 0;
    if (!read_at(len_ptr, cap)) return;
    GuestSockAddrIn g{};
    g.sin_len = sizeof(GuestSockAddrIn);
    g.sin_family = AF_INET;
    g.sin_port = src.sin_port;
    g.sin_addr = src.sin_addr.s_addr;
    uint32_t to_copy = std::min<uint32_t>(cap, sizeof(g));
    if (to_copy && region(dst, to_copy, 2))
        std::memcpy(reinterpret_cast<void*>(dst), &g, to_copy);
    write_at(len_ptr, uint32_t(sizeof(g)));
}

// ---- nn::nifm ---------------------------------------------------------------

void nifm_primary_ip(CPU& c) {
    const uint32_t ip = (g_rustendo_mode.load() && g_online_local_ip_net != 0)
                            ? g_online_local_ip_net
                            : kLoopbackNet;
    if (!write_at(c.x[0], ip)) {
        c.x[0] = (3400u << 9) | 110u;
        return;
    }
    c.x[0] = 0;
}

void nifm_ip_config(CPU& c) {
    const bool online = g_rustendo_mode.load() && g_online_local_ip_net != 0;
    const uint32_t ip = online ? g_online_local_ip_net : kLoopbackNet;
    const uint32_t mask = online ? htonl(0xffffff00u) : htonl(0xff000000u);
    const uint32_t gw = online ? ((ip & mask) | htonl(1u)) : kLoopbackNet;
    const uint32_t vals[5] = {
        ip,
        mask,
        gw,
        gw,
        0u,
    };
    for (int i = 0; i < 5; ++i) {
        if (c.x[i] && !write_at(c.x[i], vals[i])) {
            c.x[0] = (3400u << 9) | 110u;
            return;
        }
    }
    c.x[0] = 0;
}

void nifm_proxy_setting(CPU& c) {
    // sizeof(nn::nifm::ProxySetting) == 0xaa; never touch bytes >= 0xaa.
    constexpr size_t kProxySettingSize = 0xaa;
    if (c.x[0] && region(c.x[0], kProxySettingSize, 2))
        std::memset(reinterpret_cast<void*>(c.x[0]), 0, kProxySettingSize);
    c.x[0] = 0;
}

void nifm_submit_request(CPU& c) {
    if (g_trace_nifm_submit.fetch_add(1) < 16)
        log("[local-nex] nifm::SubmitNetworkRequest lr=%#llx",
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void nifm_submit_request_and_wait(CPU& c) {
    if (g_trace_nifm_submit_wait.fetch_add(1) < 16)
        log("[local-nex] nifm::SubmitNetworkRequestAndWait lr=%#llx",
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void nifm_handle_request_result(CPU& c) {
    if (g_trace_nifm_handle_result.fetch_add(1) < 16)
        log("[local-nex] nifm::HandleNetworkRequestResult lr=%#llx",
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

// ---- nn::nsd ----------------------------------------------------------------

void nsd_resolve(CPU& c) {
    std::string in;
    if (!read_cstr(c.x[1], in, 255)) {
        c.x[0] = 1;
        return;
    }
    std::string out;
    out.reserve(256);
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%') {
            if (i + 1 < in.size() && in[i + 1] == '%') ++i;
            out += "lp1";
        } else {
            out.push_back(in[i]);
        }
    }
    if (out.size() >= 256) out.resize(255);
    if (!c.x[0] || !region(c.x[0], 256, 2)) {
        c.x[0] = 1;
        return;
    }
    auto* dst = reinterpret_cast<char*>(c.x[0]);
    std::memset(dst, 0, 256);
    std::memcpy(dst, out.data(), out.size());
    if (g_trace_nsd.fetch_add(1) < 16)
        log("[local-nex] nsd resolve '%s' -> '%s'", in.c_str(), out.c_str());
    c.x[0] = 0;
}

// ---- nn::account ------------------------------------------------------------

void acc_is_nsa_available(CPU& c) {
    if (c.x[0]) write_at<uint8_t>(c.x[0], 1);
    if (g_trace_acc_is_nsa_avail.fetch_add(1) < 16)
        log("[local-nex] account::IsNetworkServiceAccountAvailable -> 1 lr=%#llx",
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void acc_ensure_nsa_available(CPU& c) {
    if (g_trace_acc_ensure_nsa_avail.fetch_add(1) < 16)
        log("[local-nex] account::EnsureNetworkServiceAccountAvailable lr=%#llx",
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void acc_get_nsa_id(CPU& c) {
    if (c.x[0]) write_at<uint64_t>(c.x[0], kFakeNsaId);
    if (g_trace_acc_get_nsa_id.fetch_add(1) < 16)
        log("[local-nex] account::GetNetworkServiceAccountId -> %#llx lr=%#llx",
            static_cast<unsigned long long>(kFakeNsaId),
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void acc_ensure_id_token_cache_async(CPU& c) {
    if (g_trace_acc_ensure_token_async.fetch_add(1) < 16)
        log("[local-nex] account::EnsureNetworkServiceAccountIdTokenCacheAsync lr=%#llx",
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void acc_load_id_token_cache(CPU& c) {
    // (size_t* out_len, char* buf, size_t buf_size, const UserHandle&)
    std::string live_tok;
    const char* tok_ptr = kFakeJwt;
    size_t token_len = sizeof(kFakeJwt) - 1;
    if (g_rustendo_mode.load()) {
        live_tok = nx::rustendo::get_id_token();
        if (!live_tok.empty()) {
            tok_ptr = live_tok.c_str();
            token_len = live_tok.size();
        } else {
            log("[local-nex] rustendo: id-token unavailable");
            c.x[0] = 1;
            return;
        }
    }
    if (c.x[0]) write_at<uint64_t>(c.x[0], token_len);
    if (c.x[1] && c.x[2] > 0) {
        size_t copy = std::min<size_t>(token_len, size_t(c.x[2]));
        if (region(c.x[1], copy, 2)) {
            std::memcpy(reinterpret_cast<void*>(c.x[1]), tok_ptr, copy);
            if (copy < size_t(c.x[2]) && region(c.x[1] + copy, 1, 2))
                reinterpret_cast<char*>(c.x[1])[copy] = '\0';
        }
    }
    if (g_trace_acc_token.fetch_add(1) < 16)
        log("[local-nex] acc load id token cache len=%zu", token_len);
    c.x[0] = 0;
}

void acc_async_has_done(CPU& c) {
    // (AsyncContext* this, bool* out)
    if (c.x[1]) write_at<uint8_t>(c.x[1], 1);
    c.x[0] = 0;
}

void init_and_signal_system_event(CPU& c, uint64_t ev) {
    if (!ev) return;
    uint64_t create = find_symbol(
        "_ZN2nn2os17CreateSystemEventEPNS0_15SystemEventTypeENS0_14EventClearModeEb");
    if (create) {
        CPU call_cpu = c;
        call_cpu.x[0] = ev;
        call_cpu.x[1] = 1;  // ManualClear
        call_cpu.x[2] = 0;  // not inter-process
        call(call_cpu, create);
        uint64_t signal = find_symbol(
            "_ZN2nn2os17SignalSystemEventEPNS0_15SystemEventTypeE");
        if (signal) {
            call_cpu.x[0] = ev;
            call(call_cpu, signal);
        }
    }
}

void signal_system_event(CPU& c, uint64_t ev) {
    if (!ev) return;
    uint64_t signal = find_symbol(
        "_ZN2nn2os17SignalSystemEventEPNS0_15SystemEventTypeE");
    if (signal) {
        CPU call_cpu = c;
        call_cpu.x[0] = ev;
        call(call_cpu, signal);
    }
}

void acc_async_get_system_event(CPU& c) {
    // (AsyncContext* this, nn::os::SystemEvent* out)
    init_and_signal_system_event(c, c.x[1]);
    c.x[0] = 0;
}

// ---- nn::friends ------------------------------------------------------------

void friends_get_friend_list(CPU& c) {
    // (int* outCount, Friend*, Uid const&, int, int, FriendFilter const&) -> nn::Result
    if (c.x[0]) write_at<int32_t>(c.x[0], 0);
    log("[local-nex] friends::GetFriendList -> 0");
    c.x[0] = 0;
}

void friends_get_play_history_key(CPU& c) {
    // (PlayHistoryRegistrationKey* outKey, Uid const&, bool) -> nn::Result
    constexpr size_t kPlayHistoryKeySize = 0x40;
    if (c.x[0] && region(c.x[0], kPlayHistoryKeySize, 2))
        std::memset(reinterpret_cast<void*>(c.x[0]), 0, kPlayHistoryKeySize);
    c.x[0] = 0;
}

void friends_update_friend_info(CPU& c) {
    // (Friend*, Uid const&, NetworkServiceAccountId const*, int) -> nn::Result
    c.x[0] = 0;
}

void friends_notif_pop(CPU& c) {
    c.x[0] = 0x2EE202;  // nn::Result: no notification queued
}

// ---- nn::time AsyncEnsureNetworkClockAvailabilityTask -----------------------

NtcEventSlot* get_or_alloc_ntc_slot_locked(uint64_t task_ptr) {
    for (auto& s : g_ntc_events) {
        if (s.in_use && s.task_ptr == task_ptr) return &s;
    }
    for (auto& s : g_ntc_events) {
        if (!s.in_use) {
            s.in_use = true;
            s.initialized = false;
            s.task_ptr = task_ptr;
            std::memset(s.event, 0, sizeof(s.event));
            return &s;
        }
    }
    return &g_ntc_events[0];
}

void ntc_task_ctor(CPU& c) {
    if (c.x[0] && region(c.x[0], 0x81, 2))
        std::memset(reinterpret_cast<void*>(c.x[0]), 0, 0x81);
    c.x[0] = 0;
}

void ntc_task_init(CPU& c) {
    uint64_t ev = 0;
    {
        std::lock_guard<std::mutex> lk(g_ntc_mu);
        auto* s = get_or_alloc_ntc_slot_locked(c.x[0]);
        s->initialized = true;
        ev = reinterpret_cast<uint64_t>(s->event);
    }
    init_and_signal_system_event(c, ev);
    if (c.x[0] && region(c.x[0] + 0x80, 1, 2))
        write_at<uint8_t>(c.x[0] + 0x80, 1);
    c.x[0] = 0;
}

void ntc_task_get_finish_event(CPU& c) {
    uint64_t ev = 0;
    bool need_init = false;
    {
        std::lock_guard<std::mutex> lk(g_ntc_mu);
        auto* s = get_or_alloc_ntc_slot_locked(c.x[0]);
        ev = reinterpret_cast<uint64_t>(s->event);
        if (!s->initialized) {
            s->initialized = true;
            need_init = true;
        }
    }
    if (need_init) init_and_signal_system_event(c, ev);
    c.x[0] = ev;
}

void ntc_task_start(CPU& c) {
    uint64_t ev = 0;
    bool need_init = false;
    {
        std::lock_guard<std::mutex> lk(g_ntc_mu);
        auto* s = get_or_alloc_ntc_slot_locked(c.x[0]);
        ev = reinterpret_cast<uint64_t>(s->event);
        if (!s->initialized) {
            s->initialized = true;
            need_init = true;
        }
    }
    if (need_init) {
        init_and_signal_system_event(c, ev);
    } else {
        signal_system_event(c, ev);
    }
    if (!g_ntc_start_logged.exchange(true)) {
        log("[local-nex] AsyncEnsureNetworkClockAvailabilityTask::StartTask -> ok");
    }
    c.x[0] = 0;
}

// ---- nn::socket -------------------------------------------------------------

void sock_initialize(CPU& c) {
    WSADATA data{};
    int r = WSAStartup(MAKEWORD(2, 2), &data);
    c.x[0] = r == 0 ? 0 : uint64_t(-1);
}

void sock_socket(CPU& c) {
    int domain = int(c.x[0]);
    int type = int(c.x[1]);
    int proto = int(c.x[2]);
    int base_type = type & 0xf;
    bool nonblock = (type & 0x20000000) != 0 || (type & 0x800) != 0;
    if (domain != AF_INET || (base_type != SOCK_STREAM && base_type != SOCK_DGRAM)) {
        fail(c, 97);  // EAFNOSUPPORT
        if (g_trace_socket.fetch_add(1) < 32)
            log("[local-nex] socket domain=%d type=%#x proto=%d -> fd=-1 errno=%d",
                domain, type, proto, g_last_errno);
        return;
    }
    int host_family = (g_rustendo_mode.load() && (g_rustendo_server_is_v6 || g_rustendo_nat_is_v6))
                          ? AF_INET6
                          : AF_INET;
    SOCKET s = socket(host_family, base_type, proto);
    if (s == INVALID_SOCKET) {
        host_fail(c, WSAGetLastError());
        if (g_trace_socket.fetch_add(1) < 32)
            log("[local-nex] socket domain=%d type=%#x proto=%d -> fd=-1 errno=%d",
                domain, type, proto, g_last_errno);
        return;
    }
    if (host_family == AF_INET6) {
        DWORD v6only = 0;
        setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&v6only), sizeof(v6only));
    }
    if (base_type == SOCK_DGRAM) {
        BOOL bNewBehavior = FALSE;
        DWORD dwBytes = 0;
        WSAIoctl(s, SIO_UDP_CONNRESET, &bNewBehavior, sizeof(bNewBehavior),
                 nullptr, 0, &dwBytes, nullptr, nullptr);
    }
    if (nonblock) {
        u_long mode = 1;
        ioctlsocket(s, FIONBIO, &mode);
    }
    int fd = alloc_fd(s, base_type);
    if (fd < 0) {
        closesocket(s);
        fail(c, 24);  // EMFILE
        if (g_trace_socket.fetch_add(1) < 32)
            log("[local-nex] socket domain=%d type=%#x proto=%d -> fd=-1 errno=%d",
                domain, type, proto, g_last_errno);
        return;
    }
    if (base_type == SOCK_DGRAM) {
        BOOL bNewBehavior = FALSE;
        DWORD dwBytes = 0;
        WSAIoctl(s, SIO_UDP_CONNRESET, &bNewBehavior, sizeof(bNewBehavior),
                 nullptr, 0, &dwBytes, nullptr, nullptr);
    }
    if (auto entry = lookup_fd(fd)) {
        entry->host_family = host_family;
        if (nonblock) entry->nonblocking = true;
    }
    if (g_trace_socket.fetch_add(1) < 32)
        log("[local-nex] socket domain=%d type=%#x proto=%d -> fd=%d errno=0",
            domain, type, proto, fd);
    c.x[0] = uint64_t(fd);
}

void sock_connect(CPU& c) {
    int fd = int(c.x[0]);
    auto s = lookup_fd(fd);
    if (!s) {
        fail(c, kErrBadFd);
        if (g_trace_connect.fetch_add(1) < 32)
            log("[local-nex] connect fd=%d family=0 ip=0.0.0.0 port=0 -> rc=-1 errno=%d",
                fd, g_last_errno);
        return;
    }
    GuestSockAddrIn ga{};
    if (!read_at(c.x[1], ga) || uint32_t(c.x[2]) < sizeof(GuestSockAddrIn)) {
        fail(c, kErrFault);
        if (g_trace_connect.fetch_add(1) < 32)
            log("[local-nex] connect fd=%d family=0 ip=0.0.0.0 port=0 -> rc=-1 errno=%d",
                fd, g_last_errno);
        return;
    }
    const auto* ip = reinterpret_cast<const uint8_t*>(&ga.sin_addr);
    uint16_t orig_port = ntohs(ga.sin_port);
    // STRICT LOOPBACK GUARD for local NEX; online mode allows resolved endpoints + P2P UDP.
    if (ga.sin_family != AF_INET || !is_allowed_for_socket(ga.sin_addr, s->type)) {
        fail(c, kErrConnRefused);
        if (g_trace_connect.fetch_add(1) < 32)
            log("[local-nex] connect fd=%d family=%u ip=%u.%u.%u.%u port=%u -> rc=-1 errno=%d (BLOCKED)",
                fd, ga.sin_family, ip[0], ip[1], ip[2], ip[3], orig_port, g_last_errno);
        return;
    }
    uint16_t dst_port = (!g_rustendo_mode.load() && (orig_port == 443 || orig_port == 80))
                            ? g_auth_port
                            : orig_port;
    int rc = 0;
    if (s->host_family == AF_INET6) {
        sockaddr_in6 ha6{};
        if (g_rustendo_server_is_v6 && ga.sin_addr == g_rustendo_server_net) {
            ha6 = g_rustendo_server_v6;
        } else if (g_rustendo_nat_is_v6 && ga.sin_addr == g_rustendo_nat_net) {
            ha6 = g_rustendo_nat_v6;
        } else {
            ha6.sin6_family = AF_INET6;
            uint8_t mapped[16]{};
            mapped[10] = 0xff;
            mapped[11] = 0xff;
            std::memcpy(mapped + 12, &ga.sin_addr, 4);
            std::memcpy(&ha6.sin6_addr, mapped, 16);
        }
        ha6.sin6_port = htons(dst_port);
        rc = connect(s->handle, reinterpret_cast<const sockaddr*>(&ha6), sizeof(ha6));
    } else {
        sockaddr_in ha{};
        ha.sin_family = AF_INET;
        ha.sin_addr.s_addr = ga.sin_addr;
        ha.sin_port = htons(dst_port);
        rc = connect(s->handle, reinterpret_cast<const sockaddr*>(&ha), sizeof(ha));
    }
    if (rc == SOCKET_ERROR) {
        host_fail(c, WSAGetLastError());
        if (g_trace_connect.fetch_add(1) < 32)
            log("[local-nex] connect fd=%d family=%u ip=%u.%u.%u.%u port=%u -> rc=-1 errno=%d",
                fd, ga.sin_family, ip[0], ip[1], ip[2], ip[3], dst_port, g_last_errno);
        return;
    }
    if (g_trace_connect.fetch_add(1) < 32)
        log("[local-nex] connect fd=%d family=%u ip=%u.%u.%u.%u port=%u -> rc=0 errno=0",
            fd, ga.sin_family, ip[0], ip[1], ip[2], ip[3], dst_port);
    c.x[0] = 0;
}

void sock_bind(CPU& c) {
    int fd = int(c.x[0]);
    auto s = lookup_fd(fd);
    if (!s) return fail(c, kErrBadFd);
    GuestSockAddrIn ga{};
    if (!read_at(c.x[1], ga) || uint32_t(c.x[2]) < sizeof(GuestSockAddrIn))
        return fail(c, kErrFault);
    uint16_t port = ntohs(ga.sin_port);
    const bool online = g_rustendo_mode.load();
    const bool bind_addr_ok = (ga.sin_addr == 0) || is_loopback_net(ga.sin_addr) ||
                              (online && g_online_local_ip_net != 0 && ga.sin_addr == g_online_local_ip_net);
    if (ga.sin_family != AF_INET || !bind_addr_ok) {
        fail(c, kErrConnRefused);
        if (g_trace_bind.fetch_add(1) < 16) {
            char ip_buf[INET_ADDRSTRLEN]{};
            in_addr a{};
            a.s_addr = ga.sin_addr;
            InetNtopA(AF_INET, &a, ip_buf, sizeof(ip_buf));
            log("[local-nex] bind fd=%d ip=%s port=%u -> rc=-1 errno=%d (BLOCKED)",
                fd, ip_buf, port, g_last_errno);
        }
        return;
    }
    int brc = 0;
    char ip_buf[INET_ADDRSTRLEN]{};
    if (s->host_family == AF_INET6) {
        sockaddr_in6 ha6{};
        ha6.sin6_family = AF_INET6;
        ha6.sin6_addr = in6addr_any;
        ha6.sin6_port = ga.sin_port;
        std::snprintf(ip_buf, sizeof(ip_buf), "::");
        brc = bind(s->handle, reinterpret_cast<const sockaddr*>(&ha6), sizeof(ha6));
    } else {
        sockaddr_in ha{};
        ha.sin_family = AF_INET;
        // In online mode, 0.0.0.0 must stay INADDR_ANY so ephemeral UDP sockets can reach peers/servers.
        ha.sin_addr.s_addr = online ? ga.sin_addr : ((ga.sin_addr != 0) ? ga.sin_addr : kLoopbackNet);
        ha.sin_port = ga.sin_port;
        InetNtopA(AF_INET, &ha.sin_addr, ip_buf, sizeof(ip_buf));
        brc = bind(s->handle, reinterpret_cast<const sockaddr*>(&ha), sizeof(ha));
    }
    if (brc == SOCKET_ERROR) {
        host_fail(c, WSAGetLastError());
        if (g_trace_bind.fetch_add(1) < 16)
            log("[local-nex] bind fd=%d ip=%s port=%u -> rc=-1 errno=%d",
                fd, ip_buf, port, g_last_errno);
        return;
    }
    if (g_trace_bind.fetch_add(1) < 16)
        log("[local-nex] bind fd=%d ip=%s port=%u -> rc=0 errno=0", fd, ip_buf, port);
    c.x[0] = 0;
}

void sock_send(CPU& c) {
    int fd = int(c.x[0]);
    auto s = lookup_fd(fd);
    if (!s) {
        fail(c, kErrBadFd);
        if (g_trace_send.fetch_add(1) < 8)
            log("[local-nex] send fd=%d len=%zu -> rc=-1 errno=%d", fd, size_t(c.x[2]), g_last_errno);
        return;
    }
    size_t len = size_t(c.x[2]);
    if (len && !region(c.x[1], len, 1)) {
        fail(c, kErrFault);
        if (g_trace_send.fetch_add(1) < 8)
            log("[local-nex] send fd=%d len=%zu -> rc=-1 errno=%d", fd, len, g_last_errno);
        return;
    }
    int r = send(s->handle, reinterpret_cast<const char*>(c.x[1]), int(len), 0);
    if (r == SOCKET_ERROR) {
        host_fail(c, WSAGetLastError());
        if (g_trace_send.fetch_add(1) < 8)
            log("[local-nex] send fd=%d len=%zu -> rc=-1 errno=%d", fd, len, g_last_errno);
        return;
    }
    if (g_trace_send.fetch_add(1) < 8)
        log("[local-nex] send fd=%d len=%zu -> rc=%d errno=0", fd, len, r);
    c.x[0] = uint64_t(r);
}

struct GuestTimeVal {
    int64_t tv_sec;
    int64_t tv_usec;
};
static_assert(sizeof(GuestTimeVal) == 16);

void sock_recv(CPU& c) {
    int fd = int(c.x[0]);
    auto s = lookup_fd(fd);
    if (!s) {
        fail(c, kErrBadFd);
        if (g_trace_recv.fetch_add(1) < 8)
            log("[local-nex] recv fd=%d len=%zu -> rc=-1 errno=%d", fd, size_t(c.x[2]), g_last_errno);
        return;
    }
    size_t len = size_t(c.x[2]);
    int flags = int(c.x[3]);
    if (len && !region(c.x[1], len, 2)) {
        fail(c, kErrFault);
        if (g_trace_recv.fetch_add(1) < 8)
            log("[local-nex] recv fd=%d len=%zu -> rc=-1 errno=%d", fd, len, g_last_errno);
        return;
    }
    if ((flags & 0x80) != 0 || s->nonblocking) {
        WSAPOLLFD pfd{};
        pfd.fd = s->handle;
        pfd.events = POLLRDNORM;
        int prc = WSAPoll(&pfd, 1, 0);
        if (prc == 0) {
            fail(c, kErrAgain);
            if (g_trace_recv.fetch_add(1) < 8)
                log("[local-nex] recv fd=%d len=%zu flags=%#x -> rc=-1 errno=%d (would_block)",
                    fd, len, flags, g_last_errno);
            return;
        }
    }
    int r = recv(s->handle, reinterpret_cast<char*>(c.x[1]), int(len),
                 (flags & 2) ? MSG_PEEK : 0);
    if (r == SOCKET_ERROR) {
        host_fail(c, WSAGetLastError());
        if (g_trace_recv.fetch_add(1) < 8)
            log("[local-nex] recv fd=%d len=%zu -> rc=-1 errno=%d", fd, len, g_last_errno);
        return;
    }
    if (g_trace_recv.fetch_add(1) < 8)
        log("[local-nex] recv fd=%d len=%zu -> rc=%d errno=0", fd, len, r);
    c.x[0] = uint64_t(r);
}

void sock_sendto(CPU& c) {
    int fd = int(c.x[0]);
    auto s = lookup_fd(fd);
    if (!s) return fail(c, kErrBadFd);
    size_t len = size_t(c.x[2]);
    if (len && !region(c.x[1], len, 1)) return fail(c, kErrFault);
    if (!c.x[4]) {
        int r = send(s->handle, reinterpret_cast<const char*>(c.x[1]), int(len), 0);
        if (r == SOCKET_ERROR) {
            host_fail(c, WSAGetLastError());
            if (g_trace_sendto.fetch_add(1) < 16)
                log("[local-nex] sendto fd=%d ip=connected port=0 len=%zu -> rc=-1 errno=%d",
                    fd, len, g_last_errno);
            return;
        }
        if (g_trace_sendto.fetch_add(1) < 16)
            log("[local-nex] sendto fd=%d ip=connected port=0 len=%zu -> rc=%d",
                fd, len, r);
        c.x[0] = uint64_t(r);
        return;
    }
    GuestSockAddrIn ga{};
    if (!read_at(c.x[4], ga) || uint32_t(c.x[5]) < sizeof(GuestSockAddrIn))
        return fail(c, kErrFault);
    const auto* ip = reinterpret_cast<const uint8_t*>(&ga.sin_addr);
    uint16_t port = ntohs(ga.sin_port);
    if (ga.sin_family != AF_INET || !is_allowed_for_socket(ga.sin_addr, s->type)) {
        fail(c, kErrConnRefused);
        if (g_trace_sendto.fetch_add(1) < 16)
            log("[local-nex] sendto fd=%d ip=%u.%u.%u.%u port=%u len=%zu -> rc=-1 errno=%d (BLOCKED)",
                fd, ip[0], ip[1], ip[2], ip[3], port, len, g_last_errno);
        return;
    }
    int r = 0;
    if (s->host_family == AF_INET6) {
        sockaddr_in6 ha6{};
        if (g_rustendo_server_is_v6 && ga.sin_addr == g_rustendo_server_net) {
            ha6 = g_rustendo_server_v6;
        } else if (g_rustendo_nat_is_v6 && ga.sin_addr == g_rustendo_nat_net) {
            ha6 = g_rustendo_nat_v6;
        } else {
            ha6.sin6_family = AF_INET6;
            uint8_t mapped[16]{};
            mapped[10] = 0xff;
            mapped[11] = 0xff;
            std::memcpy(mapped + 12, &ga.sin_addr, 4);
            std::memcpy(&ha6.sin6_addr, mapped, 16);
        }
        ha6.sin6_port = ga.sin_port;
        r = sendto(s->handle, reinterpret_cast<const char*>(c.x[1]), int(len), 0,
                   reinterpret_cast<const sockaddr*>(&ha6), sizeof(ha6));
    } else {
        sockaddr_in ha{};
        ha.sin_family = AF_INET;
        ha.sin_addr.s_addr = ga.sin_addr;
        ha.sin_port = ga.sin_port;
        r = sendto(s->handle, reinterpret_cast<const char*>(c.x[1]), int(len), 0,
                   reinterpret_cast<const sockaddr*>(&ha), sizeof(ha));
    }
    if (r == SOCKET_ERROR) {
        host_fail(c, WSAGetLastError());
        if (g_trace_sendto.fetch_add(1) < 16)
            log("[local-nex] sendto fd=%d ip=%u.%u.%u.%u port=%u len=%zu -> rc=-1 errno=%d",
                fd, ip[0], ip[1], ip[2], ip[3], port, len, g_last_errno);
        if (port != 10025 && port != 33334 && g_trace_sendto_other.fetch_add(1) < 16)
            log("[local-nex] sendto-other fd=%d ip=%u.%u.%u.%u port=%u len=%zu -> rc=-1 errno=%d",
                fd, ip[0], ip[1], ip[2], ip[3], port, len, g_last_errno);
        return;
    }
    if (g_trace_sendto.fetch_add(1) < 16)
        log("[local-nex] sendto fd=%d ip=%u.%u.%u.%u port=%u len=%zu -> rc=%d",
            fd, ip[0], ip[1], ip[2], ip[3], port, len, r);
    if (port != 10025 && port != 33334 && g_trace_sendto_other.fetch_add(1) < 16)
        log("[local-nex] sendto-other fd=%d ip=%u.%u.%u.%u port=%u len=%zu -> rc=%d",
            fd, ip[0], ip[1], ip[2], ip[3], port, len, r);
    c.x[0] = uint64_t(r);
}

void sock_recvfrom(CPU& c) {
    int fd = int(c.x[0]);
    auto s = lookup_fd(fd);
    if (!s) return fail(c, kErrBadFd);
    size_t len = size_t(c.x[2]);
    int flags = int(c.x[3]);
    if (len && !region(c.x[1], len, 2)) return fail(c, kErrFault);
    if ((flags & 0x80) != 0 || s->nonblocking) {
        WSAPOLLFD pfd{};
        pfd.fd = s->handle;
        pfd.events = POLLRDNORM;
        int prc = WSAPoll(&pfd, 1, 0);
        if (prc == 0) {
            fail(c, kErrAgain);
            if (g_trace_recvfrom.fetch_add(1) < 16)
                log("[local-nex] recvfrom fd=%d flags=%#x -> rc=-1 errno=%d (would_block)",
                    fd, flags, g_last_errno);
            return;
        }
    }
    sockaddr_storage from_ss{};
    int flen = sizeof(from_ss);
    int r = recvfrom(s->handle, reinterpret_cast<char*>(c.x[1]), int(len),
                     (flags & 2) ? MSG_PEEK : 0,
                     reinterpret_cast<sockaddr*>(&from_ss), &flen);
    if (r == SOCKET_ERROR) {
        host_fail(c, WSAGetLastError());
        if (g_trace_recvfrom.fetch_add(1) < 16)
            log("[local-nex] recvfrom fd=%d flags=%#x -> rc=-1 errno=%d",
                fd, flags, g_last_errno);
        return;
    }
    if (c.x[4] && c.x[5]) {
        sockaddr_in from{};
        from.sin_family = AF_INET;
        if (from_ss.ss_family == AF_INET) {
            from = *reinterpret_cast<const sockaddr_in*>(&from_ss);
        } else if (from_ss.ss_family == AF_INET6) {
            const auto& f6 = *reinterpret_cast<const sockaddr_in6*>(&from_ss);
            from.sin_port = f6.sin6_port;
            const uint8_t* b = reinterpret_cast<const uint8_t*>(&f6.sin6_addr);
            bool v4_mapped = true;
            for (int i = 0; i < 10; ++i)
                if (b[i] != 0) v4_mapped = false;
            if (v4_mapped && b[10] == 0xff && b[11] == 0xff) {
                std::memcpy(&from.sin_addr.s_addr, b + 12, 4);
            } else if (g_rustendo_nat_is_v6 &&
                       std::memcmp(&f6.sin6_addr, &g_rustendo_nat_v6.sin6_addr, 16) == 0) {
                from.sin_addr.s_addr = g_rustendo_nat_net;
            } else {
                from.sin_addr.s_addr = g_rustendo_server_net;
            }
        }
        write_guest_sockaddr(c.x[4], c.x[5], from);
    }
    if (g_trace_recvfrom.fetch_add(1) < 16)
        log("[local-nex] recvfrom fd=%d flags=%#x -> rc=%d", fd, flags, r);
    c.x[0] = uint64_t(r);
}

void sock_select(CPU& c) {
    int nfds = int(c.x[0]);
    uint64_t read_ptr = c.x[1];
    uint64_t write_ptr = c.x[2];
    uint64_t except_ptr = c.x[3];
    uint64_t tv_ptr = c.x[4];

    if (nfds < 0) {
        fail(c, kErrInvalid);
        return;
    }
    if (nfds > 1024) nfds = 1024;
    size_t set_bytes = (size_t(nfds) + 7) / 8;

    int timeout_ms = -1;
    if (tv_ptr) {
        GuestTimeVal tv{};
        if (!read_at(tv_ptr, tv)) {
            fail(c, kErrFault);
            return;
        }
        if (tv.tv_sec < 0 || tv.tv_usec < 0) {
            fail(c, kErrInvalid);
            return;
        }
        int64_t ms = tv.tv_sec * 1000 + (tv.tv_usec + 999) / 1000;
        if (ms > INT32_MAX) ms = INT32_MAX;
        timeout_ms = int(ms);
    }

    if (nfds == 0) {
        if (timeout_ms > 0) Sleep(DWORD(timeout_ms));
        if (g_trace_select.fetch_add(1) < 16)
            log("[local-nex] select nfds=0 timeout_ms=%d -> rc=0", timeout_ms);
        c.x[0] = 0;
        return;
    }

    if (read_ptr && !region(read_ptr, set_bytes, 3)) return fail(c, kErrFault);
    if (write_ptr && !region(write_ptr, set_bytes, 3)) return fail(c, kErrFault);
    if (except_ptr && !region(except_ptr, set_bytes, 3)) return fail(c, kErrFault);

    std::vector<uint8_t> rbits(set_bytes, 0), wbits(set_bytes, 0), ebits(set_bytes, 0);
    if (read_ptr) std::memcpy(rbits.data(), reinterpret_cast<const void*>(read_ptr), set_bytes);
    if (write_ptr) std::memcpy(wbits.data(), reinterpret_cast<const void*>(write_ptr), set_bytes);
    if (except_ptr) std::memcpy(ebits.data(), reinterpret_cast<const void*>(except_ptr), set_bytes);

    std::vector<WSAPOLLFD> pfd;
    std::vector<int> fds;
    for (int fd = 0; fd < nfds; ++fd) {
        size_t byte = size_t(fd) / 8;
        uint8_t mask = uint8_t(1u << (fd % 8));
        bool want_r = read_ptr && (rbits[byte] & mask) != 0;
        bool want_w = write_ptr && (wbits[byte] & mask) != 0;
        bool want_e = except_ptr && (ebits[byte] & mask) != 0;
        if (!want_r && !want_w && !want_e) continue;
        auto s = lookup_fd(fd);
        if (!s) {
            fail(c, kErrBadFd);
            if (g_trace_select.fetch_add(1) < 16)
                log("[local-nex] select nfds=%d bad_fd=%d -> rc=-1 errno=%d",
                    nfds, fd, g_last_errno);
            return;
        }
        short ev = 0;
        if (want_r) ev |= POLLRDNORM;
        if (want_w) ev |= POLLWRNORM;
        if (want_e) ev |= POLLPRI;
        pfd.push_back({s->handle, ev, 0});
        fds.push_back(fd);
    }

    if (!pfd.empty()) {
        int r = WSAPoll(pfd.data(), ULONG(pfd.size()), timeout_ms);
        if (r == SOCKET_ERROR) {
            host_fail(c, WSAGetLastError());
            if (g_trace_select.fetch_add(1) < 16)
                log("[local-nex] select nfds=%d timeout_ms=%d -> rc=-1 errno=%d",
                    nfds, timeout_ms, g_last_errno);
            return;
        }
    }

    if (read_ptr) std::memset(reinterpret_cast<void*>(read_ptr), 0, set_bytes);
    if (write_ptr) std::memset(reinterpret_cast<void*>(write_ptr), 0, set_bytes);
    if (except_ptr) std::memset(reinterpret_cast<void*>(except_ptr), 0, set_bytes);

    int ready = 0;
    for (size_t i = 0; i < pfd.size(); ++i) {
        int fd = fds[i];
        size_t byte = size_t(fd) / 8;
        uint8_t mask = uint8_t(1u << (fd % 8));
        short re = pfd[i].revents;
        if (read_ptr && (rbits[byte] & mask) && (re & (POLLRDNORM | POLLHUP | POLLERR))) {
            reinterpret_cast<uint8_t*>(read_ptr)[byte] |= mask;
            ++ready;
        }
        if (write_ptr && (wbits[byte] & mask) && (re & POLLWRNORM)) {
            reinterpret_cast<uint8_t*>(write_ptr)[byte] |= mask;
            ++ready;
        }
        if (except_ptr && (ebits[byte] & mask) && (re & (POLLPRI | POLLERR))) {
            reinterpret_cast<uint8_t*>(except_ptr)[byte] |= mask;
            ++ready;
        }
    }

    if (g_trace_select.fetch_add(1) < 16)
        log("[local-nex] select nfds=%d timeout_ms=%d -> rc=%d", nfds, timeout_ms, ready);
    c.x[0] = uint64_t(ready);
}

void sock_poll(CPU& c) {
    size_t count = size_t(c.x[1]);
    int timeout = int(c.x[2]);
    if (count > kMaxSockets) return fail(c, kErrInvalid);
    if (count == 0) {
        if (timeout > 0) Sleep(DWORD(timeout));
        if (g_trace_poll.fetch_add(1) < 16)
            log("[local-nex] poll nfds=0 fd0=-1 ev0=0 timeout=%d -> rc=0 rev0=0 lr=%#llx",
                timeout, static_cast<unsigned long long>(c.x[30]));
        c.x[0] = 0;
        return;
    }
    size_t bytes = count * sizeof(GuestPollFd);
    if (bytes && !region(c.x[0], bytes, 3)) return fail(c, kErrFault);
    std::vector<GuestPollFd> g(count);
    std::vector<WSAPOLLFD> w;
    std::vector<size_t> idx;
    w.reserve(count);
    idx.reserve(count);
    if (bytes) std::memcpy(g.data(), reinterpret_cast<const void*>(c.x[0]), bytes);
    int ready = 0;
    for (size_t i = 0; i < count; ++i) {
        g[i].revents = 0;
        if (g[i].fd < 0) continue;
        auto s = lookup_fd(g[i].fd);
        if (!s) {
            g[i].revents = 0x20;  // POLLNVAL
            ++ready;
            continue;
        }
        short ev = 0;
        if (g[i].events & 0x41) ev |= POLLRDNORM;
        if (g[i].events & 0x0104) ev |= POLLWRNORM;
        w.push_back({s->handle, ev, 0});
        idx.push_back(i);
    }
    if (!w.empty()) {
        int r = WSAPoll(w.data(), ULONG(w.size()), ready ? 0 : timeout);
        if (r == SOCKET_ERROR) {
            host_fail(c, WSAGetLastError());
            if (g_trace_poll.fetch_add(1) < 16)
                log("[local-nex] poll nfds=%u fd0=%d ev0=%#x timeout=%d -> rc=-1 rev0=%#x lr=%#llx",
                    unsigned(count), g[0].fd, unsigned(uint16_t(g[0].events)),
                    timeout, unsigned(uint16_t(g[0].revents)),
                    static_cast<unsigned long long>(c.x[30]));
            return;
        }
        for (size_t j = 0; j < w.size(); ++j) {
            auto& gi = g[idx[j]];
            short re = w[j].revents;
            if (re & POLLRDNORM) gi.revents |= gi.events & 0x41;
            if (re & POLLWRNORM) gi.revents |= (gi.events & 0x0104) ? (gi.events & 0x0104) : 0x0004;
            if (re & POLLERR) gi.revents |= 8;
            if (re & POLLHUP) gi.revents |= 16;
            if (re & POLLNVAL) gi.revents |= 32;
            if (gi.revents) ++ready;
        }
    }
    if (bytes) std::memcpy(reinterpret_cast<void*>(c.x[0]), g.data(), bytes);
    if (g_trace_poll.fetch_add(1) < 16)
        log("[local-nex] poll nfds=%u fd0=%d ev0=%#x timeout=%d -> rc=%d rev0=%#x lr=%#llx",
            unsigned(count), g[0].fd, unsigned(uint16_t(g[0].events)),
            timeout, ready, unsigned(uint16_t(g[0].revents)),
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = uint64_t(ready);
}

void sock_close(CPU& c) {
    int fd = int(c.x[0]);
    if (fd < 3 || fd >= 3 + kMaxSockets) return fail(c, kErrBadFd);
    std::shared_ptr<SocketEntry> s;
    {
        std::lock_guard<std::mutex> lk(g_sock_mu);
        s = g_sockets[fd - 3];
        if (!s || s->closed.exchange(true)) return fail(c, kErrBadFd);
        g_sockets[fd - 3].reset();
    }
    closesocket(s->handle);
    c.x[0] = 0;
}

void sock_shutdown(CPU& c) {
    auto s = lookup_fd(int(c.x[0]));
    if (!s) return fail(c, kErrBadFd);
    if (shutdown(s->handle, int(c.x[1])) == SOCKET_ERROR)
        return host_fail(c, WSAGetLastError());
    c.x[0] = 0;
}

void sock_fcntl(CPU& c) {
    auto s = lookup_fd(int(c.x[0]));
    if (!s) return fail(c, kErrBadFd);
    int cmd = int(c.x[1]);
    if (cmd == kFGetFl) {
        c.x[0] = s->nonblocking ? kONonBlock : 0;
        return;
    }
    if (cmd == kFSetFl) {
        bool nb = (int(c.x[2]) & kONonBlock) != 0;
        u_long mode = nb ? 1 : 0;
        if (ioctlsocket(s->handle, FIONBIO, &mode) == SOCKET_ERROR)
            return host_fail(c, WSAGetLastError());
        s->nonblocking = nb;
        c.x[0] = 0;
        return;
    }
    c.x[0] = 0;
}

void sock_getsockopt(CPU& c) {
    auto s = lookup_fd(int(c.x[0]));
    if (!s) return fail(c, kErrBadFd);
    int level = int(c.x[1]);
    int opt = int(c.x[2]);
    if (level == 0xffff) level = SOL_SOCKET;
    int val = 0;
    int len = sizeof(val);
    if (getsockopt(s->handle, level, opt, reinterpret_cast<char*>(&val), &len) == SOCKET_ERROR)
        return host_fail(c, WSAGetLastError());
    if (opt == SO_ERROR && val) val = map_wsa_errno(val);
    if (c.x[3]) write_at(c.x[3], val);
    if (c.x[4]) write_at<uint32_t>(c.x[4], 4);
    c.x[0] = 0;
}

void sock_setsockopt(CPU& c) {
    auto s = lookup_fd(int(c.x[0]));
    if (!s) return fail(c, kErrBadFd);
    int level = int(c.x[1]);
    int opt = int(c.x[2]);
    if (level == 0xffff) level = SOL_SOCKET;
    int val = 0;
    if (c.x[3] && uint32_t(c.x[4]) >= 4 && read_at(c.x[3], val)) {
        if (setsockopt(s->handle, level, opt, reinterpret_cast<const char*>(&val), sizeof(val)) ==
            SOCKET_ERROR) {
            return host_fail(c, WSAGetLastError());
        }
    }
    c.x[0] = 0;
}

void sock_name(CPU& c, bool peer) {
    auto s = lookup_fd(int(c.x[0]));
    if (!s) return fail(c, kErrBadFd);
    sockaddr_in ha{};
    int len = sizeof(ha);
    int r = peer ? getpeername(s->handle, reinterpret_cast<sockaddr*>(&ha), &len)
                 : getsockname(s->handle, reinterpret_cast<sockaddr*>(&ha), &len);
    if (r == SOCKET_ERROR) return host_fail(c, WSAGetLastError());
    write_guest_sockaddr(c.x[1], c.x[2], ha);
    c.x[0] = 0;
}

void sock_inet_aton(CPU& c) {
    std::string s;
    if (!read_cstr(c.x[0], s, 64)) {
        c.x[0] = 0;
        return;
    }
    uint32_t addr = 0;
    int r = InetPtonA(AF_INET, s.c_str(), &addr);
    if (r == 1 && c.x[1]) write_at(c.x[1], addr);
    c.x[0] = r == 1 ? 1 : 0;
}

void sock_inet_ntoa(CPU& c) {
    in_addr a{};
    a.s_addr = uint32_t(c.x[0]);
    InetNtopA(AF_INET, &a, g_ntoa_buf, sizeof(g_ntoa_buf));
    c.x[0] = reinterpret_cast<uint64_t>(g_ntoa_buf);
}

void sock_inet_pton(CPU& c) {
    std::string s;
    if (!read_cstr(c.x[1], s, 64) || int(c.x[0]) != AF_INET) {
        c.x[0] = 0;
        return;
    }
    uint32_t addr = 0;
    int r = InetPtonA(AF_INET, s.c_str(), &addr);
    if (r == 1 && c.x[2]) write_at(c.x[2], addr);
    c.x[0] = uint64_t(r);
}

void sock_inet_ntop(CPU& c) {
    if (int(c.x[0]) != AF_INET || !c.x[2] || uint32_t(c.x[3]) < 16) {
        c.x[0] = 0;
        return;
    }
    in_addr a{};
    if (!read_at(c.x[1], a.s_addr)) {
        c.x[0] = 0;
        return;
    }
    if (!region(c.x[2], uint32_t(c.x[3]), 2)) {
        c.x[0] = 0;
        return;
    }
    const char* r = InetNtopA(AF_INET, &a, reinterpret_cast<char*>(c.x[2]), DWORD(c.x[3]));
    c.x[0] = reinterpret_cast<uint64_t>(r);
}

uint16_t parse_service_port(const std::string& svc) {
    if (svc.empty()) return 0;
    if (svc == "https" || svc == "443") return 443;
    if (svc == "http" || svc == "80") return 80;
    unsigned long port = 0;
    for (char ch : svc) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) return 0;
        port = port * 10 + unsigned(ch - '0');
    }
    return (port <= 65535) ? static_cast<uint16_t>(port) : 0;
}

void sock_getaddrinfo(CPU& c) {
    std::string node, svc;
    if (c.x[0]) read_cstr(c.x[0], node, 255);
    if (c.x[1]) read_cstr(c.x[1], svc, 63);
    int socktype = SOCK_STREAM;
    int proto = IPPROTO_TCP;
    if (c.x[2]) {
        GuestAddrInfo hints{};
        if (read_at(c.x[2], hints)) {
            if (hints.ai_socktype) socktype = hints.ai_socktype;
            if (hints.ai_protocol) proto = hints.ai_protocol;
        }
    }
    uint16_t port = parse_service_port(svc);
    std::lock_guard<std::mutex> lk(g_ai_mu);
    AddrInfoSlot* slot = nullptr;
    for (auto& s : g_ai_pool) {
        if (!s.in_use) {
            slot = &s;
            break;
        }
    }
    if (!slot) {
        c.x[0] = 4;  // EAI_FAIL
        return;
    }
    uint32_t resolved = resolve_host_net(node);
    slot->in_use = true;
    slot->addr = {};
    slot->addr.sin_len = sizeof(GuestSockAddrIn);
    slot->addr.sin_family = AF_INET;
    slot->addr.sin_port = htons(port);
    slot->addr.sin_addr = resolved;
    std::memset(slot->canon, 0, sizeof(slot->canon));
    std::snprintf(slot->canon, sizeof(slot->canon), "%s",
                  node.empty() ? "127.0.0.1" : node.c_str());
    slot->info = {};
    slot->info.ai_family = AF_INET;
    slot->info.ai_socktype = socktype;
    slot->info.ai_protocol = proto;
    slot->info.ai_addrlen = sizeof(GuestSockAddrIn);
    slot->info.ai_addr = reinterpret_cast<uint64_t>(&slot->addr);
    slot->info.ai_canonname = reinterpret_cast<uint64_t>(slot->canon);
    slot->info.ai_next = 0;
    if (!write_at(c.x[3], reinterpret_cast<uint64_t>(&slot->info))) {
        slot->in_use = false;
        c.x[0] = 4;
        return;
    }
    if (g_trace_getaddrinfo.fetch_add(1) < 16)
        log("[local-nex] getaddrinfo '%s':'%s' -> %s:%u",
            node.c_str(), svc.c_str(), loopback_ip_str(resolved), port);
    c.x[0] = 0;
}

void sock_freeaddrinfo(CPU& c) {
    uint64_t p = c.x[0];
    std::lock_guard<std::mutex> lk(g_ai_mu);
    for (auto& s : g_ai_pool) {
        if (reinterpret_cast<uint64_t>(&s.info) == p) {
            s.in_use = false;
            break;
        }
    }
    c.x[0] = 0;
}

void sock_request_cancel_handle(CPU& c) {
    c.x[0] = uint64_t(g_next_cancel_handle.fetch_add(1));
}

void sock_cancel(CPU& c) {
    c.x[0] = 0;
}

void sock_gethostbyname(CPU& c) {
    std::string node;
    if (c.x[0]) read_cstr(c.x[0], node, 255);
    uint32_t resolved = resolve_host_net(node);
    std::snprintf(g_hostent_name, sizeof(g_hostent_name), "%s",
                  node.empty() ? "127.0.0.1" : node.c_str());
    g_hostent_addr = resolved;
    g_hostent_addr_list[0] = reinterpret_cast<uint64_t>(&g_hostent_addr);
    g_hostent_addr_list[1] = 0;
    g_hostent.h_name = reinterpret_cast<uint64_t>(g_hostent_name);
    g_hostent.h_aliases = reinterpret_cast<uint64_t>(g_hostent_aliases);
    g_hostent.h_addrtype = AF_INET;
    g_hostent.h_length = 4;
    g_hostent.h_addr_list = reinterpret_cast<uint64_t>(g_hostent_addr_list);
    uint64_t ret = reinterpret_cast<uint64_t>(&g_hostent);
    if (g_trace_gethostbyname.fetch_add(1) < 32)
        log("[local-nex] gethostbyname '%s' -> %s (%#llx)",
            node.c_str(), loopback_ip_str(resolved),
            static_cast<unsigned long long>(ret));
    c.x[0] = ret;
}

// ---- nn::ssl (plaintext loopback passthrough) -------------------------------

void ssl_ctx_create(CPU& c) {
    if (g_trace_ssl_ctx_create.fetch_add(1) < 32)
        log("[local-nex] ssl_ctx_create ctx=%#llx ver=%#llx -> 0",
            static_cast<unsigned long long>(c.x[0]),
            static_cast<unsigned long long>(c.x[1]));
    c.x[0] = 0;
}

void ssl_ctx_get_id(CPU& c) {
    // (Context* this, uint64_t* out_id) -> nn::Result
    uint64_t id = g_next_ssl_ctx_id.fetch_add(1);
    if (c.x[1]) write_at<uint64_t>(c.x[1], id);
    if (g_trace_ssl_ctx_get_id.fetch_add(1) < 1)
        log("[local-nex] ssl_ctx_get_id ctx=%#llx -> id=%llu",
            static_cast<unsigned long long>(c.x[0]),
            static_cast<unsigned long long>(id));
    c.x[0] = 0;
}

void ssl_ctx_import_server_pki(CPU& c) {
    // (Context* this, uint64_t* out_id, const char* data, uint32_t size, CertificateFormat fmt) -> nn::Result
    uint64_t id = g_next_ssl_ctx_id.fetch_add(1);
    if (c.x[1]) write_at<uint64_t>(c.x[1], id);
    if (g_trace_ssl_import_pki.fetch_add(1) < 1)
        log("[local-nex] ssl_ctx_import_server_pki ctx=%#llx size=%u fmt=%u -> id=%llu",
            static_cast<unsigned long long>(c.x[0]),
            unsigned(c.x[3]),
            unsigned(c.x[4]),
            static_cast<unsigned long long>(id));
    c.x[0] = 0;
}

SslConnEntry* find_ssl_conn(uint64_t conn_ptr) {
    for (auto& e : g_ssl_conns) {
        if (e.in_use && e.conn_ptr == conn_ptr) return &e;
    }
    return nullptr;
}

void ssl_conn_create(CPU& c) {
    // (Connection* this, Context*, bool is_nonblock)
    uint64_t conn_ptr = c.x[0];
    uint64_t rc = 1;
    std::lock_guard<std::mutex> lk(g_ssl_mu);
    for (auto& e : g_ssl_conns) {
        if (e.in_use && e.conn_ptr == conn_ptr) {
            if (e.ctxt_init) {
                DeleteSecurityContext(&e.ctxt);
                e.ctxt_init = false;
            }
            e.fd = -1;
            e.nonblocking = false;
            e.tls_active = g_rustendo_mode.load();
            e.handshake_done = false;
            e.spki_verified = false;
            e.hostname.clear();
            e.enc_in.clear();
            e.dec_out.clear();
            rc = 0;
            break;
        }
    }
    if (rc != 0) {
        for (auto& e : g_ssl_conns) {
            if (!e.in_use) {
                e.in_use = true;
                e.id = g_next_ssl_id++;
                e.conn_ptr = conn_ptr;
                e.fd = -1;
                e.nonblocking = false;
                e.tls_active = g_rustendo_mode.load();
                e.handshake_done = false;
                e.ctxt_init = false;
                e.spki_verified = false;
                e.hostname.clear();
                e.enc_in.clear();
                e.dec_out.clear();
                rc = 0;
                break;
            }
        }
    }
    if (g_trace_ssl_conn_create.fetch_add(1) < 32)
        log("[local-nex] ssl_conn_create conn=%#llx ctx=%#llx nb=%u -> %llu",
            static_cast<unsigned long long>(conn_ptr),
            static_cast<unsigned long long>(c.x[1]),
            unsigned(c.x[2] != 0),
            static_cast<unsigned long long>(rc));
    c.x[0] = rc;
}

void ssl_conn_destroy(CPU& c) {
    std::lock_guard<std::mutex> lk(g_ssl_mu);
    if (auto* e = find_ssl_conn(c.x[0])) {
        if (e->ctxt_init) {
            DeleteSecurityContext(&e->ctxt);
            e->ctxt_init = false;
        }
        e->in_use = false;
        e->conn_ptr = 0;
        e->fd = -1;
        e->nonblocking = false;
        e->tls_active = false;
        e->handshake_done = false;
        e->spki_verified = false;
        e->hostname.clear();
        e->enc_in.clear();
        e->dec_out.clear();
    }
    c.x[0] = 0;
}

void ssl_conn_set_hostname(CPU& c) {
    if (!g_rustendo_mode.load()) {
        c.x[0] = 0;
        return;
    }
    std::string host;
    if (c.x[1]) read_cstr(c.x[1], host, 255);
    std::lock_guard<std::mutex> lk(g_ssl_mu);
    if (auto* e = find_ssl_conn(c.x[0])) {
        e->hostname = std::move(host);
    }
    c.x[0] = 0;
}

// ---- Schannel TLS (used ONLY in Rustendo mode) -----------------------------

bool ensure_schannel_cred() {
    std::lock_guard<std::mutex> lk(g_sch_cred_mu);
    if (g_sch_cred_ok) return true;
    SCHANNEL_CRED cred{};
    cred.dwVersion = SCHANNEL_CRED_VERSION;
    cred.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
#ifdef SP_PROT_TLS1_3_CLIENT
    cred.grbitEnabledProtocols |= SP_PROT_TLS1_3_CLIENT;
#endif
    // Pinning replaces CA chain verification (per AGENTS.md).
    cred.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;
    TimeStamp expiry{};
    SECURITY_STATUS st = AcquireCredentialsHandleA(
        nullptr, const_cast<LPSTR>(UNISP_NAME_A), SECPKG_CRED_OUTBOUND,
        nullptr, &cred, nullptr, nullptr, &g_sch_cred, &expiry);
    if (st != SEC_E_OK) {
        log("[local-nex] rustendo: AcquireCredentialsHandleA failed (%#lx)", static_cast<unsigned long>(st));
        return false;
    }
    g_sch_cred_ok = true;
    return true;
}

bool send_all_raw(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = send(s, data + sent, int(len - sent), 0);
        if (r == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) {
                WSAPOLLFD pfd{s, POLLWRNORM, 0};
                WSAPoll(&pfd, 1, 100);
                continue;
            }
            return false;
        }
        if (r == 0) return false;
        sent += size_t(r);
    }
    return true;
}

bool verify_schannel_peer_spki(SslConnEntry& e) {
    PCCERT_CONTEXT cert = nullptr;
    SECURITY_STATUS st = QueryContextAttributesA(
        &e.ctxt, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert);
    if (st != SEC_E_OK || !cert || !cert->pCertInfo) {
        log("[local-nex] rustendo: SECPKG_ATTR_REMOTE_CERT_CONTEXT failed (%#lx)",
            static_cast<unsigned long>(st));
        return false;
    }
    auto check_cert_spki = [](PCCERT_CONTEXT cc) -> bool {
        if (!cc || !cc->pCertInfo) return false;
        BYTE* der = nullptr;
        DWORD der_len = 0;
        bool matched = false;
        if (CryptEncodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO,
                                &cc->pCertInfo->SubjectPublicKeyInfo,
                                CRYPT_ENCODE_ALLOC_FLAG, nullptr, &der, &der_len) && der && der_len) {
            matched = nx::rustendo::verify_spki_pin(der, der_len);
            LocalFree(der);
        }
        return matched;
    };

    bool ok = check_cert_spki(cert);
    if (!ok && cert->hCertStore) {
        PCCERT_CONTEXT cur = nullptr;
        while ((cur = CertEnumCertificatesInStore(cert->hCertStore, cur)) != nullptr) {
            if (cur->cbCertEncoded == cert->cbCertEncoded &&
                std::memcmp(cur->pbCertEncoded, cert->pbCertEncoded, cert->cbCertEncoded) == 0) {
                continue;
            }
            if (CryptVerifyCertificateSignatureEx(
                    0, X509_ASN_ENCODING,
                    CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT, const_cast<CERT_CONTEXT*>(cert),
                    CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, const_cast<CERT_CONTEXT*>(cur),
                    0, nullptr) &&
                check_cert_spki(cur)) {
                CertFreeCertificateContext(cur);
                ok = true;
                break;
            }
        }
    }
    CertFreeCertificateContext(cert);
    return ok;
}

uint32_t schannel_handshake(SslConnEntry& e, SOCKET sock) {
    if (e.handshake_done) return e.spki_verified ? 0u : kSslResultErr;
    if (!ensure_schannel_cred()) return kSslResultErr;

    const DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT |
                        ISC_REQ_CONFIDENTIALITY | ISC_RET_EXTENDED_ERROR |
                        ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM |
                        ISC_REQ_MANUAL_CRED_VALIDATION;
    std::string target = e.hostname.empty() ? g_rustendo_server_host : e.hostname;

    for (int iter = 0; iter < 64; ++iter) {
        SecBuffer out_bufs[1]{{0, SECBUFFER_TOKEN, nullptr}};
        SecBufferDesc out_desc{SECBUFFER_VERSION, 1, out_bufs};

        SecBuffer in_bufs[2]{};
        in_bufs[0].BufferType = SECBUFFER_TOKEN;
        in_bufs[0].pvBuffer = e.enc_in.empty() ? nullptr : e.enc_in.data();
        in_bufs[0].cbBuffer = static_cast<ULONG>(e.enc_in.size());
        in_bufs[1].BufferType = SECBUFFER_EMPTY;
        in_bufs[1].pvBuffer = nullptr;
        in_bufs[1].cbBuffer = 0;
        SecBufferDesc in_desc{SECBUFFER_VERSION, 2, in_bufs};

        DWORD out_flags = 0;
        TimeStamp expiry{};
        SECURITY_STATUS st = InitializeSecurityContextA(
            &g_sch_cred,
            e.ctxt_init ? &e.ctxt : nullptr,
            const_cast<SEC_CHAR*>(target.c_str()),
            flags, 0, SECURITY_NATIVE_DREP,
            e.ctxt_init ? &in_desc : nullptr,
            0,
            e.ctxt_init ? nullptr : &e.ctxt,
            &out_desc, &out_flags, &expiry);

        if (st == SEC_E_OK || st == SEC_I_CONTINUE_NEEDED) {
            e.ctxt_init = true;
        }
        if (out_bufs[0].cbBuffer && out_bufs[0].pvBuffer) {
            bool sent = send_all_raw(sock, static_cast<const char*>(out_bufs[0].pvBuffer),
                                     out_bufs[0].cbBuffer);
            FreeContextBuffer(out_bufs[0].pvBuffer);
            if (!sent) return kSslResultErr;
        }
        if (in_bufs[1].BufferType == SECBUFFER_EXTRA && in_bufs[1].cbBuffer > 0) {
            size_t extra = in_bufs[1].cbBuffer;
            std::memmove(e.enc_in.data(), e.enc_in.data() + (e.enc_in.size() - extra), extra);
            e.enc_in.resize(extra);
        } else if (st != SEC_E_INCOMPLETE_MESSAGE) {
            e.enc_in.clear();
        }

        if (st == SEC_E_OK) {
            if (!verify_schannel_peer_spki(e)) {
                log("[local-nex] rustendo: TLS SPKI pin verification FAILED for %s", target.c_str());
                return kSslResultErr;
            }
            if (QueryContextAttributesA(&e.ctxt, SECPKG_ATTR_STREAM_SIZES, &e.stream_sizes) != SEC_E_OK) {
                return kSslResultErr;
            }
            e.spki_verified = true;
            e.handshake_done = true;
            log("[local-nex] rustendo: Schannel TLS handshake OK + SPKI pin verified for %s", target.c_str());
            return 0u;
        }
        if (st != SEC_I_CONTINUE_NEEDED && st != SEC_E_INCOMPLETE_MESSAGE) {
            log("[local-nex] rustendo: InitializeSecurityContextA failed (%#lx)",
                static_cast<unsigned long>(st));
            return kSslResultErr;
        }

        // Read more handshake data from socket.
        char tmp[16384];
        int r = recv(sock, tmp, sizeof(tmp), 0);
        if (r == SOCKET_ERROR) {
            int wsa = WSAGetLastError();
            if (wsa == WSAEWOULDBLOCK) {
                if (e.nonblocking) return kSslResultWouldBlock;
                WSAPOLLFD pfd{sock, POLLRDNORM, 0};
                if (WSAPoll(&pfd, 1, 5000) <= 0) return kSslResultWouldBlock;
                continue;
            }
            return kSslResultErr;
        }
        if (r == 0) return kSslResultErr;
        e.enc_in.insert(e.enc_in.end(), tmp, tmp + r);
    }
    return kSslResultErr;
}

int schannel_encrypt_send(SslConnEntry& e, SOCKET sock, const char* plain, size_t len) {
    size_t sent = 0;
    size_t max_chunk = e.stream_sizes.cbMaximumMessage ? e.stream_sizes.cbMaximumMessage : 16384;
    std::vector<char> buf;
    while (sent < len) {
        size_t chunk = std::min(max_chunk, len - sent);
        buf.resize(e.stream_sizes.cbHeader + chunk + e.stream_sizes.cbTrailer);
        std::memcpy(buf.data() + e.stream_sizes.cbHeader, plain + sent, chunk);
        SecBuffer sbuf[4]{};
        sbuf[0] = {e.stream_sizes.cbHeader, SECBUFFER_STREAM_HEADER, buf.data()};
        sbuf[1] = {static_cast<ULONG>(chunk), SECBUFFER_DATA, buf.data() + e.stream_sizes.cbHeader};
        sbuf[2] = {e.stream_sizes.cbTrailer, SECBUFFER_STREAM_TRAILER,
                   buf.data() + e.stream_sizes.cbHeader + chunk};
        sbuf[3] = {0, SECBUFFER_EMPTY, nullptr};
        SecBufferDesc desc{SECBUFFER_VERSION, 4, sbuf};
        SECURITY_STATUS st = EncryptMessage(&e.ctxt, 0, &desc, 0);
        if (st != SEC_E_OK) return SOCKET_ERROR;
        size_t total = sbuf[0].cbBuffer + sbuf[1].cbBuffer + sbuf[2].cbBuffer;
        if (!send_all_raw(sock, buf.data(), total)) return SOCKET_ERROR;
        sent += chunk;
    }
    return static_cast<int>(sent);
}

// Returns >0 bytes decrypted, 0 on EOF, -1 on error, -2 on would_block.
int schannel_fill_dec(SslConnEntry& e, SOCKET sock) {
    while (e.dec_out.empty()) {
        if (!e.enc_in.empty()) {
            SecBuffer sbuf[4]{};
            sbuf[0] = {static_cast<ULONG>(e.enc_in.size()), SECBUFFER_DATA, e.enc_in.data()};
            sbuf[1] = {0, SECBUFFER_EMPTY, nullptr};
            sbuf[2] = {0, SECBUFFER_EMPTY, nullptr};
            sbuf[3] = {0, SECBUFFER_EMPTY, nullptr};
            SecBufferDesc desc{SECBUFFER_VERSION, 4, sbuf};
            SECURITY_STATUS st = DecryptMessage(&e.ctxt, &desc, 0, nullptr);
            if (st == SEC_E_OK) {
                for (int i = 0; i < 4; ++i) {
                    if (sbuf[i].BufferType == SECBUFFER_DATA && sbuf[i].cbBuffer > 0) {
                        const auto* p = static_cast<const char*>(sbuf[i].pvBuffer);
                        e.dec_out.insert(e.dec_out.end(), p, p + sbuf[i].cbBuffer);
                    }
                }
                size_t extra = 0;
                const char* extra_ptr = nullptr;
                for (int i = 0; i < 4; ++i) {
                    if (sbuf[i].BufferType == SECBUFFER_EXTRA && sbuf[i].cbBuffer > 0) {
                        extra = sbuf[i].cbBuffer;
                        extra_ptr = static_cast<const char*>(sbuf[i].pvBuffer);
                    }
                }
                if (extra && extra_ptr) {
                    std::memmove(e.enc_in.data(), extra_ptr, extra);
                    e.enc_in.resize(extra);
                } else {
                    e.enc_in.clear();
                }
                if (!e.dec_out.empty()) return static_cast<int>(e.dec_out.size());
                continue;
            }
            if (st == SEC_I_CONTEXT_EXPIRED) return 0;
            if (st != SEC_E_INCOMPLETE_MESSAGE) return -1;
        }
        char tmp[16384];
        int r = recv(sock, tmp, sizeof(tmp), 0);
        if (r == SOCKET_ERROR) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) return -2;
            return -1;
        }
        if (r == 0) return 0;
        e.enc_in.insert(e.enc_in.end(), tmp, tmp + r);
    }
    return static_cast<int>(e.dec_out.size());
}

void ssl_conn_set_fd(CPU& c) {
    // (Connection* this, int fd)
    uint64_t rc = 1;
    int fd = -1;
    bool nb = false;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (e) {
            e->fd = int(c.x[1]);
            fd = e->fd;
            nb = e->nonblocking;
            rc = 0;
        }
    }
    if (nb && fd >= 0) {
        if (auto s = lookup_fd(fd)) {
            u_long mode = 1;
            ioctlsocket(s->handle, FIONBIO, &mode);
            s->nonblocking = true;
        }
    }
    if (g_trace_ssl_conn_set_fd.fetch_add(1) < 32)
        log("[local-nex] ssl_conn_set_fd conn=%#llx fd=%d -> %llu",
            static_cast<unsigned long long>(c.x[0]),
            int(c.x[1]),
            static_cast<unsigned long long>(rc));
    c.x[0] = rc;
}

void ssl_conn_set_io_mode(CPU& c) {
    // (Connection* this, IoMode mode) — IoMode_NonBlocking == 2 on Switch
    uint32_t mode_arg = uint32_t(c.x[1]);
    bool nb = (mode_arg == 2u);
    int fd = -1;
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        if (auto* e = find_ssl_conn(c.x[0])) {
            e->nonblocking = nb;
            fd = e->fd;
            found = true;
        }
    }
    if (found && fd >= 0) {
        if (auto s = lookup_fd(fd)) {
            u_long mode = nb ? 1 : 0;
            ioctlsocket(s->handle, FIONBIO, &mode);
            s->nonblocking = nb;
        }
    }
    if (g_trace_ssl_set_io_mode.fetch_add(1) < 32)
        log("[local-nex] ssl_conn_set_io_mode conn=%#llx mode=%u fd=%d -> 0",
            static_cast<unsigned long long>(c.x[0]),
            mode_arg,
            fd);
    c.x[0] = 0;
}

void ssl_conn_get_id(CPU& c) {
    // (Connection* this, u32* out_id)
    std::lock_guard<std::mutex> lk(g_ssl_mu);
    auto* e = find_ssl_conn(c.x[0]);
    if (!e) {
        c.x[0] = 1;
        return;
    }
    if (c.x[1]) write_at<uint32_t>(c.x[1], e->id);
    c.x[0] = 0;
}

void ssl_conn_get_verify_err(CPU& c) {
    if (c.x[1]) write_at<uint32_t>(c.x[1], 0);
    c.x[0] = 0;
}

void ssl_conn_write(CPU& c) {
    // C++ overload: (Connection* this, const char* buf, uint32_t len) -> int bytes
    int fd = -1;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            if (g_trace_ssl_write.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_write no_conn conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]));
            return fail(c, kErrBadFd);
        }
        fd = e->fd;
    }
    auto s = lookup_fd(fd);
    if (!s) {
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write no_fd fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]));
        return fail(c, kErrBadFd);
    }
    size_t len = size_t(uint32_t(c.x[2]));
    if (len && !region(c.x[1], len, 1)) {
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write bad_region fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]));
        return fail(c, kErrFault);
    }
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e || !e->handshake_done) return fail(c, kErrBadFd);
        int tr = schannel_encrypt_send(*e, s->handle, reinterpret_cast<const char*>(c.x[1]), len);
        if (tr == SOCKET_ERROR) return host_fail(c, WSAGetLastError());
        c.x[0] = uint64_t(tr);
        return;
    }
    int r = send(s->handle, reinterpret_cast<const char*>(c.x[1]), int(len), 0);
    if (r == SOCKET_ERROR) {
        int wsa_err = WSAGetLastError();
        host_fail(c, wsa_err);
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write %s fd=%d req=%zu conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> -1 errno=%d",
                wsa_err == WSAEWOULDBLOCK ? "would_block" : "err",
                fd, len,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                g_last_errno);
        return;
    }
    if (g_trace_ssl_write.fetch_add(1) < 16)
        log("[local-nex] ssl_conn_write fd=%d req=%zu -> %d", fd, len, r);
    c.x[0] = uint64_t(r);
}

void ssl_conn_write_res(CPU& c) {
    // C API / C++ Result overload: (Connection* this, const char* buf, int* out_written, uint32_t len) -> nn::Result
    if (!c.x[2]) {
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write_res null_out conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultNull);
        c.x[0] = kSslResultNull;
        return;
    }
    int fd = -1;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            write_at<int32_t>(c.x[2], -1);
            if (g_trace_ssl_write.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_write_res no_conn conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]),
                    kSslResultErr);
            c.x[0] = kSslResultErr;
            return;
        }
        fd = e->fd;
    }
    auto s = lookup_fd(fd);
    if (!s) {
        write_at<int32_t>(c.x[2], -1);
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write_res no_fd fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr);
        c.x[0] = kSslResultErr;
        return;
    }
    size_t len = size_t(uint32_t(c.x[3]));
    if (len && !region(c.x[1], len, 1)) {
        write_at<int32_t>(c.x[2], -1);
        g_last_errno = kErrFault;
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write_res bad_region fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr);
        c.x[0] = kSslResultErr;
        return;
    }
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e || !e->handshake_done) {
            write_at<int32_t>(c.x[2], -1);
            c.x[0] = kSslResultErr;
            return;
        }
        int tr = schannel_encrypt_send(*e, s->handle, reinterpret_cast<const char*>(c.x[1]), len);
        if (tr == SOCKET_ERROR) {
            write_at<int32_t>(c.x[2], -1);
            c.x[0] = kSslResultErr;
            return;
        }
        write_at<int32_t>(c.x[2], int32_t(tr));
        c.x[0] = 0;
        return;
    }
    int r = send(s->handle, reinterpret_cast<const char*>(c.x[1]), int(len), 0);
    if (r == SOCKET_ERROR) {
        int wsa_err = WSAGetLastError();
        g_last_errno = map_wsa_errno(wsa_err);
        if (wsa_err == WSAEWOULDBLOCK) {
            write_at<int32_t>(c.x[2], 0);
            if (g_trace_ssl_write.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_write_res would_block fd=%d req=%zu conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x errno=%d",
                    fd, len,
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]),
                    kSslResultWouldBlock, g_last_errno);
            c.x[0] = kSslResultWouldBlock;
            return;
        }
        write_at<int32_t>(c.x[2], -1);
        if (g_trace_ssl_write.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_write_res err fd=%d req=%zu conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x errno=%d",
                fd, len,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr, g_last_errno);
        c.x[0] = kSslResultErr;
        return;
    }
    write_at<int32_t>(c.x[2], int32_t(r));
    if (g_trace_ssl_write.fetch_add(1) < 16)
        log("[local-nex] ssl_conn_write_res fd=%d req=%zu -> wrote=%d res=0", fd, len, r);
    c.x[0] = 0;
}

void ssl_conn_read(CPU& c, bool peek) {
    // C++ overload: (Connection* this, char* buf, uint32_t len) -> int bytes
    int fd = -1;
    bool conn_nb = false;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            if (g_trace_ssl_read.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_read no_conn peek=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                    int(peek),
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]));
            return fail(c, kErrBadFd);
        }
        fd = e->fd;
        conn_nb = e->nonblocking;
    }
    auto s = lookup_fd(fd);
    if (!s) {
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read no_fd peek=%d fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                int(peek), fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]));
        return fail(c, kErrBadFd);
    }
    size_t len = size_t(uint32_t(c.x[2]));
    if (len && !region(c.x[1], len, 2)) {
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read bad_region peek=%d fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                int(peek), fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]));
        return fail(c, kErrFault);
    }
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e || !e->handshake_done) return fail(c, kErrBadFd);
        int fr = schannel_fill_dec(*e, s->handle);
        if (fr == -2) return fail(c, kErrAgain);
        if (fr < 0) return fail(c, kErrBadFd);
        size_t copy = std::min(len, e->dec_out.size());
        if (copy) {
            std::memcpy(reinterpret_cast<void*>(c.x[1]), e->dec_out.data(), copy);
            if (!peek) e->dec_out.erase(e->dec_out.begin(), e->dec_out.begin() + static_cast<ptrdiff_t>(copy));
        }
        c.x[0] = uint64_t(copy);
        return;
    }
    if (peek || conn_nb || s->nonblocking) {
        WSAPOLLFD pfd{};
        pfd.fd = s->handle;
        pfd.events = POLLRDNORM;
        int prc = WSAPoll(&pfd, 1, 0);
        if (prc == 0) {
            fail(c, kErrAgain);
            if (g_trace_ssl_read.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_read poll_would_block peek=%d fd=%d req=%zu conn=%#llx nb=%d snb=%d lr=%#llx -> -1 errno=%d",
                    int(peek), fd, len,
                    static_cast<unsigned long long>(c.x[0]),
                    int(conn_nb), int(s->nonblocking),
                    static_cast<unsigned long long>(c.x[30]),
                    g_last_errno);
            return;
        }
    }
    int r = recv(s->handle, reinterpret_cast<char*>(c.x[1]), int(len),
                 peek ? MSG_PEEK : 0);
    if (r == SOCKET_ERROR) {
        int wsa_err = WSAGetLastError();
        host_fail(c, wsa_err);
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read %s peek=%d fd=%d req=%zu conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> -1 errno=%d",
                wsa_err == WSAEWOULDBLOCK ? "would_block" : "err",
                int(peek), fd, len,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                g_last_errno);
        return;
    }
    if (g_trace_ssl_read.fetch_add(1) < 16)
        log("[local-nex] ssl_conn_read peek=%d fd=%d req=%zu -> %d",
            int(peek), fd, len, r);
    c.x[0] = uint64_t(r);
}

void ssl_conn_read_res(CPU& c, bool peek) {
    // C API / C++ Result overload: (Connection* this, char* buf, int* out_read, uint32_t len) -> nn::Result
    if (!c.x[2]) {
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read_res null_out peek=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                int(peek),
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultNull);
        c.x[0] = kSslResultNull;
        return;
    }
    int fd = -1;
    bool conn_nb = false;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            write_at<int32_t>(c.x[2], -1);
            if (g_trace_ssl_read.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_read_res no_conn peek=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                    int(peek),
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]),
                    kSslResultErr);
            c.x[0] = kSslResultErr;
            return;
        }
        fd = e->fd;
        conn_nb = e->nonblocking;
    }
    auto s = lookup_fd(fd);
    if (!s) {
        write_at<int32_t>(c.x[2], -1);
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read_res no_fd peek=%d fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                int(peek), fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr);
        c.x[0] = kSslResultErr;
        return;
    }
    size_t len = size_t(uint32_t(c.x[3]));
    if (len && !region(c.x[1], len, 2)) {
        write_at<int32_t>(c.x[2], -1);
        g_last_errno = kErrFault;
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read_res bad_region peek=%d fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                int(peek), fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr);
        c.x[0] = kSslResultErr;
        return;
    }
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e || !e->handshake_done) {
            write_at<int32_t>(c.x[2], -1);
            c.x[0] = kSslResultErr;
            return;
        }
        int fr = schannel_fill_dec(*e, s->handle);
        if (fr == -2) {
            write_at<int32_t>(c.x[2], 0);
            g_last_errno = kErrAgain;
            c.x[0] = kSslResultWouldBlock;
            return;
        }
        if (fr < 0) {
            write_at<int32_t>(c.x[2], -1);
            c.x[0] = kSslResultErr;
            return;
        }
        size_t copy = std::min(len, e->dec_out.size());
        if (copy) {
            std::memcpy(reinterpret_cast<void*>(c.x[1]), e->dec_out.data(), copy);
            if (!peek) e->dec_out.erase(e->dec_out.begin(), e->dec_out.begin() + static_cast<ptrdiff_t>(copy));
        }
        write_at<int32_t>(c.x[2], int32_t(copy));
        c.x[0] = 0;
        return;
    }
    if (peek || conn_nb || s->nonblocking) {
        WSAPOLLFD pfd{};
        pfd.fd = s->handle;
        pfd.events = POLLRDNORM;
        int prc = WSAPoll(&pfd, 1, 0);
        if (prc == 0) {
            // No data ready and no POLLHUP/POLLERR: return WouldBlock immediately without blocking.
            write_at<int32_t>(c.x[2], 0);
            g_last_errno = kErrAgain;
            if (g_trace_ssl_read.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_read_res poll_would_block peek=%d fd=%d req=%zu conn=%#llx nb=%d snb=%d lr=%#llx -> res=%#x errno=%d",
                    int(peek), fd, len,
                    static_cast<unsigned long long>(c.x[0]),
                    int(conn_nb), int(s->nonblocking),
                    static_cast<unsigned long long>(c.x[30]),
                    kSslResultWouldBlock, g_last_errno);
            c.x[0] = kSslResultWouldBlock;
            return;
        }
    }
    int r = recv(s->handle, reinterpret_cast<char*>(c.x[1]), int(len),
                 peek ? MSG_PEEK : 0);
    if (r == SOCKET_ERROR) {
        int wsa_err = WSAGetLastError();
        g_last_errno = map_wsa_errno(wsa_err);
        if (wsa_err == WSAEWOULDBLOCK) {
            write_at<int32_t>(c.x[2], 0);
            if (g_trace_ssl_read.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_read_res would_block peek=%d fd=%d req=%zu conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x errno=%d",
                    int(peek), fd, len,
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]),
                    kSslResultWouldBlock, g_last_errno);
            c.x[0] = kSslResultWouldBlock;
            return;
        }
        write_at<int32_t>(c.x[2], -1);
        if (g_trace_ssl_read.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_read_res err peek=%d fd=%d req=%zu conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x errno=%d",
                int(peek), fd, len,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr, g_last_errno);
        c.x[0] = kSslResultErr;
        return;
    }
    write_at<int32_t>(c.x[2], int32_t(r));
    if (g_trace_ssl_read.fetch_add(1) < 16)
        log("[local-nex] ssl_conn_read_res peek=%d fd=%d req=%zu -> read=%d res=0",
            int(peek), fd, len, r);
    c.x[0] = 0;
}

void ssl_conn_pending(CPU& c) {
    int fd = -1;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            if (g_trace_ssl_pending.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_pending no_conn conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]));
            return fail(c, kErrBadFd);
        }
        fd = e->fd;
    }
    auto s = lookup_fd(fd);
    if (!s) {
        if (g_trace_ssl_pending.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_pending no_fd fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]));
        return fail(c, kErrBadFd);
    }
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) return fail(c, kErrBadFd);
        if (!e->dec_out.empty()) {
            c.x[0] = uint64_t(e->dec_out.size());
            return;
        }
    }
    u_long avail = 0;
    if (ioctlsocket(s->handle, FIONREAD, &avail) == SOCKET_ERROR) {
        int wsa_err = WSAGetLastError();
        if (g_trace_ssl_pending.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_pending err fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx wsa=%d",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                wsa_err);
        return host_fail(c, wsa_err);
    }
    c.x[0] = uint64_t(avail);
}

void ssl_conn_pending_res(CPU& c) {
    // C API / C++ Result overload: (Connection* this, int* out_pending) -> nn::Result
    if (!c.x[1]) {
        if (g_trace_ssl_pending.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_pending_res null_out conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultNull);
        c.x[0] = kSslResultNull;
        return;
    }
    int fd = -1;
    {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            write_at<int32_t>(c.x[1], -1);
            if (g_trace_ssl_pending.fetch_add(1) < 16)
                log("[local-nex] ssl_conn_pending_res no_conn conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                    static_cast<unsigned long long>(c.x[0]),
                    static_cast<unsigned long long>(c.x[1]),
                    static_cast<unsigned long long>(c.x[2]),
                    static_cast<unsigned long long>(c.x[3]),
                    static_cast<unsigned long long>(c.x[30]),
                    kSslResultErr);
            c.x[0] = kSslResultErr;
            return;
        }
        fd = e->fd;
    }
    auto s = lookup_fd(fd);
    if (!s) {
        write_at<int32_t>(c.x[1], -1);
        if (g_trace_ssl_pending.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_pending_res no_fd fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr);
        c.x[0] = kSslResultErr;
        return;
    }
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            write_at<int32_t>(c.x[1], -1);
            c.x[0] = kSslResultErr;
            return;
        }
        if (!e->dec_out.empty()) {
            write_at<int32_t>(c.x[1], int32_t(e->dec_out.size()));
            c.x[0] = 0;
            return;
        }
    }
    u_long avail = 0;
    if (ioctlsocket(s->handle, FIONREAD, &avail) == SOCKET_ERROR) {
        int wsa_err = WSAGetLastError();
        g_last_errno = map_wsa_errno(wsa_err);
        write_at<int32_t>(c.x[1], -1);
        if (g_trace_ssl_pending.fetch_add(1) < 16)
            log("[local-nex] ssl_conn_pending_res err fd=%d conn=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx -> res=%#x errno=%d",
                fd,
                static_cast<unsigned long long>(c.x[0]),
                static_cast<unsigned long long>(c.x[1]),
                static_cast<unsigned long long>(c.x[2]),
                static_cast<unsigned long long>(c.x[3]),
                static_cast<unsigned long long>(c.x[30]),
                kSslResultErr, g_last_errno);
        c.x[0] = kSslResultErr;
        return;
    }
    write_at<int32_t>(c.x[1], int32_t(avail));
    c.x[0] = 0;
}

void ssl_conn_do_handshake_cert(CPU& c) {
    if (c.x[1]) write_at<uint32_t>(c.x[1], 0);
    if (c.x[2]) write_at<uint32_t>(c.x[2], 0);
    if (g_rustendo_mode.load()) {
        std::lock_guard<std::mutex> lk(g_ssl_mu);
        auto* e = find_ssl_conn(c.x[0]);
        if (!e) {
            c.x[0] = kSslResultErr;
            return;
        }
        auto s = lookup_fd(e->fd);
        if (!s) {
            c.x[0] = kSslResultErr;
            return;
        }
        c.x[0] = schannel_handshake(*e, s->handle);
        return;
    }
    if (g_trace_ssl_handshake.fetch_add(1) < 16)
        log("[local-nex] ssl DoHandshakeWithCertBuffer conn=%#llx x1=%#llx x2=%#llx lr=%#llx",
            static_cast<unsigned long long>(c.x[0]),
            static_cast<unsigned long long>(c.x[1]),
            static_cast<unsigned long long>(c.x[2]),
            static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void ssl_conn_do_handshake(CPU& c) {
    if (!g_rustendo_mode.load()) {
        c.x[0] = 0;
        return;
    }
    std::lock_guard<std::mutex> lk(g_ssl_mu);
    auto* e = find_ssl_conn(c.x[0]);
    if (!e) {
        c.x[0] = kSslResultErr;
        return;
    }
    auto s = lookup_fd(e->fd);
    if (!s) {
        c.x[0] = kSslResultErr;
        return;
    }
    c.x[0] = schannel_handshake(*e, s->handle);
}

void err_show_error(CPU& c) {
    log("[local-nex] ShowError(Result=%#x) lr=%#llx",
        uint32_t(c.x[0]),
        static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void err_show_error_code(CPU& c) {
    uint32_t category = uint32_t(c.x[0] & 0xffffffffull);
    uint32_t number = uint32_t(c.x[0] >> 32);
    log("[local-nex] ShowError(ErrorCode=%04u-%04u raw=%#llx) lr=%#llx",
        category, number,
        static_cast<unsigned long long>(c.x[0]),
        static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void err_show_error_variant(CPU& c) {
    uint32_t type = 0;
    uint64_t val = 0;
    if (c.x[0]) {
        read_at<uint32_t>(c.x[0], type);
        read_at<uint64_t>(c.x[0] + 8, val);
    }
    log("[local-nex] ShowError(Variant type=%u val=%#llx) lr=%#llx",
        type,
        static_cast<unsigned long long>(val),
        static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void err_show_application_error(CPU& c) {
    uint32_t code = 0;
    if (c.x[0]) read_at<uint32_t>(c.x[0], code);
    log("[local-nex] ShowApplicationError(code=%#x) lr=%#llx",
        code,
        static_cast<unsigned long long>(c.x[30]));
    c.x[0] = 0;
}

void reg_pair(const char* cpp_name, const char* c_name, HleFn fn) {
    HleRegistrar(cpp_name, fn);
    if (c_name) HleRegistrar(c_name, fn);
}

}  // namespace

namespace {

void register_hle_shims() {
    // nn::nifm
    HleRegistrar("_ZN2nn4nifm10InitializeEv", ok);
    HleRegistrar("_ZN2nn4nifm18IsNetworkAvailableEv", one);
    HleRegistrar("_ZN2nn4nifm19SetLocalNetworkModeEb", ok);
    HleRegistrar("_ZN2nn4nifm20SubmitNetworkRequestEv", nifm_submit_request);
    HleRegistrar("_ZN2nn4nifm27SubmitNetworkRequestAndWaitEv", nifm_submit_request_and_wait);
    HleRegistrar("_ZN2nn4nifm22IsNetworkRequestOnHoldEv", ok);
    HleRegistrar("_ZN2nn4nifm20CancelNetworkRequestEv", ok);
    HleRegistrar("_ZN2nn4nifm11GetClientIdEv", one);
    HleRegistrar("_ZN2nn4nifm28IsAnyInternetRequestAcceptedENS0_8ClientIdE", one);
    HleRegistrar("_ZN2nn4nifm26HandleNetworkRequestResultEv", nifm_handle_request_result);
    HleRegistrar("_ZN2nn4nifm26GetCurrentPrimaryIpAddressEP7in_addr", nifm_primary_ip);
    HleRegistrar("_ZN2nn4nifm22GetCurrentIpConfigInfoEP7in_addrS2_S2_S2_S2_", nifm_ip_config);
    reg_pair("_ZN2nn4nifm22GetCurrentProxySettingEPNS0_12ProxySettingE",
             "nnnifmGetCurrentProxySetting", nifm_proxy_setting);

    // nn::err (trace only when NX_LOCAL_NEX_SERVER is active; do not halt)
    HleRegistrar("_ZN2nn3err9ShowErrorENS_6ResultE", err_show_error);
    HleRegistrar("_ZN2nn3err9ShowErrorENS0_9ErrorCodeE", err_show_error_code);
    HleRegistrar("_ZN2nn3err9ShowErrorERKNS0_18ErrorResultVariantE", err_show_error_variant);
    HleRegistrar("_ZN2nn3err20ShowApplicationErrorERKNS0_19ApplicationErrorArgE",
                 err_show_application_error);

    // nn::nsd
    HleRegistrar("_ZN2nn3nsd9ResolveExEPNS0_4FqdnERKS1_", nsd_resolve);
    HleRegistrar("_ZN2nn3nsd7ResolveEPNS0_4FqdnERKS1_", nsd_resolve);

    // nn::account
    HleRegistrar("_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE",
                 acc_is_nsa_available);
    HleRegistrar("_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE",
                 acc_ensure_nsa_available);
    HleRegistrar("_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE",
                 acc_get_nsa_id);
    HleRegistrar("_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE",
                 acc_ensure_id_token_cache_async);
    HleRegistrar("_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE",
                 acc_load_id_token_cache);
    HleRegistrar("_ZN2nn7account12AsyncContextC1Ev", ok);
    HleRegistrar("_ZN2nn7account12AsyncContextD1Ev", ok);
    HleRegistrar("_ZN2nn7account12AsyncContext7HasDoneEPb", acc_async_has_done);
    HleRegistrar("_ZN2nn7account12AsyncContext9GetResultEv", ok);
    HleRegistrar("_ZN2nn7account12AsyncContext6CancelEv", ok);
    HleRegistrar("_ZN2nn7account12AsyncContext14GetSystemEventEPNS_2os11SystemEventE",
                 acc_async_get_system_event);

    // nn::friends (only active when NX_LOCAL_NEX_SERVER is enabled)
    HleRegistrar("_ZN2nn7friends10InitializeEv", ok);
    HleRegistrar("_ZN2nn7friends12SetAllocatorEPFPvmEPFvS1_mE", ok);
    HleRegistrar("_ZN2nn7friends12UserPresence10InitializeERKNS_7account3UidE", ok);
    HleRegistrar("_ZN2nn7friends12UserPresence11SetAppValueEPKcS3_", ok);
    HleRegistrar("_ZN2nn7friends12UserPresence6CommitEv", ok);
    HleRegistrar("_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE",
                 friends_get_friend_list);
    HleRegistrar("_ZN2nn7friends16UpdateFriendInfoEPNS0_6FriendERKNS_7account3UidEPKNS3_23NetworkServiceAccountIdEi",
                 friends_update_friend_info);
    HleRegistrar("_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb",
                 friends_get_play_history_key);
    HleRegistrar("_ZN2nn7friends14AddPlayHistoryERKNS_7account3UidERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameESA_",
                 ok);
    HleRegistrar("_ZN2nn7friends14ShowFriendListERKNS_7account3UidE", ok);
    HleRegistrar("_ZN2nn7friends28DeclareOpenOnlinePlaySessionERKNS_7account3UidE", ok);
    HleRegistrar("_ZN2nn7friends29DeclareCloseOnlinePlaySessionERKNS_7account3UidE", ok);
    HleRegistrar("_ZN2nn7friends17NotificationQueue10InitializeERKNS_7account3UidE", ok);
    HleRegistrar("_ZN2nn7friends17NotificationQueue8FinalizeEv", ok);
    HleRegistrar("_ZN2nn7friends17NotificationQueue3PopEPNS0_16NotificationInfoE",
                 friends_notif_pop);

    // nn::time AsyncEnsureNetworkClockAvailabilityTask
    HleRegistrar("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTaskC1Ev",
                 ntc_task_ctor);
    HleRegistrar("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask10InitializeENS_2os14EventClearModeE",
                 ntc_task_init);
    HleRegistrar("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask14GetFinishEventEv",
                 ntc_task_get_finish_event);
    HleRegistrar("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9StartTaskEv",
                 ntc_task_start);
    HleRegistrar("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask9GetResultEv", ok);
    HleRegistrar("_ZN2nn4time39AsyncEnsureNetworkClockAvailabilityTask6CancelEv", ok);

    // nn::socket + nnsocket aliases
    reg_pair("_ZN2nn6socket10InitializeEPvmmi", "nnsocketInitialize", sock_initialize);
    reg_pair("_ZN2nn6socket8FinalizeEv", "nnsocketFinalize", ok);
    reg_pair("_ZN2nn6socket6SocketEiii", "nnsocketSocket", sock_socket);
    reg_pair("_ZN2nn6socket7ConnectEiPK8sockaddrj", "nnsocketConnect", sock_connect);
    reg_pair("_ZN2nn6socket4BindEiPK8sockaddrj", "nnsocketBind", sock_bind);
    reg_pair("_ZN2nn6socket4SendEiPKvmi", "nnsocketSend", sock_send);
    reg_pair("_ZN2nn6socket4RecvEiPvmi", "nnsocketRecv", sock_recv);
    reg_pair("_ZN2nn6socket6SendToEiPKvmiPK8sockaddrj", "nnsocketSendTo", sock_sendto);
    reg_pair("_ZN2nn6socket8RecvFromEiPvmiP8sockaddrPj", "nnsocketRecvFrom", sock_recvfrom);
    reg_pair("_ZN2nn6socket4PollEP6pollfdmi", "nnsocketPoll", sock_poll);
    reg_pair("_ZN2nn6socket6SelectEiP6fd_setS2_S2_P7timeval", "nnsocketSelect", sock_select);
    HleRegistrar("_ZN2nn6socket6detail6SelectEiP6fd_setS3_S3_P7timeval", sock_select);
    reg_pair("_ZN2nn6socket5CloseEi", "nnsocketClose", sock_close);
    reg_pair("_ZN2nn6socket8ShutdownEii", "nnsocketShutdown", sock_shutdown);
    reg_pair("_ZN2nn6socket5FcntlEiiz", "nnsocketFcntl", sock_fcntl);
    reg_pair("_ZN2nn6socket10GetSockOptEiiiPvPj", "nnsocketGetSockOpt", sock_getsockopt);
    reg_pair("_ZN2nn6socket10SetSockOptEiiiPKvj", "nnsocketSetSockOpt", sock_setsockopt);
    reg_pair("_ZN2nn6socket11GetSockNameEiP8sockaddrPj", "nnsocketGetSockName",
             [](CPU& c) { sock_name(c, false); });
    reg_pair("_ZN2nn6socket11GetPeerNameEiP8sockaddrPj", "nnsocketGetPeerName",
             [](CPU& c) { sock_name(c, true); });
    reg_pair("_ZN2nn6socket12GetLastErrnoEv", "nnsocketGetLastErrno",
             [](CPU& c) { c.x[0] = uint64_t(g_last_errno); });
    reg_pair("_ZN2nn6socket12SetLastErrnoEi", "nnsocketSetLastErrno",
             [](CPU& c) { g_last_errno = int(c.x[0]); c.x[0] = 0; });
    reg_pair("_ZN2nn6socket8InetAtonEPKcP7in_addr", "nnsocketInetAton", sock_inet_aton);
    reg_pair("_ZN2nn6socket8InetNtoaE7in_addr", "nnsocketInetNtoa", sock_inet_ntoa);
    reg_pair("_ZN2nn6socket8InetPtonEiPKcPv", "nnsocketInetPton", sock_inet_pton);
    reg_pair("_ZN2nn6socket8InetNtopEiPKvPcj", "nnsocketInetNtop", sock_inet_ntop);
    reg_pair("_ZN2nn6socket9InetHtonlEj", "nnsocketInetHtonl",
             [](CPU& c) { c.x[0] = htonl(uint32_t(c.x[0])); });
    reg_pair("_ZN2nn6socket9InetHtonsEt", "nnsocketInetHtons",
             [](CPU& c) { c.x[0] = htons(uint16_t(c.x[0])); });
    reg_pair("_ZN2nn6socket9InetNtohlEj", "nnsocketInetNtohl",
             [](CPU& c) { c.x[0] = ntohl(uint32_t(c.x[0])); });
    reg_pair("_ZN2nn6socket9InetNtohsEt", "nnsocketInetNtohs",
             [](CPU& c) { c.x[0] = ntohs(uint16_t(c.x[0])); });
    reg_pair("_ZN2nn6socket11GAIStrErrorEi", "nnsocketGAIStrError",
             [](CPU& c) {
                 static const char kMsg[] = "local-nex address resolution error";
                 c.x[0] = reinterpret_cast<uint64_t>(kMsg);
             });
    reg_pair("_ZN2nn6socket11GetAddrInfoEPKcS2_PK8addrinfoPPS3_", "nnsocketGetAddrInfo",
             sock_getaddrinfo);
    reg_pair("_ZN2nn6socket12FreeAddrInfoEP8addrinfo", "nnsocketFreeAddrInfo",
             sock_freeaddrinfo);
    reg_pair("_ZN2nn6socket13GetHostByNameEPKc", "nnsocketGetHostByName",
             sock_gethostbyname);
    HleRegistrar("nnsocketRequestCancelHandle", sock_request_cancel_handle);
    HleRegistrar("nnsocketGetHostByNameCancel", sock_gethostbyname);
    HleRegistrar("nnsocketCancel", sock_cancel);

    // nn::ssl + nnssl aliases (plaintext loopback passthrough)
    reg_pair("_ZN2nn3ssl10InitializeEv", "nnsslInitialize", ok);
    reg_pair("_ZN2nn3ssl8FinalizeEv", "nnsslFinalize", ok);
    reg_pair("_ZN2nn3ssl7Context6CreateENS1_10SslVersionE", "nnsslContextCreate", ssl_ctx_create);
    reg_pair("_ZN2nn3ssl7Context7DestroyEv", "nnsslContextDestroy", ok);
    reg_pair("_ZN2nn3ssl7Context12GetContextIdEPm", "nnsslContextGetContextId", ssl_ctx_get_id);
    HleRegistrar("_ZN2nn3ssl7Context15ImportServerPkiEPmPKcjNS0_17CertificateFormatE",
                 ssl_ctx_import_server_pki);
    reg_pair("_ZN2nn3ssl10Connection6CreateEPNS0_7ContextE", "nnsslConnectionCreate",
             ssl_conn_create);
    reg_pair("_ZN2nn3ssl10Connection7DestroyEv", "nnsslConnectionDestroy", ssl_conn_destroy);
    reg_pair("_ZN2nn3ssl10Connection19SetSocketDescriptorEi",
             "nnsslConnectionSetSocketDescriptor", ssl_conn_set_fd);
    reg_pair("_ZN2nn3ssl10Connection11SetHostNameEPKcj", "nnsslConnectionSetHostName",
             ssl_conn_set_hostname);
    reg_pair("_ZN2nn3ssl10Connection15SetVerifyOptionENS1_12VerifyOptionE",
             "nnsslConnectionSetVerifyOption", ok);
    reg_pair("_ZN2nn3ssl10Connection9SetIoModeENS1_6IoModeE", "nnsslConnectionSetIoMode",
             ssl_conn_set_io_mode);
    reg_pair("_ZN2nn3ssl10Connection19SetSessionCacheModeENS1_16SessionCacheModeE",
             "nnsslConnectionSetSessionCacheMode", ok);
    reg_pair("_ZN2nn3ssl10Connection9SetOptionENS1_10OptionTypeEb",
             "nnsslConnectionSetOption", ok);
    reg_pair("_ZN2nn3ssl10Connection18GetVerifyCertErrorEPNS_6ResultE",
             "nnsslConnectionGetVerifyCertError", ssl_conn_get_verify_err);
    reg_pair("_ZN2nn3ssl10Connection15GetConnectionIdEPm", "nnsslConnectionGetConnectionId",
             ssl_conn_get_id);
    reg_pair("_ZN2nn3ssl10Connection11DoHandshakeEv", "nnsslConnectionDoHandshake",
             ssl_conn_do_handshake);
    HleRegistrar("nnsslConnectionDoHandshakeWithCertBuffer", ssl_conn_do_handshake_cert);
    HleRegistrar("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_", ssl_conn_do_handshake_cert);
    HleRegistrar("_ZN2nn3ssl10Connection11DoHandshakeEPjS2_Pcj", ssl_conn_do_handshake_cert);
    HleRegistrar("_ZN2nn3ssl10Connection5WriteEPKcj", ssl_conn_write);
    reg_pair("_ZN2nn3ssl10Connection5WriteEPKcPij", "nnsslConnectionWrite", ssl_conn_write_res);
    HleRegistrar("_ZN2nn3ssl10Connection4ReadEPcj",
                 [](CPU& c) { ssl_conn_read(c, false); });
    reg_pair("_ZN2nn3ssl10Connection4ReadEPcPij", "nnsslConnectionRead",
             [](CPU& c) { ssl_conn_read_res(c, false); });
    reg_pair("_ZN2nn3ssl10Connection4PeekEPcPij", "nnsslConnectionPeek",
             [](CPU& c) { ssl_conn_read_res(c, true); });
    HleRegistrar("_ZN2nn3ssl10Connection7PendingEv", ssl_conn_pending);
    reg_pair("_ZN2nn3ssl10Connection7PendingEPi", "nnsslConnectionPending", ssl_conn_pending_res);
}

bool resolve_host_endpoint(const std::string& host, uint32_t placeholder_net,
                           uint32_t& out_net, bool& out_is_v6, sockaddr_in6& out_v6) {
    out_is_v6 = false;
    out_v6 = {};
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) {
        out_net = placeholder_net;
        return false;
    }
    bool found_v4 = false;
    for (addrinfo* p = res; p; p = p->ai_next) {
        if (p->ai_family == AF_INET) {
            out_net = reinterpret_cast<const sockaddr_in*>(p->ai_addr)->sin_addr.s_addr;
            found_v4 = true;
            break;
        }
    }
    if (!found_v4) {
        for (addrinfo* p = res; p; p = p->ai_next) {
            if (p->ai_family == AF_INET6) {
                out_v6 = *reinterpret_cast<const sockaddr_in6*>(p->ai_addr);
                out_is_v6 = true;
                out_net = placeholder_net;
                break;
            }
        }
    }
    freeaddrinfo(res);
    return found_v4 || out_is_v6;
}

}  // namespace

bool enabled() { return g_active.load(); }

void install(const char* env_value) {
    if (!env_value || !*env_value) return;

    const char* lan_peer = std::getenv("NX_LAN_PEER");
    if (lan_peer && *lan_peer) {
        throw std::runtime_error(
            "local-nex: NX_LOCAL_NEX_SERVER and NX_LAN_PEER cannot both be set");
    }

    uint16_t port = 0;
    if (!parse_server_env(env_value, port)) {
        throw std::runtime_error(
            std::string("local-nex: invalid NX_LOCAL_NEX_SERVER (must be 127.0.0.1:<port>): ") +
            env_value);
    }

    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        throw std::runtime_error("local-nex: WSAStartup failed");
    }

    g_auth_port = port;
    g_rustendo_mode.store(false);
    g_active.store(true);
    log("[local-nex] enabled loopback NEX override -> 127.0.0.1:%u", g_auth_port);
    register_hle_shims();
}

void install_rustendo(const std::string& server_host, const std::string& nat_host) {
    if (g_active.load()) return;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        throw std::runtime_error("rustendo: WSAStartup failed");
    }
    g_rustendo_server_host = server_host;
    g_rustendo_nat_host = nat_host.empty() ? server_host : nat_host;
    resolve_host_endpoint(g_rustendo_server_host, kPlaceholderServerNet,
                          g_rustendo_server_net, g_rustendo_server_is_v6, g_rustendo_server_v6);
    resolve_host_endpoint(g_rustendo_nat_host, kPlaceholderNatNet,
                          g_rustendo_nat_net, g_rustendo_nat_is_v6, g_rustendo_nat_v6);
    g_online_local_ip_net = probe_outbound_local_ipv4(g_rustendo_server_net);
    g_rustendo_mode.store(true);
    g_active.store(true);
    const std::string server_ip_s = loopback_ip_str(g_rustendo_server_net);
    const std::string nat_ip_s = loopback_ip_str(g_rustendo_nat_net);
    const std::string local_ip_s = loopback_ip_str(g_online_local_ip_net);
    log("[local-nex] online mode enabled server=%s (%s%s) nat=%s (%s%s) local_ip=%s",
        g_rustendo_server_host.c_str(), server_ip_s.c_str(),
        g_rustendo_server_is_v6 ? ",v6" : ",v4",
        g_rustendo_nat_host.c_str(), nat_ip_s.c_str(),
        g_rustendo_nat_is_v6 ? ",v6" : ",v4",
        local_ip_s.c_str());
    if (!g_rustendo_server_is_v6 && !g_rustendo_nat_is_v6 &&
        g_rustendo_server_net == g_rustendo_nat_net) {
        log("[local-nex] WARN: server (%s) and nat (%s) resolved to identical IP (%s); nn-nncs dual-IP NAT detection may stall before matchmaking",
            g_rustendo_server_host.c_str(), g_rustendo_nat_host.c_str(),
            loopback_ip_str(g_rustendo_server_net));
    }
    register_hle_shims();
}

}  // namespace nx::local_nex
#endif
