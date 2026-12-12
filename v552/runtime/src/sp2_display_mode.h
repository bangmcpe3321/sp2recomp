// Use the game's coherent operation/performance/display profile together.
#pragma once
#include <cstdlib>
#include <cstring>
#include <utility>
namespace nx::sp2 {
inline bool handheld_setting(const char* value){return value&&!std::strcmp(value,"1");}
inline bool handheld_display_mode(){static const bool handheld=handheld_setting(std::getenv("NX_HANDHELD"));return handheld;}
inline std::pair<unsigned,unsigned> native_display_size(bool handheld){return handheld?std::pair<unsigned,unsigned>{1280,720}:std::pair<unsigned,unsigned>{1920,1080};}
}
