// A VkPipelineCache kept on disk (<data root>/pipelines_<vendor>_<device>.bin), and the cost of what the replay
// creates on the fly. Pipelines are compiled the first time a draw needs them, inside the replay: the course's
// stutters when new objects come in (16-42 ms replays on the RTX 3050). The driver checks the cache header itself
// (vendor, device, driver build). Incompatible files are rejected before creation.
// Saved on normal shutdown after pipeline-cache requests, including same-size updates.
// NX_PIPELINE_CACHE=0: no cache (bisecting, or to measure first-run stutter).
#include <cstdio>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

#include "nvn_stats.h"
#include "pipeline_preparation.h"
#include "nvn_vk.h"
#include "platform.h"
#include "recomp_paths.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

struct DiskPipelineCache {
    VkPipelineCache handle = VK_NULL_HANDLE;
    bool tried = false, loaded = false;
    uint64_t revision = 0, saved = 0;
    std::string path;
};
DiskPipelineCache g_shared;
std::array<DiskPipelineCache, 4> g_libraries;
// ponytail: serialized-size limits, not driver allocation limits. Keep the
// existing runtime memory guard; larger caches need a measured budget first.
constexpr size_t shared_cache_limit = 512ull << 20, library_cache_limit = 256ull << 20;
uint64_t g_pipelines = 0, g_pipeline_ns = 0, g_astc = 0, g_astc_ns = 0;
uint64_t g_total_pipelines = 0, g_total_pipeline_ns = 0;

}  // namespace

