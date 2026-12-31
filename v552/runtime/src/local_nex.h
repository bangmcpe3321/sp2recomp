#pragma once

#include <string>

namespace nx::local_nex {
// Opt-in loopback-only NEX/PRUDPLite/WebSocket runtime override.
// Activated strictly when NX_LOCAL_NEX_SERVER is set (e.g. "127.0.0.1:60000").
#ifdef _WIN32
void install(const char* env_value);
void install_rustendo(const std::string& server_host, const std::string& nat_host);
bool enabled();
#else
inline void install(const char*) {}
inline void install_rustendo(const std::string&, const std::string&) {}
inline bool enabled() { return false; }
#endif
}  // namespace nx::local_nex
