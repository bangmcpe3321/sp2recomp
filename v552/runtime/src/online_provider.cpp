#include "online_provider.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <shellapi.h>

#include <nx/runtime.h>

#include "local_nex.h"
#include "platform.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace nx::online {
namespace {

constexpr const char* kClientVersion = "1.0.7";
constexpr const char* kAppIdUpper = "01003BC0000A0000";
constexpr const char* kAppIdLower = "01003bc0000a0000";
constexpr int64_t kRefreshLeadSec = 300;
constexpr int64_t kIdTokenLeadSec = 120;
constexpr int64_t kPinsRefreshMinIntervalSec = 60;
constexpr int kOAuthTimeoutSec = 180;

namespace fs = std::filesystem;

enum class ProviderKind { None, OpenPak, Rustendo };

struct ProviderSpec {
    ProviderKind kind;
    const char* id;
    const char* display_name;
    const char* log_tag;
    const char* default_server;
    const char* default_client_id;
    const char* oauth_scope;
    const char* appdata_subdir;
    const wchar_t* dpapi_desc;
    const char* env_prefix;
    const char* status_path;
    const char* tls_pins_path;
    const char* presence_path;
    const char* bcat_path;
    int presence_interval_sec;
    bool use_openpak_api;
};

constexpr ProviderSpec kOpenPakSpec{
    ProviderKind::OpenPak,
    "openpak",
    "OpenPak",
    "[openpak]",
    "https://openpak.org",
    "recomp-sp2",
    "identity friends presence game:switch bcat",
    "openpak",
    L"sp2recomp-openpak",
    "NX_OPENPAK_",
    "/api/recomp/v1/status",
    "/api/recomp/v1/tls-pins",
    "/api/recomp/v1/presence",
    "/api/recomp/v1/bcat/01003bc0000a0000",
    50,
    true,
};

constexpr ProviderSpec kRustendoSpec{
    ProviderKind::Rustendo,
    "rustendo",
    "Rustendo",
    "[rustendo]",
    "https://rustendo.network",
    "",
    "identity friends presence game saves",
    "rustendo",
    L"sp2recomp-rustendo",
    "NX_RUSTENDO_",
    "/api/status",
    "/api/tls-pins",
    "/api/presence",
    "/api/bcat/01003BC0000A0000",
    60,
    false,
};

struct ParsedUrl {
    bool valid = false;
    bool is_https = false;
    std::string scheme;
    std::string host;
    uint16_t port = 0;
    std::string base_path;
};

struct Config {
    const ProviderSpec* spec = &kOpenPakSpec;
    std::string server;
    std::string client_id;
    std::vector<std::string> manual_pins;
    bool bcat = true;
    bool cloud_saves = false;
    bool signout = false;
    bool is_default_server = true;
    std::string origin_tag = "live";
    ParsedUrl url{};
};

struct TokenState {
    std::string access_token;
    std::string refresh_token;
    int64_t expires_at = 0;  // Unix epoch seconds
};

struct IdTokenState {
    std::string id_token;
    std::string nickname;
    int64_t expires_at = 0;
};

struct HttpResponse {
    bool transport_ok = false;
    int status = 0;
    std::string body;
};

std::atomic<bool> g_active{false};
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_online_play{false};

Config g_cfg{};
NetworkConfig g_net_cfg{};

std::string g_oauth_authorize = "/oauth/authorize";
std::string g_oauth_token = "/oauth/token";
std::string g_oauth_revoke = "/oauth/revoke";

std::mutex g_token_mu;
TokenState g_tokens{};

std::mutex g_id_mu;
IdTokenState g_id_token{};

std::mutex g_pins_mu;
std::vector<std::string> g_pins{};
int64_t g_last_pins_fetch = 0;

std::mutex g_bg_mu;
std::condition_variable g_bg_cv;
std::thread g_bg_thread;

// ---- small string/time/crypto helpers --------------------------------------

inline const char* tag() {
    return g_cfg.spec ? g_cfg.spec->log_tag : "[online]";
}

int64_t now_epoch() {
    return static_cast<int64_t>(std::time(nullptr));
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string to_lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::string strip_trailing_slashes(std::string s) {
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

const char* provider_env(const ProviderSpec& spec, const char* suffix) {
    std::string key = std::string(spec.env_prefix) + suffix;
    if (const char* v = std::getenv(key.c_str()); v && *v) return v;
    std::string generic = std::string("NX_ONLINE_") + suffix;
    if (const char* v = std::getenv(generic.c_str()); v && *v) return v;
    return nullptr;
}

const ProviderSpec* select_provider_from_env() {
    if (const char* p = std::getenv("NX_ONLINE_PROVIDER"); p && *p) {
        std::string low = to_lower(trim(p));
        if (low == "openpak") return &kOpenPakSpec;
        if (low == "rustendo") return &kRustendoSpec;
        if (low == "offline" || low == "none" || low == "0") return nullptr;
        log("[online] WARN: unknown NX_ONLINE_PROVIDER='%s' (expected offline|openpak|rustendo)", p);
        return nullptr;
    }
    if (const char* op = std::getenv("NX_OPENPAK"); op && *op == '1') return &kOpenPakSpec;
    if (const char* ru = std::getenv("NX_RUSTENDO"); ru && *ru == '1') return &kRustendoSpec;
    return nullptr;
}

std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string base64_encode(const uint8_t* data, size_t len, bool url_safe, bool pad) {
    static constexpr char kStd[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static constexpr char kUrl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const char* tbl = url_safe ? kUrl : kStd;
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(tbl[(v >> 18) & 0x3f]);
        out.push_back(tbl[(v >> 12) & 0x3f]);
        if (i + 1 < len) {
            out.push_back(tbl[(v >> 6) & 0x3f]);
        } else if (pad) {
            out.push_back('=');
        }
        if (i + 2 < len) {
            out.push_back(tbl[v & 0x3f]);
        } else if (pad) {
            out.push_back('=');
        }
    }
    return out;
}

std::string hex_encode(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0xf]);
        out.push_back(kHex[data[i] & 0xf]);
    }
    return out;
}

