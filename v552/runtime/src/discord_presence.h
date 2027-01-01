#pragma once
namespace nx::discord_presence {
#ifdef _WIN32
void start();
void presented();
void stop();
#else
inline void start() {}
inline void presented() {}
inline void stop() {}
#endif
}
