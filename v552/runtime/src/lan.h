#pragma once

namespace nx::lan {
// Called once before symbol relocation. Unconfigured games keep the offline HLE.
#ifdef _WIN32
void install(const char* peer);
void install_silent_input();
#else
inline void install(const char*) {}
#endif
}