bool sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
            if (BCryptHashData(hash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0 &&
                BCryptFinishHash(hash, out, 32, 0) == 0) {
                ok = true;
            }
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

std::string random_url_safe(size_t count) {
    static constexpr char kChars[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    constexpr size_t kN = sizeof(kChars) - 1;
    std::vector<uint8_t> buf(count);
    if (BCryptGenRandom(nullptr, buf.data(), static_cast<ULONG>(buf.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return {};
    }
    std::string out;
    out.reserve(count);
    for (uint8_t b : buf) out.push_back(kChars[b % kN]);
    return out;
}

std::string url_encode(const std::string& s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xf]);
            out.push_back(kHex[c & 0xf]);
        }
    }
    return out;
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string url_decode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out.push_back(' ');
        } else if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hex_val(s[i + 1]);
            int lo = hex_val(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(s[i]);
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::vector<std::string> split_csv(const std::string& s) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(',', pos);
        std::string item = trim(s.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
        if (!item.empty()) out.push_back(item);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

// ---- minimal JSON helpers ---------------------------------------------------

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

size_t json_find_value(const std::string& json, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        size_t after = pos + needle.size();
        while (after < json.size() && std::isspace(static_cast<unsigned char>(json[after]))) ++after;
        if (after < json.size() && json[after] == ':') {
            ++after;
            while (after < json.size() && std::isspace(static_cast<unsigned char>(json[after]))) ++after;
            return after;
        }
        pos = after;
    }
    return std::string::npos;
}

bool json_parse_string_at(const std::string& json, size_t pos, std::string& out, size_t* end_pos = nullptr) {
    if (pos >= json.size() || json[pos] != '"') return false;
    out.clear();
    for (size_t i = pos + 1; i < json.size(); ++i) {
        char c = json[i];
        if (c == '\\' && i + 1 < json.size()) {
            char n = json[++i];
            switch (n) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(n); break;
            }
            continue;
        }
        if (c == '"') {
            if (end_pos) *end_pos = i + 1;
            return true;
        }
        out.push_back(c);
    }
    return false;
}

std::string json_get_string(const std::string& json, const char* key) {
    size_t pos = json_find_value(json, key);
    std::string out;
    if (pos != std::string::npos && json_parse_string_at(json, pos, out)) return out;
    return {};
}

int64_t json_get_int64(const std::string& json, const char* key, int64_t fallback = 0) {
    size_t pos = json_find_value(json, key);
    if (pos == std::string::npos) return fallback;
    if (pos < json.size() && json[pos] == '"') {
        std::string s;
        if (json_parse_string_at(json, pos, s)) {
            char* end = nullptr;
            long long v = std::strtoll(s.c_str(), &end, 10);
            if (end && end != s.c_str()) return static_cast<int64_t>(v);
        }
        return fallback;
    }
    char* end = nullptr;
    long long v = std::strtoll(json.c_str() + pos, &end, 10);
    return (end && end != json.c_str() + pos) ? static_cast<int64_t>(v) : fallback;
}

std::vector<std::string> json_get_string_array(const std::string& json, const char* key) {
    std::vector<std::string> out;
    size_t pos = key ? json_find_value(json, key) : json.find('[');
    if (pos == std::string::npos) return out;
    if (pos >= json.size() || json[pos] != '[') return out;
    ++pos;
    while (pos < json.size()) {
        while (pos < json.size() && (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ','))
            ++pos;
        if (pos >= json.size() || json[pos] == ']') break;
        std::string item;
        size_t end_pos = pos;
        if (json_parse_string_at(json, pos, item, &end_pos)) {
            out.push_back(std::move(item));
            pos = end_pos;
        } else {
            break;
        }
    }
    return out;
}

// ---- URL parsing ------------------------------------------------------------

ParsedUrl parse_url(const std::string& raw) {
    ParsedUrl u{};
    std::string s = strip_trailing_slashes(trim(raw));
    size_t scheme_end = s.find("://");
    if (scheme_end == std::string::npos) return u;
    u.scheme = to_lower(s.substr(0, scheme_end));
    if (u.scheme == "https") {
        u.is_https = true;
        u.port = 443;
    } else if (u.scheme == "http") {
        u.is_https = false;
        u.port = 80;
    } else {
        return u;
    }
    size_t auth_start = scheme_end + 3;
    size_t path_start = s.find('/', auth_start);
    std::string authority = path_start == std::string::npos
                                ? s.substr(auth_start)
                                : s.substr(auth_start, path_start - auth_start);
    u.base_path = path_start == std::string::npos ? "" : strip_trailing_slashes(s.substr(path_start));
    if (u.base_path == "/") u.base_path.clear();

    if (authority.empty()) return u;
    if (authority.front() == '[') {
        size_t close = authority.find(']');
        if (close == std::string::npos) return u;
        u.host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':') {
            int p = std::atoi(authority.c_str() + close + 2);
            if (p < 1 || p > 65535) return u;
            u.port = static_cast<uint16_t>(p);
        }
    } else {
        size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            u.host = authority.substr(0, colon);
            int p = std::atoi(authority.c_str() + colon + 1);
            if (p < 1 || p > 65535) return u;
            u.port = static_cast<uint16_t>(p);
        } else {
            u.host = authority;
        }
    }
    u.valid = !u.host.empty();
    return u;
}

std::string canonical_origin(const ParsedUrl& u) {
    std::string host = to_lower(u.host);
    if (host.find(':') != std::string::npos && host.front() != '[') host = "[" + host + "]";
    bool def_port = (u.is_https && u.port == 443) || (!u.is_https && u.port == 80);
    return u.scheme + "://" + host + (def_port ? "" : ":" + std::to_string(u.port));
}

// ---- paths & DPAPI token storage --------------------------------------------

std::string appdata_root_for(const ProviderSpec& spec) {
    if (const char* rd = std::getenv("RECOMPLAUNCHER_DATA"); rd && *rd)
        return std::string(rd) + "\\" + spec.appdata_subdir;
    if (const char* ap = std::getenv("APPDATA"); ap && *ap)
        return std::string(ap) + "\\sp2recomp\\" + spec.appdata_subdir;
    return plat::data_root() + "\\" + spec.appdata_subdir;
}

std::string appdata_root() {
    return appdata_root_for(*g_cfg.spec);
}

std::string config_ini_path_for(const ProviderSpec& spec) {
    return appdata_root_for(spec) + "\\config.ini";
}

std::string config_ini_path() {
    return config_ini_path_for(*g_cfg.spec);
}

std::string token_file_path() {
    if (g_cfg.is_default_server) return appdata_root() + "\\tokens_live.dat";
    return appdata_root() + "\\tokens_" + g_cfg.origin_tag + ".dat";
}

std::string bcat_cache_dir() {
    return appdata_root() + "\\bcat\\" + g_cfg.origin_tag;
}

