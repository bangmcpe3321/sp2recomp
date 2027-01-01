#pragma once
#include <cstdlib>
#include <filesystem>
#include <string>
#include "platform.h"

namespace nx { const std::string& romfs_mods_identity(); }

namespace nx::plat {
inline std::filesystem::path mods_root() {
    const char* mods = std::getenv("NX_MODS_ROOT");
    const char* data = std::getenv("RECOMPLAUNCHER_DATA");
    return std::filesystem::u8path(mods && *mods ? std::string(mods) :
        (data && *data ? std::string(data) : data_root()) + "/mods");
}
// One portable-data setting. No migrations or writes happen merely by reading it.
inline std::string cache_root() {
    const char* data = std::getenv("RECOMPLAUNCHER_DATA");
    return data && *data ? std::string(data) + "/cache" : data_root();
}
// [FAST6] Share Vulkan pipeline cache & known-pipelines recipes across non-shader mods
// (e.g. Vietnamese text/fonts, KBM/Xbox/PS button prompts). Pipeline keys and VkPipelineCache
// already key by exact shader SPIR-V hashes, so sharing is safe and prevents wiping caches
// when switching language or prompts. Set NX_MOD_ISOLATED_CACHE=1 to restore per-mod isolation.
inline std::string graphics_cache_root() {
    static const bool isolated = [] {
        const char* e = std::getenv("NX_MOD_ISOLATED_CACHE");
        return e && e[0] == '1';
    }();
    if (!isolated) return cache_root();
    const auto& identity = nx::romfs_mods_identity();
    if (identity.empty()) return cache_root();
    static const std::string root = [] {
        const auto path = cache_root() + "/mods/" + nx::romfs_mods_identity();
        std::filesystem::create_directories(std::filesystem::u8path(path));
        return path;
    }();
    return root;
}
inline std::string save_root() {
    const char* data = std::getenv("RECOMPLAUNCHER_DATA");
    return data && *data ? std::string(data) + "/saves" : data_root() + "/user/save";
}
inline std::filesystem::path shader_tools_root() {
    const char* tools = std::getenv("NX_SHADER_COMPILER_ROOT");
    return std::filesystem::u8path(tools && *tools ? std::string(tools) : data_root() + "/shader-compiler");
}
}
