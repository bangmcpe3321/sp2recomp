#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace nx::rustendo {

#ifdef _WIN32

struct NetworkConfig {
    std::string server_host;
    std::string nat_host;
    std::string ca_pem;
};

// Opt-in online provider layer (OpenPak / Rustendo) selected via
// NX_ONLINE_PROVIDER=openpak|rustendo|offline (or legacy NX_OPENPAK=1 / NX_RUSTENDO=1).
// No-op when unset/offline, and cleanly defers if NX_LAN_PEER or NX_LOCAL_NEX_SERVER is set.
void install();
void stop();
bool enabled();

// Called by game/runtime when entering or leaving active online play.
void set_online_play(bool active);

// Live BAAS/NEX id token from the active online provider (auto-refreshed).
std::string get_id_token();
std::string get_nickname();

// Server endpoints returned by provider discovery (OpenPak /api/recomp/v1/endpoints
// or Rustendo /api/developers/network-config?game=sp2).
NetworkConfig get_network_config();

// Pin check for game server TLS SPKI DER (SHA-256 -> base64).
// Triggers at most one rate-limited tls-pins refresh (>= 60s) on miss.
bool verify_spki_pin(const uint8_t* spki_der, size_t len);

#else

struct NetworkConfig {
    std::string server_host;
    std::string nat_host;
    std::string ca_pem;
};

inline void install() {}
inline void stop() {}
inline bool enabled() { return false; }
inline void set_online_play(bool) {}
inline std::string get_id_token() { return {}; }
inline std::string get_nickname() { return {}; }
inline NetworkConfig get_network_config() { return {}; }
inline bool verify_spki_pin(const uint8_t*, size_t) { return false; }

#endif

}  // namespace nx::rustendo