bool save_tokens_dpapi(const TokenState& ts) {
    std::error_code ec;
    fs::create_directories(appdata_root(), ec);
    std::string plain =
        "{\"access_token\":\"" + json_escape(ts.access_token) +
        "\",\"refresh_token\":\"" + json_escape(ts.refresh_token) +
        "\",\"expires_at\":" + std::to_string(ts.expires_at) + "}";

    DATA_BLOB in{};
    in.pbData = reinterpret_cast<BYTE*>(plain.data());
    in.cbData = static_cast<DWORD>(plain.size());
    DATA_BLOB out{};
    if (!CryptProtectData(&in, g_cfg.spec->dpapi_desc, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        log("%s ERROR: CryptProtectData failed (%lu)", tag(), GetLastError());
        return false;
    }
    std::string path = token_file_path();
    std::string tmp = path + ".tmp";
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    bool ok = false;
    if (f) {
        f.write(reinterpret_cast<const char*>(out.pbData), static_cast<std::streamsize>(out.cbData));
        f.close();
        ok = f.good();
    }
    LocalFree(out.pbData);
    if (!ok) {
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(path, ec);
        ec.clear();
        fs::rename(tmp, path, ec);
    }
    return !ec;
}

bool load_tokens_dpapi(TokenState& out_ts) {
    std::ifstream f(token_file_path(), std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> enc((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (enc.empty()) return false;

    DATA_BLOB in{};
    in.pbData = enc.data();
    in.cbData = static_cast<DWORD>(enc.size());
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        log("%s WARN: failed to decrypt stored tokens (%lu); please sign in again",
            tag(), GetLastError());
        return false;
    }
    std::string plain(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);

    TokenState ts{};
    ts.access_token = json_get_string(plain, "access_token");
    ts.refresh_token = json_get_string(plain, "refresh_token");
    ts.expires_at = json_get_int64(plain, "expires_at", 0);
    if (ts.access_token.empty() && ts.refresh_token.empty()) return false;
    out_ts = std::move(ts);
    return true;
}

void clear_tokens_dpapi() {
    std::error_code ec;
    fs::remove(token_file_path(), ec);
    std::lock_guard<std::mutex> lk(g_token_mu);
    g_tokens = {};
}

// ---- config loading ---------------------------------------------------------

void load_config_ini(Config& cfg) {
    std::ifstream f(config_ini_path_for(*cfg.spec));
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';' || line.front() == '[')
            continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = to_lower(trim(line.substr(0, eq)));
        std::string v = trim(line.substr(eq + 1));
        if (v.size() >= 2 &&
            ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\''))) {
            v = v.substr(1, v.size() - 2);
        }
        if (k == "server" && !v.empty()) {
            cfg.server = v;
        } else if (k == "client_id" && !v.empty()) {
            cfg.client_id = v;
        } else if (k == "tls_pins") {
            cfg.manual_pins = split_csv(v);
        } else if (k == "cloud_saves") {
            cfg.cloud_saves = (v == "1" || to_lower(v) == "true");
        }
    }
}

void load_config(const ProviderSpec& spec) {
    Config cfg{};
    cfg.spec = &spec;
    cfg.server = spec.default_server;
    cfg.client_id = spec.default_client_id;
    load_config_ini(cfg);

    if (const char* s = provider_env(spec, "SERVER")) cfg.server = trim(s);
    if (const char* cid = provider_env(spec, "CLIENT_ID")) cfg.client_id = trim(cid);
    if (const char* pins = provider_env(spec, "TLS_PINS")) cfg.manual_pins = split_csv(pins);
    if (const char* so = provider_env(spec, "SIGNOUT"); so && *so == '1') cfg.signout = true;
    if (const char* bc = provider_env(spec, "BCAT")) cfg.bcat = (*bc != '0');
    if (const char* cs = provider_env(spec, "CLOUD_SAVES"); cs && *cs == '1') cfg.cloud_saves = true;

    if (cfg.client_id.empty() && spec.default_client_id[0] != '\0') {
        cfg.client_id = spec.default_client_id;
    }
    cfg.server = strip_trailing_slashes(cfg.server);
    cfg.url = parse_url(cfg.server);
    if (!cfg.url.valid) {
        log("%s ERROR: invalid server URL '%s'", spec.log_tag, cfg.server.c_str());
        g_cfg = cfg;
        return;
    }

    std::string origin = canonical_origin(cfg.url);
    std::string def_origin = canonical_origin(parse_url(spec.default_server));
    cfg.is_default_server = (origin == def_origin);
    if (cfg.is_default_server) {
        cfg.origin_tag = "live";
    } else {
        uint8_t digest[32]{};
        if (sha256(reinterpret_cast<const uint8_t*>(origin.data()), origin.size(), digest)) {
            cfg.origin_tag = hex_encode(digest, 8);
        } else {
            cfg.origin_tag = "custom";
        }
    }
    g_cfg = std::move(cfg);
}

// ---- coded error reporting --------------------------------------------------

void report_http_error(const char* op, const HttpResponse& resp) {
    if (!resp.transport_ok) {
        log("%s ERROR [SERVER_UNREACHABLE] %s: cannot reach %s", tag(), op, g_cfg.server.c_str());
        return;
    }
    std::string msg = json_get_string(resp.body, "error");
    if (msg.empty()) msg = json_get_string(resp.body, "message");
    std::string low = to_lower(msg);
    if (low.find("email") != std::string::npos && low.find("confirm") != std::string::npos) {
        log("%s ERROR [EMAIL_NOT_CONFIRMED] %s (HTTP %d): online play requires a confirmed email (%s)",
            tag(), op, resp.status, msg.c_str());
    } else if (low.find("suspend") != std::string::npos || low.find("banned") != std::string::npos) {
        log("%s ERROR [ACCOUNT_SUSPENDED] %s (HTTP %d): account is suspended (%s)",
            tag(), op, resp.status, msg.c_str());
    } else if (low.find("scope") != std::string::npos || resp.status == 403) {
        log("%s ERROR [MISSING_SCOPE] %s (HTTP %d): sign in again and allow all requested scopes (%s)",
            tag(), op, resp.status, msg.c_str());
    } else if (resp.status == 401 || low.find("expired") != std::string::npos ||
               low.find("revoked") != std::string::npos || low.find("invalid_grant") != std::string::npos) {
        log("%s ERROR [SESSION_EXPIRED] %s (HTTP %d): sign-in expired or revoked; sign in again (%s)",
            tag(), op, resp.status, msg.c_str());
    } else {
        log("%s ERROR [HTTP_%d] %s: %s",
            tag(), resp.status, op, msg.empty() ? "request failed" : msg.c_str());
    }
}

