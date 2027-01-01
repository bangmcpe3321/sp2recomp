// Four standard VK_EXT_graphics_pipeline_library subsets. Called under gpu_lock;
// Native shader-library calls may overlap; cache publication stays under gpu_lock.
// [FAST6] Adds self-contained GplPrewarmSpec + background library prewarm hooks.
#pragma once

#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "pipeline_lru.h"
#include "vk_gen.h"

namespace nx::nvn {

struct PipelineLibraryStats {
    uint64_t built = 0, reused = 0, linked = 0, fallback = 0, failed = 0;
    uint64_t retained_reused = 0;
    uint64_t parallel_pairs = 0;
    // Native driver calls: vertex input, pre-raster, fragment, output, link,
    // monolithic fallback. Failed attempts remain attributed to their phase.
    // Concurrent phase durations overlap; their sum is not elapsed wall time.
    std::array<uint64_t, 6> create_calls{}, create_ns{};
    // Driver feedback is optional. Invalid/failed feedback is never a cache miss.
    std::array<uint64_t, 6> feedback_valid{}, feedback_hits{}, feedback_ns{};
};

struct GplPrewarmSpec {
    size_t subset = 0; // 1 = PRE_RASTERIZATION_SHADERS, 2 = FRAGMENT_SHADER
    std::string key;
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineLibraryCreateInfoEXT lib_info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT};
    VkPipelineShaderStageCreateInfo stage{};
    VkPipelineViewportDepthClipControlCreateInfoEXT clip{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT};
    bool has_clip = false;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};

    void fixup_pointers();
};

class GraphicsPipelineLibraries {
public:
    using ShaderIdentity = uint64_t (*)(VkShaderModule);
private:
    struct Library;
    using LiveIndex = std::unordered_map<std::string, std::weak_ptr<Library>>;
    struct Library {
        VkDevice device;
        VkPipeline handle;
        LiveIndex& live;
        std::string key;
        Library(VkDevice d, VkPipeline p, LiveIndex& index, const std::string& k)
            : device(d), handle(p), live(index), key(k) {}
        Library(const Library&) = delete;
        Library& operator=(const Library&) = delete;
        ~Library();
    };
    using Libraries = std::array<std::shared_ptr<Library>, 4>;
    using Cache = PipelineLru<std::string, std::shared_ptr<Library>, std::hash<std::string>>;
    ShaderIdentity identity_;
    VkDevice device_;
    bool enabled_;
    bool parallel_;
    bool feedback_;
    // Non-owning lookup also finds libraries retained by linked executables
    // after LRU eviction. Declared before owners so it outlives every Library.
    std::array<LiveIndex, 4> live_;
    std::array<Cache, 4> cache_{{Cache(256), Cache(2048), Cache(2048), Cache(256)}};
    // Cache eviction drops reuse ownership. Each executable keeps its libraries
    // alive until destroy() is called AFTER the executable's GPU retirement.
    std::unordered_map<VkPipeline, Libraries> executables_;
    PipelineLibraryStats stats_;
    void clear();
public:
    GraphicsPipelineLibraries(VkDevice device, bool enabled, ShaderIdentity identity = nullptr, bool parallel = false,
                             bool feedback = false)
        : identity_(identity), device_(device), enabled_(enabled), parallel_(parallel), feedback_(feedback) {}
    ~GraphicsPipelineLibraries();
    GraphicsPipelineLibraries(const GraphicsPipelineLibraries&) = delete;
    GraphicsPipelineLibraries& operator=(const GraphicsPipelineLibraries&) = delete;
    // Unsupported state, library creation or fast-link failure uses the ORIGINAL
    // full create info. Device loss is returned, never retried or concealed.
    // Parallel mode requires an internally synchronized VkPipelineCache (or null).
    // At most one native-call worker exists, joined before publication/return.
    VkResult create(VkPipelineCache cache, const VkGraphicsPipelineCreateInfo& full, VkPipeline* pipeline,
                    const std::array<VkPipelineCache, 4>* library_caches = nullptr);
    // [FAST6] Prepare missing pre-rasterization (1) / fragment shader (2) specs for background compilation.
    bool prepare_shader_prewarm(const VkGraphicsPipelineCreateInfo& full, std::vector<GplPrewarmSpec>& out);
    // [FAST6] Publish a background-compiled library (or destroy duplicate if already present).
    bool publish_prewarmed(size_t subset, const std::string& key, VkPipeline handle);
    bool enabled() const { return enabled_; }
    // Handles returned by create() belong to this owner. Never destroy them via
    // vkDestroyPipeline directly: the executable must die before its libraries.
    void destroy(VkPipeline pipeline);
    const PipelineLibraryStats& stats() const { return stats_; }
};

} // namespace nx::nvn