static bool compatible_pipeline_cache(const std::vector<uint8_t>& data, const VkPhysicalDeviceProperties& properties) {
    if (data.size() < sizeof(VkPipelineCacheHeaderVersionOne)) return false;
    VkPipelineCacheHeaderVersionOne header{};
    std::memcpy(&header, data.data(), sizeof header);
    return header.headerSize >= sizeof header && header.headerSize <= data.size() &&
           header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           header.vendorID == properties.vendorID && header.deviceID == properties.deviceID &&
           std::memcmp(header.pipelineCacheUUID, properties.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

static VkPipelineCache request_cache(DiskPipelineCache& cache, const char* suffix, size_t limit) {
    // Both graphics and compute creation request this cache immediately before the
    // driver can change it. A serialized cache can change without changing length.
    ++cache.revision;
    if (cache.tried) return cache.handle;
    cache.tried = true;
    if (const char* e = std::getenv("NX_PIPELINE_CACHE"); e && e[0] == '0') return VK_NULL_HANDLE;
    VkPhysicalDeviceProperties p{};
    p_vkGetPhysicalDeviceProperties(vk_physical(), &p);
    char name[64];
    std::snprintf(name, sizeof name, "/pipelines_%04x_%04x%s.bin", p.vendorID, p.deviceID, suffix);
    cache.path = plat::graphics_cache_root() + name;
    auto read_cache_file = [&](const std::string& file_path, std::vector<uint8_t>& out) -> bool {
        out.clear();
        FILE* f = plat::fopen_utf8(file_path, "rb");
        if (!f) return false;
        plat::fseek64(f, 0, SEEK_END);
        int64_t n = plat::ftell64(f);
        plat::fseek64(f, 0, SEEK_SET);
        bool ok = false;
        if (n > 0 && uint64_t(n) <= limit) {
            out.resize(size_t(n));
            if (std::fread(out.data(), 1, out.size(), f) == out.size()) ok = true;
            else out.clear();
        } else if (n > 0) {
            log("nvn/vk: pipeline cache %s exceeds serialized-size limit; starting empty", file_path.c_str());
        }
        std::fclose(f);
        return ok;
    };
    std::vector<uint8_t> data;
    read_cache_file(cache.path, data);
    if (!data.empty() && !compatible_pipeline_cache(data, p)) {
        log("nvn/vk: pipeline cache %s is incompatible with this device/driver; starting empty", cache.path.c_str());
        data.clear();
    }
    // [FAST6] If a legacy mod cache is larger than the shared root cache, inherit it once.
    if (plat::graphics_cache_root() == plat::cache_root()) {
        std::error_code ec;
        const auto mods_dir = std::filesystem::u8path(plat::cache_root() + "/mods");
        if (std::filesystem::is_directory(mods_dir, ec)) {
            std::filesystem::path best_path;
            uint64_t best_size = data.size();
            for (const auto& entry : std::filesystem::directory_iterator(mods_dir, ec)) {
                if (!entry.is_directory(ec)) continue;
                const auto cand = entry.path() / (std::string(name).substr(1));
                const auto sz = std::filesystem::file_size(cand, ec);
                if (!ec && sz > best_size && sz <= limit) {
                    best_size = sz;
                    best_path = cand;
                }
                ec.clear();
            }
            if (!best_path.empty()) {
                std::vector<uint8_t> migrated;
                const auto u8 = best_path.generic_u8string();
                const std::string mig_str(u8.begin(), u8.end());
                if (read_cache_file(mig_str, migrated) && compatible_pipeline_cache(migrated, p)) {
                    data = std::move(migrated);
                    log("nvn/vk: migrated %zu bytes from legacy mod pipeline cache %s", data.size(), mig_str.c_str());
                }
            }
        }
    }
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = data.size();
    ci.pInitialData = data.empty() ? nullptr : data.data();
    auto result = p_vkCreatePipelineCache(vk_device(), &ci, nullptr, &cache.handle);
    if (result != VK_SUCCESS) {
        log("nvn/vk: pipeline cache %s creation failed (%d); retrying empty", cache.path.c_str(), int(result));
        data.clear();
        ci.initialDataSize = 0, ci.pInitialData = nullptr;  // a cache the driver refuses: start empty
        cache.handle = VK_NULL_HANDLE;
        result = p_vkCreatePipelineCache(vk_device(), &ci, nullptr, &cache.handle);
        if (result != VK_SUCCESS) {
            cache.handle = VK_NULL_HANDLE;
            log("nvn/vk: pipeline cache %s unavailable (%d)", cache.path.c_str(), int(result));
        }
    }
    cache.loaded = !data.empty() && cache.handle;
    log("nvn/vk: pipeline cache %s (%zu bytes loaded)", cache.path.c_str(), data.size());
    return cache.handle;
}

VkPipelineCache pipeline_cache() { return request_cache(g_shared, "", shared_cache_limit); }

std::array<VkPipelineCache, 4> pipeline_library_caches(VkPipelineCache shared) {
    std::array<VkPipelineCache, 4> handles{shared, shared, shared, shared};
    static const bool separate = [] { const char* e = std::getenv("NX_PIPELINE_LIBRARY_CACHES"); return e && std::strcmp(e, "1") == 0; }();
    if (!separate) return handles;
    constexpr const char* suffixes[]{"_vi", "_pre", "_fs", "_out"};
    // Resolve on the GPU-lock owner BEFORE any native-call worker is launched.
    for (size_t n = 0; n < handles.size(); ++n)
        if (auto handle = request_cache(g_libraries[n], suffixes[n], library_cache_limit)) handles[n] = handle;
    return handles;
}

// Recipe readiness describes the original shared cache, not optional library files.
bool pipeline_cache_loaded(){return g_shared.loaded;}
bool pipeline_cache_persisted(){return g_shared.handle&&g_shared.revision==g_shared.saved;}
std::string pipeline_cache_file_stamp(){
    std::error_code error;const auto file=std::filesystem::u8path(g_shared.path);
    const auto size=std::filesystem::file_size(file,error);if(error)return {};
    const auto time=std::filesystem::last_write_time(file,error);if(error)return {};
    return std::to_string(size)+":"+std::to_string(static_cast<long long>(time.time_since_epoch().count()));
}
static bool save_cache(DiskPipelineCache& cache, size_t limit) {
    if (!cache.handle || cache.revision == cache.saved) return false;
    size_t n = 0;
    auto result = p_vkGetPipelineCacheData(vk_device(), cache.handle, &n, nullptr);
    if (result != VK_SUCCESS || !n || n > limit) {
        log("nvn/vk: pipeline cache %s size query rejected (%d, %zu bytes, limit %zu); previous file retained", cache.path.c_str(), int(result), n, limit);
        return false;
    }
    std::vector<uint8_t> data(n);
    result = p_vkGetPipelineCacheData(vk_device(), cache.handle, &n, data.data());
    if (result != VK_SUCCESS || !n || n > data.size()) {
        log("nvn/vk: pipeline cache %s data query failed (%d); previous file retained", cache.path.c_str(), int(result));
        return false;
    }
    std::error_code dir_ec;
    std::filesystem::create_directories(std::filesystem::u8path(cache.path).parent_path(), dir_ec);
    std::string tmp = cache.path + ".tmp";
    if (FILE* f = plat::fopen_utf8(tmp, "wb")) {
        bool ok = std::fwrite(data.data(), 1, n, f) == n;
        ok = std::fclose(f) == 0 && ok;
        // Replace only after the complete temporary file is closed successfully.
        // filesystem::rename replaces an existing file on Windows too, using UTF-8 paths.
        if (ok) {
            std::error_code error;
            std::filesystem::rename(std::filesystem::u8path(tmp), std::filesystem::u8path(cache.path), error);
            if (!error) {
                cache.saved = cache.revision;
                log("nvn/vk: pipeline cache %s saved (%zu bytes)", cache.path.c_str(), n);
                return true;
            }
            log("nvn/vk: pipeline cache %s replace failed (%s); previous file retained", cache.path.c_str(), error.message().c_str());
        }
        else log("nvn/vk: pipeline cache %s temporary write/close failed; previous file retained", cache.path.c_str());
    }
    else log("nvn/vk: pipeline cache %s temporary open failed; previous file retained", cache.path.c_str());
    std::error_code ignored;
    std::filesystem::remove(std::filesystem::u8path(tmp), ignored);
    return false;
}

void pipeline_cache_save() {
    const auto previous_stamp = pipeline_cache_file_stamp();
    if (save_cache(g_shared, shared_cache_limit))
        pipeline_recipe_cache_saved(previous_stamp, pipeline_cache_file_stamp());
    for (auto& cache : g_libraries) save_cache(cache, library_cache_limit);
}

void note_pipeline_created(uint64_t ns) {
    g_pipelines++, g_pipeline_ns += ns;
    ++g_total_pipelines;
    g_total_pipeline_ns += ns;
    if (host_stats_on()) {
        g_host_stats.pipe_builds.fetch_add(1, std::memory_order_relaxed);
        g_host_stats.pipe_build_ns.fetch_add(ns, std::memory_order_relaxed);
    }
}
// Called under the GPU lock, like pipeline creation and the frame-time CSV writer.
// Lifetime totals survive creation_log's timing-window resets.
void pipeline_compile_totals(uint64_t& count, uint64_t& ns) {
    count = g_total_pipelines;
    ns = g_total_pipeline_ns;
}

void note_astc_decoded(uint64_t ns) { g_astc++, g_astc_ns += ns; }

// One line per timing window (nvn_vk.cpp log_timing): what the replay created, and the time it took.
void creation_log(uint64_t frames) {
    pipeline_recipe_checkpoint();
    static const bool verbose = [] {
        const char* env = std::getenv("NX_RENDER_STATS");
        return env && std::atoi(env) != 0;
    }();
    if (verbose) {
        if (g_pipelines || g_astc)
            log("nvn/vk: created over %llu frames: %llu pipelines (%.1f ms), %llu ASTC textures decoded (%.1f ms)",
                (unsigned long long)frames, (unsigned long long)g_pipelines, double(g_pipeline_ns) / 1e6,
                (unsigned long long)g_astc, double(g_astc_ns) / 1e6);
        log("nvn/vk: images live: %llu (%llu MB), pipelines live: %llu", (unsigned long long)g_image_live_count.load(),
            (unsigned long long)(g_image_live_bytes.load() >> 20), (unsigned long long)g_pipelines_alive.load());
        image_stats_log();
        image_holder_log();
    }
    g_pipelines = g_pipeline_ns = g_astc = g_astc_ns = 0;
    // Serializing hundreds of MB on the render thread is a visible periodic hitch.
    // Normal shutdown saves the cache; timed checkpoints are an explicit recovery diagnostic.
    static const uint64_t save_interval = [] {
        const char* env = std::getenv("NX_PIPELINE_CACHE_SAVE_INTERVAL");
        return env ? std::strtoull(env, nullptr, 10) : 0ull;
    }();
    static uint64_t elapsed = 0;
    elapsed += frames;
    if (save_interval && elapsed >= save_interval) {
        pipeline_cache_save();
        elapsed = 0;
    }
}

}  // namespace nx::nvn