// ---- WinHTTP client ---------------------------------------------------------

HttpResponse http_request(const char* method,
                          const std::string& path_and_query,
                          const std::string& body = {},
                          const std::string& content_type = {},
                          const std::string& bearer_token = {}) {
    HttpResponse resp{};
    if (!g_cfg.url.valid) return resp;

    std::string client_header = g_cfg.spec->use_openpak_api
                                    ? (g_cfg.client_id + "/" + kClientVersion + " (windows)")
                                    : (std::string("sp2recomp-rustendo/") + kClientVersion);
    std::wstring wagent = to_wide(client_header);

    HINTERNET session = WinHttpOpen(wagent.c_str(),
                                    WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        log("%s ERROR: WinHttpOpen failed (%lu)", tag(), GetLastError());
        return resp;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 15000);

    std::wstring whost = to_wide(g_cfg.url.host);
    HINTERNET conn = WinHttpConnect(session, whost.c_str(), g_cfg.url.port, 0);
    if (!conn) {
        log("%s ERROR: WinHttpConnect(%s:%u) failed (%lu)",
            tag(), g_cfg.url.host.c_str(), static_cast<unsigned>(g_cfg.url.port), GetLastError());
        WinHttpCloseHandle(session);
        return resp;
    }

    std::string full_path = g_cfg.url.base_path + path_and_query;
    std::wstring wmethod = to_wide(method);
    std::wstring wpath = to_wide(full_path);
    DWORD flags = g_cfg.url.is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(conn, wmethod.c_str(), wpath.c_str(),
                                       nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) {
        log("%s ERROR: WinHttpOpenRequest(%s %s) failed (%lu)",
            tag(), method, full_path.c_str(), GetLastError());
        WinHttpCloseHandle(conn);
        WinHttpCloseHandle(session);
        return resp;
    }

    std::wstring headers;
    if (g_cfg.spec->use_openpak_api) headers += L"X-OpenPak-Client: " + wagent + L"\r\n";
    if (!content_type.empty()) headers += L"Content-Type: " + to_wide(content_type) + L"\r\n";
    if (!bearer_token.empty()) headers += L"Authorization: Bearer " + to_wide(bearer_token) + L"\r\n";

    BOOL sent = WinHttpSendRequest(
        req,
        headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
        headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0);

    if (!sent) {
        log("%s ERROR: WinHttpSendRequest(%s %s) failed (%lu)",
            tag(), method, full_path.c_str(), GetLastError());
    } else if (!WinHttpReceiveResponse(req, nullptr)) {
        log("%s ERROR: WinHttpReceiveResponse(%s %s) failed (%lu)",
            tag(), method, full_path.c_str(), GetLastError());
    } else {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (WinHttpQueryHeaders(req,
                                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX,
                                &status, &status_size, WINHTTP_NO_HEADER_INDEX)) {
            resp.status = static_cast<int>(status);
            resp.transport_ok = true;
        }
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD got = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
            chunk.resize(got);
            resp.body += chunk;
        }
    }

    WinHttpCloseHandle(req);
    WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return resp;
}

// ---- TLS pins ---------------------------------------------------------------

bool fetch_tls_pins_locked(bool force) {
    if (!g_cfg.url.is_https) {
        if (g_pins.empty() && !g_cfg.manual_pins.empty()) g_pins = g_cfg.manual_pins;
        return !g_pins.empty();
    }
    int64_t now = now_epoch();
    if (!force && g_last_pins_fetch != 0 && (now - g_last_pins_fetch) < kPinsRefreshMinIntervalSec) {
        return !g_pins.empty();
    }
    g_last_pins_fetch = now;
    HttpResponse resp = http_request("GET", g_cfg.spec->tls_pins_path);
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error(g_cfg.spec->tls_pins_path, resp);
        if (g_pins.empty() && !g_cfg.manual_pins.empty()) g_pins = g_cfg.manual_pins;
        return !g_pins.empty();
    }
    std::vector<std::string> parsed = json_get_string_array(resp.body, "pins");
    if (parsed.empty()) parsed = json_get_string_array(resp.body, nullptr);
    if (!parsed.empty()) {
        for (const auto& mp : g_cfg.manual_pins) {
            if (std::find(parsed.begin(), parsed.end(), mp) == parsed.end())
                parsed.push_back(mp);
        }
        g_pins = std::move(parsed);
        log("%s loaded %zu TLS SPKI pin(s)", tag(), g_pins.size());
        return true;
    }
    if (g_pins.empty() && !g_cfg.manual_pins.empty()) g_pins = g_cfg.manual_pins;
    return !g_pins.empty();
}

// ---- Provider endpoint / network discovery ---------------------------------

bool fetch_openpak_endpoints() {
    HttpResponse resp = http_request("GET", "/api/recomp/v1/endpoints");
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error("GET /api/recomp/v1/endpoints", resp);
        return false;
    }
    std::string auth_ep = json_get_string(resp.body, "authorize");
    std::string tok_ep = json_get_string(resp.body, "token");
    std::string rev_ep = json_get_string(resp.body, "revoke");
    if (!auth_ep.empty()) g_oauth_authorize = auth_ep;
    if (!tok_ep.empty()) g_oauth_token = tok_ep;
    if (!rev_ep.empty()) g_oauth_revoke = rev_ep;

    NetworkConfig nc{};
    nc.server_host = json_get_string(resp.body, "server");
    nc.nat_host = json_get_string(resp.body, "nat");
    if (nc.server_host.empty()) {
        log("%s ERROR [INVALID_ENDPOINTS] missing switch.server", tag());
        return false;
    }
    if (nc.nat_host.empty()) nc.nat_host = nc.server_host;
    g_net_cfg = std::move(nc);
    log("%s endpoints: server=%s nat=%s oauth_auth=%s oauth_token=%s oauth_revoke=%s",
        tag(), g_net_cfg.server_host.c_str(), g_net_cfg.nat_host.c_str(),
        g_oauth_authorize.c_str(), g_oauth_token.c_str(), g_oauth_revoke.c_str());
    return true;
}

bool fetch_rustendo_network_config() {
    HttpResponse resp = http_request("GET", "/api/developers/network-config?game=sp2");
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error("GET /api/developers/network-config", resp);
        return false;
    }
    NetworkConfig nc{};
    nc.server_host = json_get_string(resp.body, "server_host");
    nc.nat_host = json_get_string(resp.body, "nat_host");
    nc.ca_pem = json_get_string(resp.body, "ca_pem");
    if (nc.server_host.empty()) {
        log("%s ERROR [INVALID_NETWORK_CONFIG] missing server_host", tag());
        return false;
    }
    if (nc.nat_host.empty()) nc.nat_host = nc.server_host;
    g_net_cfg = std::move(nc);
    log("%s network-config: server_host=%s nat_host=%s",
        tag(), g_net_cfg.server_host.c_str(), g_net_cfg.nat_host.c_str());
    return true;
}

// ---- OAuth 2.0 + PKCE browser sign-in & revoke -----------------------------

std::string query_param(const std::string& target, const char* name) {
    size_t q = target.find('?');
    if (q == std::string::npos) return {};
    std::string qs = target.substr(q + 1);
    std::string prefix = std::string(name) + "=";
    size_t pos = 0;
    while (pos <= qs.size()) {
        size_t amp = qs.find('&', pos);
        std::string pair = qs.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        if (pair.rfind(prefix, 0) == 0) return url_decode(pair.substr(prefix.size()));
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return {};
}

bool oauth_exchange_code(const std::string& code,
                         const std::string& verifier,
                         const std::string& redirect_uri) {
    std::string form =
        "grant_type=authorization_code"
        "&code=" + url_encode(code) +
        "&code_verifier=" + url_encode(verifier) +
        "&redirect_uri=" + url_encode(redirect_uri) +
        "&client_id=" + url_encode(g_cfg.client_id);
    HttpResponse resp = http_request("POST", g_oauth_token, form, "application/x-www-form-urlencoded");
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error("POST oauth/token", resp);
        return false;
    }
    TokenState ts{};
    ts.access_token = json_get_string(resp.body, "access_token");
    ts.refresh_token = json_get_string(resp.body, "refresh_token");
    int64_t expires_in = json_get_int64(resp.body, "expires_in", 3600);
    ts.expires_at = now_epoch() + expires_in;
    if (ts.access_token.empty()) {
        log("%s ERROR [OAUTH_INVALID_RESPONSE] missing access_token", tag());
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(g_token_mu);
        g_tokens = ts;
    }
    save_tokens_dpapi(ts);
    log("%s signed in successfully (expires_in=%llds)", tag(), static_cast<long long>(expires_in));
    return true;
}

void oauth_revoke_stored() {
    if (!g_cfg.spec->use_openpak_api) return;
    TokenState loaded{};
    if (!load_tokens_dpapi(loaded)) return;
    std::string tok = !loaded.refresh_token.empty() ? loaded.refresh_token : loaded.access_token;
    if (tok.empty()) return;
    std::string form = "token=" + url_encode(tok);
    HttpResponse resp = http_request("POST", g_oauth_revoke, form, "application/x-www-form-urlencoded");
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error("POST oauth/revoke", resp);
    } else {
        log("%s revoked stored token", tag());
    }
}

bool run_oauth_signin() {
    if (g_cfg.client_id.empty()) {
        log("%s ERROR [MISSING_CLIENT_ID] set %sCLIENT_ID or client_id in %s",
            tag(), g_cfg.spec->env_prefix, config_ini_path().c_str());
        return false;
    }

    std::string verifier = random_url_safe(64);
    std::string state = random_url_safe(32);
    uint8_t digest[32]{};
    if (verifier.empty() || state.empty() ||
        !sha256(reinterpret_cast<const uint8_t*>(verifier.data()), verifier.size(), digest)) {
        log("%s ERROR: PKCE generation failed", tag());
        return false;
    }
    std::string challenge = base64_encode(digest, sizeof(digest), true, false);

    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(ls, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(ls, 4) == SOCKET_ERROR) {
        closesocket(ls);
        return false;
    }
    int addr_len = sizeof(addr);
    if (getsockname(ls, reinterpret_cast<sockaddr*>(&addr), &addr_len) == SOCKET_ERROR) {
        closesocket(ls);
        return false;
    }
    uint16_t port = ntohs(addr.sin_port);
    std::string redirect_uri = "http://127.0.0.1:" + std::to_string(port) + "/callback";
    std::string auth_url =
        g_cfg.server + g_oauth_authorize +
        "?client_id=" + url_encode(g_cfg.client_id) +
        "&response_type=code"
        "&redirect_uri=" + url_encode(redirect_uri) +
        "&scope=" + url_encode(g_cfg.spec->oauth_scope) +
        "&state=" + url_encode(state) +
        "&code_challenge=" + url_encode(challenge) +
        "&code_challenge_method=S256";

    log("%s opening browser for %s sign-in (client_id=%s, redirect=%s)",
        tag(), g_cfg.spec->display_name, g_cfg.client_id.c_str(), redirect_uri.c_str());
    std::wstring wurl = to_wide(auth_url);
    HINSTANCE sh_ret = ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(sh_ret) <= 32) {
        log("%s WARN: ShellExecuteW failed (code %lld)",
            tag(), static_cast<long long>(reinterpret_cast<intptr_t>(sh_ret)));
    }
    log("%s waiting up to %ds for browser sign-in callback...", tag(), kOAuthTimeoutSec);

    std::string code;
    bool got_callback = false;
    int64_t deadline = now_epoch() + kOAuthTimeoutSec;
    while (!got_callback && !g_stopping.load() && now_epoch() < deadline) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(ls, &rfds);
        timeval tv{1, 0};
        int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready <= 0) continue;

        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        char buf[4096]{};
        int n = recv(cs, buf, sizeof(buf) - 1, 0);
        if (n > 0) {
            std::string req(buf, static_cast<size_t>(n));
            size_t sp1 = req.find(' ');
            size_t sp2 = (sp1 != std::string::npos) ? req.find(' ', sp1 + 1) : std::string::npos;
            std::string target = (sp1 != std::string::npos && sp2 != std::string::npos)
                                     ? req.substr(sp1 + 1, sp2 - sp1 - 1)
                                     : std::string();
            if (target.rfind("/callback", 0) == 0) {
                std::string got_state = query_param(target, "state");
                std::string got_code = query_param(target, "code");
                std::string got_err = query_param(target, "error");
                if (!got_err.empty()) {
                    std::string resp =
                        std::string("HTTP/1.1 400 Bad Request\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
                                    "<html><body><h3>") +
                        g_cfg.spec->display_name +
                        " sign-in failed. You can close this tab.</h3></body></html>";
                    send(cs, resp.data(), static_cast<int>(resp.size()), 0);
                    log("%s ERROR [OAUTH_DENIED] %s", tag(), got_err.c_str());
                    closesocket(cs);
                    break;
                }
                if (got_state != state || got_code.empty()) {
                    const char resp[] =
                        "HTTP/1.1 400 Bad Request\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
                        "<html><body><h3>Invalid state. You can close this tab.</h3></body></html>";
                    send(cs, resp, static_cast<int>(sizeof(resp) - 1), 0);
                    log("%s ERROR [OAUTH_STATE_MISMATCH]", tag());
                    closesocket(cs);
                    continue;
                }
                std::string resp =
                    std::string("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
                                "<html><body><h3>Signed in to ") +
                    g_cfg.spec->display_name +
                    ". You can close this tab.</h3></body></html>";
                send(cs, resp.data(), static_cast<int>(resp.size()), 0);
                code = got_code;
                got_callback = true;
            } else {
                const char resp[] = "HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n";
                send(cs, resp, static_cast<int>(sizeof(resp) - 1), 0);
            }
        }
        closesocket(cs);
    }
    closesocket(ls);

    if (!got_callback) {
        log("%s ERROR [OAUTH_TIMEOUT] browser sign-in did not complete", tag());
        return false;
    }
    return oauth_exchange_code(code, verifier, redirect_uri);
}

// ---- serialized token refresh ----------------------------------------------

std::string ensure_access_token(bool force_refresh = false) {
    std::lock_guard<std::mutex> lk(g_token_mu);
    if (g_tokens.access_token.empty() && g_tokens.refresh_token.empty()) return {};
    int64_t now = now_epoch();
    if (!force_refresh && !g_tokens.access_token.empty() &&
        now < (g_tokens.expires_at - kRefreshLeadSec)) {
        return g_tokens.access_token;
    }
    if (g_tokens.refresh_token.empty()) return g_tokens.access_token;

    std::string form =
        "grant_type=refresh_token"
        "&refresh_token=" + url_encode(g_tokens.refresh_token) +
        "&client_id=" + url_encode(g_cfg.client_id);
    HttpResponse resp = http_request("POST", g_oauth_token, form, "application/x-www-form-urlencoded");
    if (!resp.transport_ok) {
        report_http_error("POST oauth/token (refresh)", resp);
        return (now < g_tokens.expires_at) ? g_tokens.access_token : std::string();
    }
    if (resp.status == 400 || resp.status == 401) {
        report_http_error("POST oauth/token (refresh)", resp);
        g_tokens = {};
        std::error_code ec;
        fs::remove(token_file_path(), ec);
        return {};
    }
    if (resp.status < 200 || resp.status >= 300) {
        report_http_error("POST oauth/token (refresh)", resp);
        return (now < g_tokens.expires_at) ? g_tokens.access_token : std::string();
    }
    std::string new_access = json_get_string(resp.body, "access_token");
    std::string new_refresh = json_get_string(resp.body, "refresh_token");
    int64_t expires_in = json_get_int64(resp.body, "expires_in", 3600);
    if (!new_access.empty()) g_tokens.access_token = new_access;
    if (!new_refresh.empty()) g_tokens.refresh_token = new_refresh;
    g_tokens.expires_at = now_epoch() + expires_in;
    save_tokens_dpapi(g_tokens);
    log("%s token refreshed (expires_in=%llds)", tag(), static_cast<long long>(expires_in));
    return g_tokens.access_token;
}

// ---- API helpers ------------------------------------------------------------

void fetch_status() {
    HttpResponse resp = http_request("GET", g_cfg.spec->status_path);
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error(g_cfg.spec->status_path, resp);
        return;
    }
    log("%s status: %s", tag(), resp.body.substr(0, 240).c_str());
}

void fetch_me() {
    if (!g_cfg.spec->use_openpak_api) return;
    std::string token = ensure_access_token(false);
    if (token.empty()) return;
    HttpResponse resp = http_request("GET", "/api/recomp/v1/me", {}, {}, token);
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error("GET /api/recomp/v1/me", resp);
        return;
    }
    std::string handle = json_get_string(resp.body, "handle");
    std::string display_name = json_get_string(resp.body, "display_name");
    std::string nick = !display_name.empty() ? display_name : handle;
    if (!nick.empty()) {
        std::lock_guard<std::mutex> lk(g_id_mu);
        g_id_token.nickname = nick;
    }
    log("%s me: handle=%s display_name=%s",
        tag(),
        handle.empty() ? "?" : handle.c_str(),
        display_name.empty() ? "?" : display_name.c_str());
}

void post_presence(int status) {
    std::string token = ensure_access_token(false);
    if (token.empty()) return;
    std::string body;
    if (g_cfg.spec->use_openpak_api) {
        const char* state = (status == 0) ? "offline" : (status == 2 ? "online_play" : "online");
        body = "{\"namespace\":\"switch\",\"title_id\":\"" + std::string(kAppIdLower) +
               "\",\"state\":\"" + state + "\",\"os\":\"windows\",\"app_detail\":\"\"}";
    } else {
        body = "{\"status\":" + std::to_string(status) +
               ",\"app_id\":\"" + std::string(kAppIdUpper) + "\"}";
    }
    HttpResponse resp = http_request("POST", g_cfg.spec->presence_path, body, "application/json", token);
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error(g_cfg.spec->presence_path, resp);
    }
}

bool valid_bcat_segment(const std::string& name, bool file) {
    if (name.empty() || name.size() >= 32 || name.back() == '.') return false;
    for (unsigned char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == (file ? '.' : '-'))) {
            return false;
        }
    }
    return true;
}

std::string sha256_file_hex(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    uint8_t digest[32]{};
    if (!sha256(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), digest)) return {};
    return hex_encode(digest, sizeof(digest));
}

bool write_file_atomic(const fs::path& dst, const std::string& data) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    fs::path tmp = dst;
    tmp += ".tmp";
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
    f.close();
    if (!f.good()) {
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, dst, ec);
    if (ec) {
        fs::remove(dst, ec);
        ec.clear();
        fs::rename(tmp, dst, ec);
    }
    return !ec;
}

void activate_bcat_root(const std::string& data_dir) {
    std::error_code ec;
    if (!fs::is_directory(data_dir, ec)) return;
    if (const char* cur = std::getenv("NX_BCAT_ROOT"); cur && *cur) return;
    _putenv_s("NX_BCAT_ROOT", data_dir.c_str());
    log("%s bcat: active NX_BCAT_ROOT=%s", tag(), data_dir.c_str());
}

void sync_bcat() {
    if (!g_cfg.bcat) return;
    std::string token = ensure_access_token(false);
    HttpResponse resp = http_request("GET", g_cfg.spec->bcat_path, {}, {}, token);
    std::string dir = bcat_cache_dir();
    std::string data_dir = dir + "\\data";
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        if (resp.status != 404) report_http_error(g_cfg.spec->bcat_path, resp);
        if (fs::exists(dir + "\\manifest.json")) {
            log("%s bcat: keeping cached manifest at %s", tag(), dir.c_str());
            activate_bcat_root(data_dir);
        }
        return;
    }

    size_t downloaded = 0, cached = 0, failed = 0;
    size_t files_pos = json_find_value(resp.body, "files");
    if (files_pos != std::string::npos && files_pos < resp.body.size() && resp.body[files_pos] == '[') {
        size_t pos = files_pos + 1;
        bool in_str = false;
        while (pos < resp.body.size()) {
            while (pos < resp.body.size() && resp.body[pos] != '{' && resp.body[pos] != ']') ++pos;
            if (pos >= resp.body.size() || resp.body[pos] == ']') break;
            size_t obj_start = pos++;
            int depth = 1;
            in_str = false;
            while (pos < resp.body.size() && depth > 0) {
                char c = resp.body[pos++];
                if (in_str) {
                    if (c == '\\' && pos < resp.body.size()) ++pos;
                    else if (c == '"') in_str = false;
                } else {
                    if (c == '"') in_str = true;
                    else if (c == '{') ++depth;
                    else if (c == '}') --depth;
                }
            }
            if (depth != 0) break;
            std::string obj = resp.body.substr(obj_start, pos - obj_start);
            std::string rel = json_get_string(obj, "path");
            std::string url = json_get_string(obj, "url");
            std::string want_sha = to_lower(json_get_string(obj, "sha256"));
            int64_t want_size = json_get_int64(obj, "size", -1);

            size_t slash = rel.find('/');
            if (slash == std::string::npos || rel.find('/', slash + 1) != std::string::npos) continue;
            std::string subdir = rel.substr(0, slash);
            std::string fname = rel.substr(slash + 1);
            if (!valid_bcat_segment(subdir, false) || !valid_bcat_segment(fname, true)) continue;

            if (url.rfind(g_cfg.server, 0) == 0) url = url.substr(g_cfg.server.size());
            if (url.empty() || url.front() != '/') continue;

            fs::path dst = fs::path(data_dir) / subdir / fname;
            std::error_code ec;
            bool up_to_date = false;
            if (fs::is_regular_file(dst, ec) && !ec) {
                uint64_t sz = fs::file_size(dst, ec);
                if (!ec && (want_size < 0 || static_cast<int64_t>(sz) == want_size)) {
                    if (want_sha.empty() || sha256_file_hex(dst) == want_sha) up_to_date = true;
                }
            }
            if (up_to_date) {
                ++cached;
                continue;
            }

            HttpResponse fresp = http_request("GET", url, {}, {}, token);
            if (!fresp.transport_ok || fresp.status < 200 || fresp.status >= 300) {
                report_http_error(rel.c_str(), fresp);
                ++failed;
                continue;
            }
            if (!want_sha.empty()) {
                uint8_t digest[32]{};
                if (!sha256(reinterpret_cast<const uint8_t*>(fresp.body.data()), fresp.body.size(), digest) ||
                    hex_encode(digest, sizeof(digest)) != want_sha) {
                    log("%s WARN: bcat sha256 mismatch for %s", tag(), rel.c_str());
                    ++failed;
                    continue;
                }
            }
            if (write_file_atomic(dst, fresp.body)) {
                ++downloaded;
            } else {
                log("%s WARN: bcat failed writing %s", tag(), dst.string().c_str());
                ++failed;
            }
        }
    }

    fs::path manifest_dst = fs::path(dir) / "manifest.json";
    if (write_file_atomic(manifest_dst, resp.body)) {
        log("%s bcat: cached %zu bytes (%zu downloaded, %zu cached, %zu failed)",
            tag(), resp.body.size(), downloaded, cached, failed);
    }
    if (downloaded + cached > 0) {
        activate_bcat_root(data_dir);
    }
}

int64_t file_mtime_epoch(const fs::path& p) {
    std::error_code ec;
    auto ft = fs::last_write_time(p, ec);
    if (ec) return 0;
    auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(sctp);
}

void sync_cloud_saves() {
    if (g_cfg.spec->use_openpak_api || !g_cfg.cloud_saves) return;
    std::string token = ensure_access_token(false);
    if (token.empty()) return;

    HttpResponse list_resp = http_request("GET", "/api/saves", {}, {}, token);
    if (!list_resp.transport_ok || list_resp.status < 200 || list_resp.status >= 300) {
        report_http_error("GET /api/saves", list_resp);
        return;
    }

    fs::path local_save = fs::path(plat::data_root()) / "saves" / "save.dat";
    if (!fs::exists(local_save)) local_save = fs::path(plat::data_root()) / "save" / "save.dat";
    int64_t local_mtime = fs::exists(local_save) ? file_mtime_epoch(local_save) : 0;
    int64_t remote_mtime = json_get_int64(list_resp.body, "modified", 0);

    if (local_mtime > 0 && local_mtime > remote_mtime) {
        std::ifstream f(local_save, std::ios::binary);
        if (!f) return;
        std::string payload((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        HttpResponse put_resp = http_request("PUT", std::string("/api/saves/") + kAppIdUpper,
                                             payload, "application/octet-stream", token);
        if (!put_resp.transport_ok || put_resp.status < 200 || put_resp.status >= 300) {
            report_http_error("PUT /api/saves", put_resp);
        } else {
            log("%s cloud-saves: uploaded %zu bytes", tag(), payload.size());
        }
    } else if (remote_mtime > local_mtime) {
        log("%s cloud-saves: remote save is newer (remote=%lld local=%lld)",
            tag(), static_cast<long long>(remote_mtime), static_cast<long long>(local_mtime));
    } else {
        log("%s cloud-saves: up to date", tag());
    }
}

void background_loop() {
    const int interval_sec = g_cfg.spec ? g_cfg.spec->presence_interval_sec : 60;
    while (!g_stopping.load()) {
        std::unique_lock<std::mutex> lk(g_bg_mu);
        g_bg_cv.wait_for(lk, std::chrono::seconds(interval_sec),
                         [] { return g_stopping.load(); });
        if (g_stopping.load()) break;
        lk.unlock();

        ensure_access_token(false);
        post_presence(g_online_play.load() ? 2 : 1);
    }
}

}  // namespace

bool enabled() { return g_active.load(); }

void set_online_play(bool active) {
    bool prev = g_online_play.exchange(active);
    if (g_active.load() && prev != active) {
        post_presence(active ? 2 : 1);
    }
}

std::string get_id_token() {
    if (!g_active.load()) return {};
    {
        std::lock_guard<std::mutex> lk(g_id_mu);
        if (!g_id_token.id_token.empty() && now_epoch() < (g_id_token.expires_at - kIdTokenLeadSec)) {
            return g_id_token.id_token;
        }
    }
    std::string access = ensure_access_token(false);
    if (access.empty()) return {};

    auto request_id_token = [&](const std::string& bearer) -> HttpResponse {
        if (g_cfg.spec->use_openpak_api) {
            std::string body = "{\"title_id\":\"" + std::string(kAppIdLower) + "\",\"os\":\"windows\"}";
            return http_request("POST", "/api/recomp/v1/switch/id-token", body,
                                "application/json", bearer);
        }
        return http_request("GET", "/api/game/id-token", {}, {}, bearer);
    };

    HttpResponse resp = request_id_token(access);
    if (resp.status == 401) {
        access = ensure_access_token(true);
        if (!access.empty()) resp = request_id_token(access);
    }
    if (!resp.transport_ok || resp.status < 200 || resp.status >= 300) {
        report_http_error(g_cfg.spec->use_openpak_api ? "POST /api/recomp/v1/switch/id-token"
                                                      : "GET /api/game/id-token",
                          resp);
        std::lock_guard<std::mutex> lk(g_id_mu);
        return g_id_token.id_token;
    }
    std::string tok = json_get_string(resp.body, "id_token");
    std::string nick = json_get_string(resp.body, "nickname");
    int64_t expires_in = json_get_int64(resp.body, "expires_in", 3600);
    if (tok.empty()) return {};
    std::lock_guard<std::mutex> lk(g_id_mu);
    g_id_token.id_token = tok;
    if (!nick.empty()) g_id_token.nickname = nick;
    g_id_token.expires_at = now_epoch() + expires_in;
    return g_id_token.id_token;
}

std::string get_nickname() {
    std::lock_guard<std::mutex> lk(g_id_mu);
    return g_id_token.nickname;
}

NetworkConfig get_network_config() {
    return g_net_cfg;
}

bool verify_spki_pin(const uint8_t* spki_der, size_t len) {
    if (!spki_der || len == 0) return false;
    uint8_t digest[32]{};
    if (!sha256(spki_der, len, digest)) return false;
    std::string b64 = base64_encode(digest, sizeof(digest), false, true);

    std::lock_guard<std::mutex> lk(g_pins_mu);
    if (g_pins.empty()) fetch_tls_pins_locked(true);
    if (std::find(g_pins.begin(), g_pins.end(), b64) != g_pins.end()) return true;

    if (fetch_tls_pins_locked(false)) {
        if (std::find(g_pins.begin(), g_pins.end(), b64) != g_pins.end()) return true;
    }
    return false;
}

void install() {
    const ProviderSpec* spec = select_provider_from_env();
    if (!spec) return;

    if (const char* lan_peer = std::getenv("NX_LAN_PEER"); lan_peer && *lan_peer) {
        log("%s deferring because NX_LAN_PEER is set", spec->log_tag);
        return;
    }
    if (const char* local_nex = std::getenv("NX_LOCAL_NEX_SERVER"); local_nex && *local_nex) {
        log("%s deferring because NX_LOCAL_NEX_SERVER is set", spec->log_tag);
        return;
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        log("%s ERROR: WSAStartup failed", spec->log_tag);
        return;
    }

    g_oauth_authorize = "/oauth/authorize";
    g_oauth_token = "/oauth/token";
    g_oauth_revoke = "/oauth/revoke";
    g_net_cfg = {};

    load_config(*spec);
    if (!g_cfg.url.valid) return;

    if (g_cfg.signout) {
        if (spec->use_openpak_api) fetch_openpak_endpoints();
        oauth_revoke_stored();
        clear_tokens_dpapi();
        log("%s signed out and cleared token store for %s", tag(), g_cfg.server.c_str());
        return;
    }

    if (!g_cfg.url.is_https && g_cfg.manual_pins.empty()) {
        log("%s WARN: custom http:// server has no %sTLS_PINS set; TLS pin verification will fail",
            tag(), spec->env_prefix);
    }

    log("%s enabling %s online provider -> %s (client_id=%s store=%s)",
        tag(), spec->display_name, g_cfg.server.c_str(),
        g_cfg.client_id.empty() ? "<unset>" : g_cfg.client_id.c_str(),
        g_cfg.is_default_server ? "live" : g_cfg.origin_tag.c_str());

    fetch_status();

    if (spec->use_openpak_api) {
        if (!fetch_openpak_endpoints()) {
            log("%s WARN: endpoints discovery unavailable (using default OAuth paths; game server routing disabled)",
                tag());
        }
    }

    {
        std::lock_guard<std::mutex> lk(g_pins_mu);
        if (!g_cfg.manual_pins.empty()) g_pins = g_cfg.manual_pins;
        fetch_tls_pins_locked(true);
    }

    TokenState loaded{};
    if (load_tokens_dpapi(loaded)) {
        std::lock_guard<std::mutex> lk(g_token_mu);
        g_tokens = std::move(loaded);
    }

    if (ensure_access_token(false).empty()) {
        if (!run_oauth_signin()) {
            log("%s ERROR: unable to sign in; online mode disabled", tag());
            return;
        }
    }

    if (!spec->use_openpak_api) {
        if (!fetch_rustendo_network_config()) {
            log("%s WARN: network-config unavailable for sp2 (game server routing disabled); continuing with account/presence services",
                tag());
        }
    }

    g_stopping.store(false);
    g_active.store(true);

    fetch_me();
    get_id_token();
    sync_bcat();
    sync_cloud_saves();
    post_presence(1);

    if (!g_net_cfg.server_host.empty()) {
        nx::local_nex::install_online(g_net_cfg.server_host, g_net_cfg.nat_host);
    }

    g_bg_thread = std::thread(background_loop);
}

void stop() {
    if (!g_active.exchange(false)) return;
    g_stopping.store(true);
    g_bg_cv.notify_all();
    if (g_bg_thread.joinable()) g_bg_thread.join();
    post_presence(0);
    log("%s stopped", tag());
}

}  // namespace nx::online
#endif
