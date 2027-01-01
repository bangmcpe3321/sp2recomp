#include "module_variant_cache.h" // NX_PREPARED_MODULE_INCLUDE
#include "cpu_replay_profile.h"
#include "pipeline_lru.h"
#include "nvn_shader_input_key.h"
#include "shader_module_cache.h"
#include "nvn_alpha_test.h"
// Pipelines and sampled resources (nvn_pipeline.h). Native shader modules have
// a bounded LRU; their small stable variant identities survive native eviction.
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <nx/runtime.h>  // PATCH-PIPE-DIFF (nx::g_frame)
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "nvn_pipeline.h"
#include "nvn_pipeline_key.h"
#include "pipeline_preparation.h"
#include "pipeline_key_memo.h"
#include "nvn_pipeline_library.h"
#include "nvn_pipeline_dynamic.h"
#include "nvn_fast6_eds3.h"  // [FAST6-EDS3]
#include "nvn_write_watch.h"
#include "nvn_draw_state.h"  // PATCH-STUDIO-SIG: replay::DrawTextures / g_textures / g_state
#include "nvn_stats.h"
#include "platform.h"

namespace nx::nvn {
void invalidate_resolved_textures();
void invalidate_resolved_texture(uint64_t texture);
void invalidate_resolved_texture_image(const GpuImage* img);
GpuImage* image_of_known(uint64_t guest, Texture* t);
// PATCH-PIPELINE-COUNT
std::atomic<uint64_t> g_pipelines_alive{0};

using namespace nx::vk;

static PipelineDynamicCommands dynamic_commands;
bool vk_dynamic_pipeline_state(){return dynamic_commands.cull!=nullptr;}
bool configure_pipeline_dynamic_state(VkDevice device,PFN_vkGetDeviceProcAddr get,uint32_t api,bool requested){
    return dynamic_commands.load(device,get,api,requested);
}

// NVN views carry a format: the game renders into RGBA8 textures through sRGB views (the GPU encodes on write and
// blends in linear) and samples them the same way. Ignoring it lost one conversion per draw: far too much contrast
// and saturation (docs/nvn/DEBUG.md #29).
VkFormat view_format(const GpuImage& img, uint32_t nvn) {
    if (VkFormat f; bc_view_format(img, nvn, f)) return f;  // decoded BC (nvn_bc.cpp)
    if (!nvn || nvn == img.nvn_format || img.alpha_from_r || img.aspect != VK_IMAGE_ASPECT_COLOR_BIT) return img.format;
    VkFormat f = vk_format(nvn);
    uint32_t bw = 1, bh = 1, bytes = 0, iw = 1, ih = 1, ibytes = 0;
    format_block(nvn, bw, bh, bytes);
    format_block(img.nvn_format, iw, ih, ibytes);
    // The sizes of the host formats: R11G11B10F is 4 bytes in NVN but RGBA16F here, and a 4-byte view (RGBA8, R32F)
    // of an 8-byte image is no valid view (G4, docs/nvn/DEBUG.md #50). NX_VIEW_NVN_SIZES=1: the NVN sizes (bisecting).
    static const bool nvn_sizes = std::getenv("NX_VIEW_NVN_SIZES") != nullptr;
    if (!nvn_sizes && vk_block_bytes(f) && vk_block_bytes(img.format))
        bytes = vk_block_bytes(f), ibytes = vk_block_bytes(img.format);
    bool ok = f != VK_FORMAT_UNDEFINED && format_aspect(nvn) == 0 && bw == iw && bh == ih && bytes == ibytes;
    if (ok && f != img.format && !img.mutable_format) {  // ubwc_flags: an image made without MUTABLE_FORMAT
        static std::set<std::pair<uint32_t, uint32_t>> not_mutable;
        if (not_mutable.insert({img.nvn_format, nvn}).second)
            log("nvn/vk: texture format %#x viewed as %#x, but the image is not mutable: its own format", img.nvn_format,
                nvn);
        return img.format;
    }
    static std::set<std::pair<uint32_t, uint32_t>> logged;
    if (logged.insert({img.nvn_format, nvn}).second && logged.size() <= 40)
        log("nvn/vk: texture format %#x viewed as %#x%s", img.nvn_format, nvn, ok ? "" : " (not compatible: ignored)");
    return ok ? f : img.format;
}

VkFormat attachment_format(const GpuImage& img, uint32_t nvn) {
    const VkFormat format = vk_format(nvn);
    uint32_t block_width = 1, block_height = 1, block_bytes = 0;
    format_block(img.nvn_format, block_width, block_height, block_bytes);
    if (img.block_renderable && format != VK_FORMAT_UNDEFINED && !compressed_format(format) &&
        format_aspect(nvn) == 0 && block_bytes && vk_block_bytes(format) == block_bytes) {
        VkFormatProperties properties{};
        p_vkGetPhysicalDeviceFormatProperties(vk_physical(), format, &properties);
        if (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) return format;
    }
    return view_format(img, nvn);
}

VkExtent2D attachment_extent(const GpuImage& img, uint32_t level, VkFormat format) {
    uint32_t width = std::max(1u, img.width >> std::min(level, 31u));
    uint32_t height = std::max(1u, img.height >> std::min(level, 31u));
    if (img.block_renderable && !compressed_format(format)) {
        uint32_t bw = 1, bh = 1, bytes = 0;
        format_block(img.nvn_format, bw, bh, bytes);
        width = (width + bw - 1) / bw;
        height = (height + bh - 1) / bh;
    }
    return {width, height};
}

VkImageViewType view_type(const ImageShape& s) {  // SPIR-V Dim: 0 1D, 1 2D, 2 3D, 3 Cube
    switch (s.dim) {
        case 0: return s.arrayed ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
        case 2: return VK_IMAGE_VIEW_TYPE_3D;
        case 3: return s.arrayed ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
        default: return s.arrayed ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    }
}

namespace {

// PATCH-PIPELINE-CREATION-FEEDBACK: diagnostic only; pipeline flags are unchanged.
static bool pipeline_feedback_on() {
    static const bool requested = [] {
        const char* value = std::getenv("NX_PIPELINE_FEEDBACK");
        return value && value[0] == '1' && value[1] == 0;
    }();
    if (!requested) return false;
    static const bool supported = [] {
        VkPhysicalDeviceProperties properties{};
        p_vkGetPhysicalDeviceProperties(vk_physical(), &properties);
        const bool available = properties.apiVersion >= VK_API_VERSION_1_3;
        log("nvn/vk: pipeline feedback %s (NX_PIPELINE_FEEDBACK, device API %u.%u)",
            available ? "enabled" : "unsupported: Vulkan 1.3 required",
            VK_API_VERSION_MAJOR(properties.apiVersion), VK_API_VERSION_MINOR(properties.apiVersion));
        return available;
    }();
    return supported;
}

struct PipelineFeedbackProbe {
    bool enabled;
    VkPipelineCreationFeedback pipeline{};
    VkPipelineCreationFeedback stages[2]{};
    VkPipelineCreationFeedbackCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
    PipelineFeedbackProbe(bool active, uint32_t count) : enabled(active) {
        info.pPipelineCreationFeedback = &pipeline;
        info.pipelineStageCreationFeedbackCount = std::min(count, 2u);
        info.pPipelineStageCreationFeedbacks = stages;
    }
    template<class CreateInfo> void attach(CreateInfo& create) {
        if (!enabled) return;
        info.pNext = create.pNext;
        create.pNext = &info;
    }
    static bool valid(const VkPipelineCreationFeedback& value, VkResult result) {
        return result == VK_SUCCESS && (value.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT);
    }
    static int cache_hit(const VkPipelineCreationFeedback& value, VkResult result) {
        return valid(value, result)
            ? int(bool(value.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT)) : -1;
    }
    static uint64_t duration(const VkPipelineCreationFeedback& value, VkResult result) {
        return valid(value, result) ? value.duration : 0;
    }
};

// Only populated with feedback enabled. Hash the actual module after integer,
// unwritten-input, clip and output transforms, rather than just its asset hash.
static std::map<VkShaderModule, uint64_t> g_feedback_module_code;
static uint64_t feedback_code_hash(VkShaderModule module) {
    auto found = g_feedback_module_code.find(module);
    return found == g_feedback_module_code.end() ? 0 : found->second;
}
static void report_pipeline_feedback(const char* type, const PipelineFeedbackProbe& feedback,
        VkResult result, uint64_t elapsed, uint64_t recipe, uint64_t code0, uint64_t code1) {
    if (!feedback.enabled) return;
    static uint64_t records = 0;
    if (++records > 8192) return;
    log("PIPE_FEEDBACK frame=%llu type=%s recipe=%016llx code0=%016llx code1=%016llx result=%d "
        "host_ms=%.3f valid=%u cache_hit=%d driver_ns=%llu stages=%u stage0_hit=%d stage0_ns=%llu stage1_hit=%d stage1_ns=%llu",
        (unsigned long long)nx::g_frame.load(), type, (unsigned long long)recipe,
        (unsigned long long)code0, (unsigned long long)code1, int(result), double(elapsed)/1e6,
        unsigned(PipelineFeedbackProbe::valid(feedback.pipeline, result)),
        PipelineFeedbackProbe::cache_hit(feedback.pipeline, result),
        (unsigned long long)PipelineFeedbackProbe::duration(feedback.pipeline, result),
        feedback.info.pipelineStageCreationFeedbackCount,
        PipelineFeedbackProbe::cache_hit(feedback.stages[0], result),
        (unsigned long long)PipelineFeedbackProbe::duration(feedback.stages[0], result),
        feedback.info.pipelineStageCreationFeedbackCount > 1 ? PipelineFeedbackProbe::cache_hit(feedback.stages[1], result) : -1,
        (unsigned long long)(feedback.info.pipelineStageCreationFeedbackCount > 1 ? PipelineFeedbackProbe::duration(feedback.stages[1], result) : 0));
}
// END-PATCH-PIPELINE-CREATION-FEEDBACK

VkShaderStageFlags stage_bit(ShaderStage s) {
    return s == ShaderStage::Vertex     ? VK_SHADER_STAGE_VERTEX_BIT
           : s == ShaderStage::Fragment ? VK_SHADER_STAGE_FRAGMENT_BIT
                                        : VK_SHADER_STAGE_COMPUTE_BIT;
}

using ModuleKey = std::tuple<const ShaderInfo*, std::string, uint32_t, std::string>;
static ShaderModuleCache<ModuleKey, VkShaderModule> g_shader_modules;
static uint64_t shader_variant_identity(VkShaderModule module) { return g_shader_modules.identity(module); }
static size_t shader_module_cap() {
    static const size_t cap = [] {
        const char* value = std::getenv("NX_SHADER_MODULE_CAP");
        if (!value || !*value) return size_t(256);
        char* end = nullptr; const long parsed = std::strtol(value, &end, 10);
        return end && !*end && parsed >= 0 && parsed <= 4096 ? size_t(parsed) : size_t(256);
    }();
    return cap;
}

// `kinds`: per vertex input location, 0 float or the integer kind of its attribute format (vertex_int_kind).
// `unwritten`: fragment input locations the vertex stage does not write (default_unwritten_inputs).
// `outputs`: integer color-attachment kinds; independent of the vertex-input diagnostic override.
VkShaderModule module_of(const ShaderInfo* s, const uint8_t* kinds = nullptr, uint32_t unwritten = 0,
                         const uint8_t* outputs = nullptr, uint32_t alpha_func = 8) {
    // The integer-vertex-input patch (skinned models' bone indices; without it Metal refuses every character's
    // pipeline, DEBUG.md #25/#26). NX_INT_ATTRIBS=0 turns it off.
    static const char* int_env = std::getenv("NX_INT_ATTRIBS");
    static const bool off = int_env && int_env[0] == '0';
    std::string k = kinds && !off ? std::string(reinterpret_cast<const char*>(kinds), 16) : std::string(16, '\0');
    // Integer patching only reads kinds for declared input locations. Other
    // vertex state must not create byte-identical modules under different keys:
    // Distinct variant identities would otherwise compile them again.
    static const bool canonical_inputs = [] {
        const char* e = std::getenv("NX_SHADER_INPUT_KEY");
        return !e || e[0] != '0';
    }();
    if (kinds && !off && canonical_inputs) {
        static std::map<const ShaderInfo*, uint16_t> locations;
        auto found = locations.find(s);
        if (found == locations.end()) found = locations.emplace(s, integer_input_locations(shader_words(s))).first;
        for (uint32_t n = 0; n < 16; ++n)
            if (!(found->second >> n & 1)) k[n] = 0;
    }
    std::string o = outputs ? std::string(reinterpret_cast<const char*>(outputs), 16) : std::string(16, '\0');
    std::string variant_outputs=o;
    if(s->stage==ShaderStage::Fragment&&alpha_func>=1&&alpha_func<=7){
        variant_outputs.append("sp2-alpha-test-v1");variant_outputs.push_back(char(alpha_func));
    }else alpha_func=8;
    auto& entry = g_shader_modules.touch({s, k, unwritten, variant_outputs});
    auto& m = entry.handle;
    if (!m) {
        // NX_SHADER_STATS: the per-draw-variant cost (a patched copy of the whole SPIR-V module and its VkShaderModule).
        const bool stats_on = host_stats_on();
        const uint64_t stats_t0 = stats_on ? plat::monotonic_ns() : 0;
        // NX_PREPARED_MODULE_WORDS_BEGIN
        ModuleBuildTiming module_timing;
        bool is_patched = false;
        std::vector<uint32_t> code;
        const bool prepared=module_variant_read(s,k,unwritten,variant_outputs,code,is_patched);
        std::vector<uint32_t> expected;
        bool expected_int=false;
        if(prepared&&module_variants_verify()){expected=code;expected_int=is_patched;}
        if(!prepared||module_variants_verify()) {
        const uint8_t* int_kinds = k != std::string(16, '\0') ? reinterpret_cast<const uint8_t*>(k.data()) : nullptr;
        code = patched_spirv(s, int_kinds, unwritten, &is_patched);
        if(alpha_func!=8){
            std::string error;
            if(!patch_alpha_test(code,alpha_func,error))throw std::runtime_error("fragment alpha test: "+error);
        }
        if (o != std::string(16, '\0')) {
            std::vector<uint32_t> integer_outputs;
            if (patch_int_outputs(code, reinterpret_cast<const uint8_t*>(o.data()), integer_outputs))
                code.swap(integer_outputs);
        }
        if (s->stage == ShaderStage::Vertex) clip_z_module(s, code);  // NX_CLIP_Z_PATCH (nvn_spirv_clip.cpp)
            module_variant_record(s,k,unwritten,variant_outputs,code,is_patched);
            if(prepared&&(expected!=code||expected_int!=is_patched))throw std::runtime_error("prepared module variant differs from original transformations");
        }
        // NX_PREPARED_MODULE_WORDS_END
        module_timing.native(); // NX_MODULE_TIMING_ONLY
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = code.size() * 4;
        ci.pCode = code.data();
        VkShaderModule created{};
        if (p_vkCreateShaderModule(vk_device(), &ci, nullptr, &created) != VK_SUCCESS)
            log("nvn/vk: shader %s rejected", s->hash.c_str());
        else g_shader_modules.publish(entry, created);
        module_timing.finish(code.size()*4); // NX_MODULE_TIMING_ONLY
        if (m && pipeline_feedback_on()) // PATCH-PIPELINE-CREATION-FEEDBACK
            g_feedback_module_code[m] = hash_bytes(reinterpret_cast<const unsigned char*>(code.data()), code.size()*sizeof(uint32_t));
        static int logged = 0;
        if (is_patched && logged++ < 20) log("nvn/vk: shader %s: integer vertex inputs", s->hash.c_str());
        if (stats_on) {
            g_host_stats.module_calls.fetch_add(1, std::memory_order_relaxed);
            g_host_stats.module_ns.fetch_add(plat::monotonic_ns() - stats_t0, std::memory_order_relaxed);
        }
    }
    return m;
}

VkDescriptorSetLayout set_layout(const std::vector<VkDescriptorSetLayoutBinding>& bindings) {
    static std::map<std::string, VkDescriptorSetLayout> cache;
    std::string key(reinterpret_cast<const char*>(bindings.data()), bindings.size() * sizeof(bindings[0]));
    auto& l = cache[key];
    if (!l) {
        VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ci.bindingCount = uint32_t(bindings.size());
        ci.pBindings = bindings.data();
        p_vkCreateDescriptorSetLayout(vk_device(), &ci, nullptr, &l);
    }
    return l;
}

// ---- images ---------------------------------------------------------------------------------------------------------

// Views made for sampling and for rendering, by image; forget_image_views() drops an image's before it is freed.
// The last element is the view's declared usage: a view restricted to sampling must not be handed back for a storage
// or attachment use, and vice versa (VUID-VkImageViewCreateInfo-usage-02275).
using SampledKey = std::tuple<VkImage, VkImageViewType, uint32_t, uint64_t, uint64_t, VkImageUsageFlags>;
std::map<SampledKey, VkImageView> g_sampled_views;
std::map<std::tuple<VkImage, uint32_t, uint32_t, VkFormat>, VkImageView> g_attachment_views;
// In front of g_sampled_views (a tree walk per sampled texture of every draw): copies of entries it holds, by a hash
// of the key (view null: an empty slot). forget_image_views, the only place entries go, empties the image's slots.
struct ViewHit {
    SampledKey key{};
    VkImageView view = VK_NULL_HANDLE;
};
ViewHit g_view_hits[256];

bool identity(const VkComponentMapping& m) {
    auto id = [](VkComponentSwizzle s, VkComponentSwizzle own) { return s == VK_COMPONENT_SWIZZLE_IDENTITY || s == own; };
    return id(m.r, VK_COMPONENT_SWIZZLE_R) && id(m.g, VK_COMPONENT_SWIZZLE_G) && id(m.b, VK_COMPONENT_SWIZZLE_B) &&
           id(m.a, VK_COMPONENT_SWIZZLE_A);
}


// Views Metal accepts of an image: cubes only of cube images with 6 layers per cube, 3D only of 3D images (a 2D
// view of a 3D image is for rendering a slice), 1D of 1D (only with NX_1D_IMAGES: NVN 1D textures are 2D images of
// height 1, since the translator samples them as 2D, G8). A shader declaring another shape than the texture it gets
// (a samplerCube given a 2D texture) reads the dummy instead: Metal aborts on the view.
bool view_compatible(const GpuImage& img, VkImageViewType type, uint32_t layers) {
    bool cube_img = img.view_type == VK_IMAGE_VIEW_TYPE_CUBE || img.view_type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    bool img3d = img.view_type == VK_IMAGE_VIEW_TYPE_3D;
    bool img1d = img.view_type == VK_IMAGE_VIEW_TYPE_1D || img.view_type == VK_IMAGE_VIEW_TYPE_1D_ARRAY;
    switch (type) {
        case VK_IMAGE_VIEW_TYPE_CUBE:
        case VK_IMAGE_VIEW_TYPE_CUBE_ARRAY: return cube_img && layers >= 6;
        case VK_IMAGE_VIEW_TYPE_3D: return img3d;
        case VK_IMAGE_VIEW_TYPE_1D:
        case VK_IMAGE_VIEW_TYPE_1D_ARRAY: return img1d;
        default: return !img3d && !img1d;
    }
}

// A view for sampling: the image's own when it fits, else one of the view type with the texture's swizzle.
// `usage`: what the view is created for (it must be a subset of the image's usage).
VkImageView view_of(GpuImage& img, VkImageViewType type, const ViewInfo& view, VkImageUsageFlags usage) {
    CpuReplayScope cpu_scope(CpuReplayStage::ViewLookup);
    uint32_t swizzle = img.alpha_from_r ? 0 : view.swizzle;  // materialized at upload
    VkComponentMapping m = img.swizzle;
    if (!img.alpha_from_r && (view.has_swizzle || swizzle)) {
        constexpr VkComponentSwizzle kSwizzle[] = {VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE,
                                                   VK_COMPONENT_SWIZZLE_R,    VK_COMPONENT_SWIZZLE_G,
                                                   VK_COMPONENT_SWIZZLE_B,    VK_COMPONENT_SWIZZLE_A};
        m = {kSwizzle[swizzle & 0xFF], kSwizzle[(swizzle >> 8) & 0xFF], kSwizzle[(swizzle >> 16) & 0xFF],
             kSwizzle[swizzle >> 24]};
    }
    uint32_t base = std::min(view.base_level, img.levels - 1);
    uint32_t levels = view.levels ? std::min(view.levels, img.levels - base) : img.levels - base;
    uint32_t min_layer = std::min(view.min_layer, img.layers - 1);
    bool whole = base == 0 && levels == img.levels && min_layer == 0 && (!view.layers || view.layers == img.layers);
    VkFormat format = view_format(img, view.format);
    if (type == img.view_type && identity(m) && whole && format == img.format) return img.view;
    auto& cache = g_sampled_views;
    uint64_t range = uint64_t(base) | uint64_t(levels) << 16 | uint64_t(min_layer) << 32 | uint64_t(view.layers) << 48;
    uint32_t mapping = uint32_t(m.r) | uint32_t(m.g) << 8 | uint32_t(m.b) << 16 | uint32_t(m.a) << 24;
    SampledKey key{img.image, type, mapping, range, uint64_t(format), usage};
    uint64_t h = uintptr_t(img.image) >> 4 ^ range * 31 ^ mapping ^ uint64_t(type) << 5 ^ uint64_t(format) ^
                 uint64_t(usage) << 40;
    ViewHit& hit = g_view_hits[(h ^ h >> 8) & 255];
    if (hit.view && hit.key == key) return hit.view;
    auto& v = cache[key];
    if (!v) {
        VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ci.image = img.image;
        ci.viewType = type;
        ci.format = format;
        ci.components = m;
        uint32_t layers = std::min(view.layers ? view.layers : img.layers - min_layer, img.layers - min_layer);
        if (type == VK_IMAGE_VIEW_TYPE_2D || type == VK_IMAGE_VIEW_TYPE_1D) layers = 1;
        if (type == VK_IMAGE_VIEW_TYPE_CUBE) layers = 6;
        if (type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) layers -= layers % 6;
        if (!view_compatible(img, type, layers)) return VK_NULL_HANDLE;
        ci.subresourceRange = {img.aspect == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                   ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT)
                                   : img.aspect,
                               base, levels, min_layer, layers};
        // Only where the view's format is not the image's: that is the case whose inherited usage the layer reports
        // (an sRGB view inheriting STORAGE from an RGBA8 image). Where the formats match, the image's own usage is
        // already exact and the create stays as it was. VkImageViewUsageCreateInfo is core 1.1; the port requests 1.3.
        VkImageViewUsageCreateInfo restriction{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        if (format != img.format || img.block_renderable) restriction.usage = usage, ci.pNext = &restriction;
        if (p_vkCreateImageView(vk_device(), &ci, nullptr, &v) != VK_SUCCESS) v = img.view;
    }
    if (v) hit = {key, v};  // never a null one: those are tried again
    return v;
}

// R11G11B10F (0x3f) has no alpha, stored here as RGBA16F: sampling reads alpha 1 and blending takes destination
// alpha as 1, as Maxwell does (G4, docs/nvn/DEBUG.md #50). NX_R11G11B10_RAW=1: the stored alpha (bisecting).
bool ufloat_raw() {
    static const bool raw = std::getenv("NX_R11G11B10_RAW") != nullptr;
    return raw;
}

}  // namespace

// Describe an already-created native view, including default/fallback identity views.
bool inspect_sampled_view(const GpuImage& image,VkImageView view,VkImageViewCreateInfo& result){
    if(!view||!image.image)return false;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};info.image=image.image;
    info.subresourceRange={image.aspect==(VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT)?VK_IMAGE_ASPECT_DEPTH_BIT:image.aspect,0,image.levels,0,image.layers};
    if(view==image.view){info.viewType=image.view_type;info.format=image.format;result=info;return true;}
    for(const auto& [key,candidate]:g_sampled_views){
        if(candidate!=view||std::get<0>(key)!=image.image)continue;
        info.viewType=std::get<1>(key);const uint32_t mapping=std::get<2>(key);const uint64_t range=std::get<3>(key);
        info.components={VkComponentSwizzle(mapping&255),VkComponentSwizzle(mapping>>8&255),VkComponentSwizzle(mapping>>16&255),VkComponentSwizzle(mapping>>24)};
        info.format=VkFormat(std::get<4>(key));auto& sub=info.subresourceRange;
        sub.baseMipLevel=uint32_t(range&65535);sub.levelCount=uint32_t(range>>16&65535);sub.baseArrayLayer=uint32_t(range>>32&65535);
        if(sub.baseMipLevel>=image.levels||!sub.levelCount||sub.levelCount>image.levels-sub.baseMipLevel||sub.baseArrayLayer>=image.layers)return false;
        sub.layerCount=std::min(uint32_t(range>>48)?uint32_t(range>>48):image.layers-sub.baseArrayLayer,image.layers-sub.baseArrayLayer);
        if(info.viewType==VK_IMAGE_VIEW_TYPE_2D||info.viewType==VK_IMAGE_VIEW_TYPE_1D)sub.layerCount=1;
        else if(info.viewType==VK_IMAGE_VIEW_TYPE_CUBE)sub.layerCount=6;
        else if(info.viewType==VK_IMAGE_VIEW_TYPE_CUBE_ARRAY)sub.layerCount-=sub.layerCount%6;
        if(!sub.layerCount||sub.layerCount>image.layers-sub.baseArrayLayer)return false;
        result=info;return true;
    }return false;
}

// ---- layouts ----------------------------------------------------------------------------------------------------------

const ProgramLayout& program_layout(const std::vector<const ShaderInfo*>& stages) {
    CpuReplayScope cpu_scope(CpuReplayStage::ProgramLayoutLookup);
    static std::map<std::vector<const ShaderInfo*>, ProgramLayout> cache;
    static constexpr size_t kLayoutCacheSize = 2048;
    static const std::pair<const std::vector<const ShaderInfo*>, ProgramLayout>* recent[kLayoutCacheSize]{};
    uint64_t lh = stages.size() * 0x9E3779B97F4A7C15ull;
    for (const ShaderInfo* s : stages)
        lh = (lh ^ reinterpret_cast<uintptr_t>(s)) * 0x100000001B3ull;
    auto*& lslot = recent[(lh ^ (lh >> 16)) & (kLayoutCacheSize - 1)];
    if (lslot && lslot->first == stages) return lslot->second;
    auto it = cache.find(stages);
    if (it != cache.end()) return (lslot = &*it)->second;
    std::map<uint32_t, VkDescriptorSetLayoutBinding> sets[4];
    for (const ShaderInfo* s : stages)
        for (const DescriptorBinding& b : s->refl.bindings) {
            if (b.set >= 4) continue;
            auto& vb = sets[b.set][b.binding];
            vb.binding = b.binding;
            vb.descriptorType = VkDescriptorType(b.type);
            vb.descriptorCount = std::max(1u, b.count);
            vb.stageFlags |= stage_bit(s->stage);
        }
    ProgramLayout pl;
    pl.bindings = program_binding_plan(stages);
    // On by default on Android only (NX_DYNAMIC_UBO=0/1 overrides): on the Mac (MoltenVK) every frame came out black
    // and the GPU hung a few thousand frames in (2026-10-01), cause not found yet.
    static const uint32_t max_dynamic = [] {
        const char* e = std::getenv("NX_DYNAMIC_UBO");
#if defined(__ANDROID__)
        if (e && e[0] == '0') return 0u;
#else
        if (!e || e[0] != '1') return 0u;
#endif
        VkPhysicalDeviceProperties p{};
        p_vkGetPhysicalDeviceProperties(vk_physical(), &p);
        log("nvn/vk: uniform buffers bound with dynamic offsets (up to %u per layout)",
            p.limits.maxDescriptorSetUniformBuffersDynamic);
        return p.limits.maxDescriptorSetUniformBuffersDynamic;
    }();
    uint64_t dynamic = 0;
    for (auto& [n, b] : sets[0])
        if (b.descriptorType == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && b.descriptorCount == 1 && n < 64) dynamic |= 1ull << n;
    if (dynamic && uint32_t(__builtin_popcountll(dynamic)) <= max_dynamic) {
        for (auto& [n, b] : sets[0])
            if (n < 64 && dynamic >> n & 1) b.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        pl.dynamic = dynamic;
    }
    for (int k = 0; k < 4; k++) {
        std::vector<VkDescriptorSetLayoutBinding> v;
        for (auto& [n, b] : sets[k]) v.push_back(b);
        pl.sets[k] = set_layout(v);
    }
    // Exact descriptor-set layout identity is enough here: every program uses
    // four sets, no push constants, flags or extension chain. Keep each program's
    // binding plan/dynamic-offset mask, but share its identical native layout.
    // GPL keys include the layout handle, so creating a fresh handle per shader
    // pair otherwise recompiles libraries with the same shader and interface.
    static const bool share_layouts = [] {
        const char* e = std::getenv("NX_SHARE_PIPELINE_LAYOUTS");
        return !e || e[0] != '0';
    }();
    using LayoutKey = std::array<VkDescriptorSetLayout, 4>;
    static std::map<LayoutKey, VkPipelineLayout> native_layouts;
    static uint64_t programs = 0, created = 0, reused = 0;
    const LayoutKey layout_key{pl.sets[0], pl.sets[1], pl.sets[2], pl.sets[3]};
    auto found = share_layouts ? native_layouts.find(layout_key) : native_layouts.end();
    if (found != native_layouts.end()) {
        pl.layout = found->second;
        ++reused;
    } else {
        VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        ci.setLayoutCount = 4;
        ci.pSetLayouts = pl.sets;
        p_vkCreatePipelineLayout(vk_device(), &ci, nullptr, &pl.layout);
        if (pl.layout) {
            ++created;
            if (share_layouts) native_layouts.emplace(layout_key, pl.layout);
        }
    }
    if (++programs == 1 || programs % 128 == 0)
        log("nvn/vk: pipeline layouts: %llu programs, %llu native created, %llu reused (sharing %s)",
            (unsigned long long)programs, (unsigned long long)created,
            (unsigned long long)reused, share_layouts ? "on" : "off");
    auto [ins, _] = cache.emplace(stages, pl);
    ins->second = pl;
    return (lslot = &*ins)->second;
}

// ---- graphics pipelines ---------------------------------------------------------------------------------------------

// PATCH-PIPE-CAP: the replay counter (nvn_draw.cpp's pipeline_begin_submit), used to destroy evicted pipelines.
uint64_t g_submit_serial = 0;
// PATCH-PIPE-CAP: evicted pipelines wait here until no submit that could name them is in flight (see
// pipeline_begin_submit). The GPU lock is held by everything that touches this (replays and draws).
std::deque<std::pair<uint64_t, VkPipeline>> g_pipe_dead;

static GraphicsPipelineLibraries& graphics_pipeline_libraries() {
    static const bool parallel = [] {
        const char* e=std::getenv("NX_PARALLEL_PIPELINE_LIBRARIES");
        const bool enabled=e&&!std::strcmp(e,"1");
        if(enabled)log("nvn/vk: parallel shader libraries enabled; at most one native-call worker, joined before drawing");
        return enabled;
    }();
    static const bool library_feedback = [] {
        const char* e=std::getenv("NX_PIPELINE_LIBRARY_FEEDBACK");
        if(!e||std::strcmp(e,"1"))return false;
        VkPhysicalDeviceProperties properties{};
        p_vkGetPhysicalDeviceProperties(vk_physical(),&properties);
        const bool supported=properties.apiVersion>=VK_API_VERSION_1_3;
        log("nvn/vk: shader library cache feedback %s",supported?"enabled":"unavailable: Vulkan 1.3 required");
        return supported;
    }();
    static GraphicsPipelineLibraries libraries(vk_device(), vk_graphics_pipeline_libraries(), shader_variant_identity, parallel, library_feedback);
    return libraries;
}

// ---- [FAST6] Async background GPL shader-library prewarm --------------------
// Compiles PRE_RASTERIZATION (subset 1) and FRAGMENT_SHADER (subset 2) Vulkan
// pipeline libraries on below-normal background worker threads as soon as the
// game loads stage shaders via nvnProgramSetShaders(), eliminating 100-194ms
// draw-time fragment-shader stalls on unseen Salmon Run / Turf War stages.
// Kill switch: NX_ASYNC_GPL_PREWARM=0.
namespace {

bool gpl_prewarm_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_ASYNC_GPL_PREWARM");
        return !e || e[0] != '0';
    }();
    return on && vk_device() && vk_graphics_pipeline_libraries() && vk_dynamic_pipeline_state();
}

struct GplPrewarmPool {
    std::mutex prog_mu;
    std::deque<std::pair<const ShaderInfo*, const ShaderInfo*>> pending_progs;
    std::set<std::pair<const ShaderInfo*, const ShaderInfo*>> seen_progs;

    std::mutex work_mu;
    std::condition_variable work_cv;
    std::deque<GplPrewarmSpec> jobs;
    std::vector<std::tuple<size_t, std::string, VkPipeline>> done;
    std::vector<std::thread> workers;
    VkDevice device = VK_NULL_HANDLE;
    VkPipelineCache cache = VK_NULL_HANDLE;
    bool started = false;
    bool stopping = false;

    // gpu_lock()-only tracking of keys already queued or published.
    std::unordered_set<std::string> queued_keys;
    std::atomic<uint32_t> inflight{0};
    std::atomic<uint64_t> compiled{0}, published{0}, discarded{0}, failed{0};

    void ensure_started(VkDevice dev, VkPipelineCache pc) {
        if (started || stopping || !dev) return;
        device = dev;
        cache = pc;
        const unsigned hw = std::thread::hardware_concurrency();
        const unsigned nworkers = std::clamp(hw / 2u, 2u, 4u);
        started = true;
        workers.reserve(nworkers);
        for (unsigned i = 0; i < nworkers; ++i) {
            workers.emplace_back([this] { worker_loop(); });
        }
        log("nvn/vk: async GPL shader prewarm active (%u background workers; NX_ASYNC_GPL_PREWARM=0 disables)", nworkers);
    }

    void worker_loop() {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
        for (;;) {
            GplPrewarmSpec spec;
            {
                std::unique_lock lk(work_mu);
                work_cv.wait(lk, [&] { return stopping || !jobs.empty(); });
                if (stopping) break;
                spec = std::move(jobs.front());
                jobs.pop_front();
            }
            spec.fixup_pointers();
            VkPipeline handle = VK_NULL_HANDLE;
            const VkResult r = p_vkCreateGraphicsPipelines(device, cache, 1, &spec.ci, nullptr, &handle);
            if (r == VK_SUCCESS && handle) {
                compiled.fetch_add(1, std::memory_order_relaxed);
                std::lock_guard lk(work_mu);
                done.emplace_back(spec.subset, std::move(spec.key), handle);
            } else {
                failed.fetch_add(1, std::memory_order_relaxed);
                if (handle) p_vkDestroyPipeline(device, handle, nullptr);
            }
            inflight.fetch_sub(1, std::memory_order_release);
        }
    }

    void enqueue_spec(GplPrewarmSpec&& spec) {
        if (stopping) return;
        if (!queued_keys.insert(spec.key).second) return;
        inflight.fetch_add(1, std::memory_order_acq_rel);
        {
            std::lock_guard lk(work_mu);
            jobs.push_back(std::move(spec));
        }
        work_cv.notify_one();
    }

    void drain_completed(GraphicsPipelineLibraries& libs) {
        std::vector<std::tuple<size_t, std::string, VkPipeline>> batch;
        {
            std::lock_guard lk(work_mu);
            if (done.empty()) return;
            batch.swap(done);
        }
        for (auto& [subset, key, handle] : batch) {
            if (libs.publish_prewarmed(subset, key, handle)) {
                published.fetch_add(1, std::memory_order_relaxed);
            } else {
                discarded.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    void shutdown() {
        {
            std::lock_guard lk(work_mu);
            if (!started) return;
            stopping = true;
            const size_t dropped = jobs.size();
            jobs.clear();
            if (dropped) inflight.fetch_sub(uint32_t(dropped), std::memory_order_release);
        }
        work_cv.notify_all();
        for (auto& t : workers) {
            if (t.joinable()) t.join();
        }
        workers.clear();
        {
            std::lock_guard lk(work_mu);
            for (auto& [subset, key, handle] : done) {
                if (handle && device) p_vkDestroyPipeline(device, handle, nullptr);
            }
            done.clear();
        }
        started = false;
        log("nvn/vk: async GPL prewarm summary: %llu compiled, %llu published, %llu duplicate, %llu failed",
            (unsigned long long)compiled.load(), (unsigned long long)published.load(),
            (unsigned long long)discarded.load(), (unsigned long long)failed.load());
    }
};

GplPrewarmPool& gpl_prewarm_pool() {
    static GplPrewarmPool pool;
    return pool;
}

bool gpl_prewarm_busy() {
    return gpl_prewarm_pool().inflight.load(std::memory_order_acquire) != 0;
}

void gpl_prewarm_drain_completed() {
    if (!gpl_prewarm_pool().started) return;
    gpl_prewarm_pool().drain_completed(graphics_pipeline_libraries());
}

void gpl_prewarm_pump() {
    if (!gpl_prewarm_enabled()) return;
    auto& pool = gpl_prewarm_pool();
    if (pool.stopping) return;
    auto& libs = graphics_pipeline_libraries();
    if (!libs.enabled()) return;

    pool.drain_completed(libs);

    // Keep queue bounded so we never starve active frames or bloat memory.
    if (pool.inflight.load(std::memory_order_acquire) >= 256) return;

    std::vector<std::pair<const ShaderInfo*, const ShaderInfo*>> batch;
    {
        std::lock_guard lk(pool.prog_mu);
        while (!pool.pending_progs.empty() && batch.size() < 48) {
            batch.push_back(pool.pending_progs.front());
            pool.pending_progs.pop_front();
        }
    }
    if (batch.empty()) return;

    const VkPipelineCache shared_cache = pipeline_cache();
    pool.ensure_started(vk_device(), shared_cache);

    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportDepthClipControlCreateInfoEXT clip{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT};
    clip.negativeOneToOne = VK_TRUE;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    if (vk_depth_clip_control() && !depth_remap()) vp.pNext = &clip;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    VkPipelineColorBlendAttachmentState att{};
    att.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &att;
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    const Fast6Eds3State& eds3 = fast6_eds3();
    if (eds3.dynamic_state_count) {
        dy.dynamicStateCount = eds3.dynamic_state_count;
        dy.pDynamicStates = eds3.dynamic_states;
    } else {
        dy.dynamicStateCount = uint32_t(std::size(pipeline_dynamic_states));
        dy.pDynamicStates = pipeline_dynamic_states;
    }
    VkFormat dummy_fmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &dummy_fmt;

    std::vector<GplPrewarmSpec> specs;
    for (const auto& [vs, fs] : batch) {
        if (!vs || !vs->usable || (fs && !fs->usable)) continue;
        std::vector<const ShaderInfo*> prog_stages;
        prog_stages.push_back(vs);
        if (fs) prog_stages.push_back(fs);
        const ProgramLayout& layout = program_layout(prog_stages);
        if (!layout.layout) continue;

        VkPipelineShaderStageCreateInfo stages[2]{};
        uint32_t nstages = 0;
        const uint32_t unwritten = unwritten_inputs(vs, fs);
        VkShaderModule vm = module_of(vs, nullptr, 0, nullptr, 8);
        if (!vm) continue;
        stages[nstages].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[nstages].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[nstages].module = vm;
        stages[nstages].pName = "main";
        ++nstages;
        if (fs) {
            VkShaderModule fm = module_of(fs, nullptr, unwritten, nullptr, 8);
            if (!fm) continue;
            stages[nstages].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[nstages].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[nstages].module = fm;
            stages[nstages].pName = "main";
            ++nstages;
        }

        VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        ci.pNext = &ri;
        ci.stageCount = nstages;
        ci.pStages = stages;
        ci.pVertexInputState = eds3.vertex_input ? nullptr : &vi;
        ci.pInputAssemblyState = &ia;
        ci.pViewportState = &vp;
        ci.pRasterizationState = &rs;
        ci.pMultisampleState = &ms;
        ci.pDepthStencilState = &ds;
        ci.pColorBlendState = &cb;
        ci.pDynamicState = &dy;
        ci.layout = layout.layout;

        if (libs.prepare_shader_prewarm(ci, specs)) {
            for (auto& spec : specs) {
                pool.enqueue_spec(std::move(spec));
            }
        }
    }
}

}  // namespace

void gpl_prewarm_enqueue_program(const std::vector<const ShaderInfo*>& stages) {
    const ShaderInfo* vs = nullptr;
    const ShaderInfo* fs = nullptr;
    for (const ShaderInfo* s : stages) {
        if (!s || !s->usable) continue;
        if (s->stage == ShaderStage::Vertex) vs = s;
        else if (s->stage == ShaderStage::Fragment) fs = s;
    }
    if (!vs) return;
    auto& pool = gpl_prewarm_pool();
    std::lock_guard lk(pool.prog_mu);
    if (pool.seen_progs.insert({vs, fs}).second) {
        pool.pending_progs.emplace_back(vs, fs);
    }
}

void gpl_prewarm_shutdown() {
    gpl_prewarm_pool().shutdown();
}

// PATCH-CULL-TRACE: the one cull / front-face rule (nvn_pipeline.h), and its recorder. Splitting the rule out of
// graphics_pipeline lets the recorder report the values the pipeline actually got, instead of recomputing the rule in
// a second place that could only ever agree with itself.
CullDecision cull_decision(const PipelineKey& key) {
    static const bool no_cull = std::getenv("NX_NO_CULL") != nullptr;
    static const bool flip_winding = std::getenv("NX_FLIP_WINDING") != nullptr;
    static const bool inert_depth_nocull = std::getenv("NX_NO_INERT_DEPTH_NOCULL") == nullptr;
    CullDecision d;
    d.depth_attached = key.depth_format != VK_FORMAT_UNDEFINED;
    d.depth_used = key.depth.depth_test || key.depth.depth_write || key.depth.stencil_test;
    d.cull_2d = !d.depth_attached || (inert_depth_nocull && !d.depth_used);
    d.cull_mode = (no_cull || d.cull_2d) ? VK_CULL_MODE_NONE : vk_cull(key.polygon.cull);
    // A depth attachment does not change the guest's winding. Flipping only depth-backed
    // draws rejects PlayerMake's mask producer and renders the back sides of its models.
    bool front_ccw = key.polygon.front != 0;
    if (flip_winding) front_ccw = !front_ccw;
    d.front_face = front_ccw ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    return d;
}

// NX_CULL_TRACE=<from>[:<to>] plus NX_CULL_TRACE_TARGET=<hex NVNtexture*>: one line per distinct decision per frame
// for that frame's draws into that colour target. Frame-gated per CALL, never in a static initialiser: a latched
// value is trap #20 (a run that starts at frame 0 would record nothing at the news). The gate compares presented
// frames, as NX_MASK_LOG_FROM/TO does.
void trace_cull_decision(uint64_t frame, uint64_t pass, uint64_t colour, const char* vs, const char* fs,
                         const PipelineKey& key) {
    static const char* const e = std::getenv("NX_CULL_TRACE");  // the pointer is stable for the process (as elsewhere)
    if (!e || !*e) return;
    char* end = nullptr;
    const uint64_t from = std::strtoull(e, &end, 10);
    const uint64_t to = *end == ':' ? std::strtoull(end + 1, nullptr, 10) : ~0ull;
    if (frame < from || frame > to) return;
    static const uint64_t want = [] {
        const char* w = std::getenv("NX_CULL_TRACE_TARGET");
        return w ? std::strtoull(w, nullptr, 16) : 0ull;
    }();
    if (want && colour != want) return;
    const CullDecision d = cull_decision(key);
    // One line per (frame, decision) combination: the studio is re-begun ~350 times a frame, and a line per draw
    // would bury the answer. The key below is every input and output of the decision.
    const uint64_t sig = (uint64_t(d.depth_attached) << 0) | (uint64_t(d.depth_used) << 1) |
                         (uint64_t(d.cull_2d) << 2) | (uint64_t(d.cull_mode) << 3) | (uint64_t(d.front_face) << 7) |
                         (uint64_t(key.depth.depth_test) << 9) | (uint64_t(key.depth.depth_write) << 10) |
                         (uint64_t(key.depth.stencil_test) << 11) | (uint64_t(key.polygon.cull) << 12) |
                         (uint64_t(key.polygon.front) << 14);
    static uint64_t last_frame = ~0ull, last_sig = ~0ull;
    if (frame != last_frame) last_frame = frame, last_sig = ~0ull;  // a new frame always reports again
    if (sig == last_sig) return;
    last_sig = sig;
    static uint64_t lines = 0;
    if (++lines > 20000) return;  // a bound, not a policy: the log must stay readable and the run fast
    log("CULL f=%llu p=%llu tgt=%llx vs=%s fs=%s | attached=%d used=%d cull2d=%d mode=%u front=%u | "
        "dtest=%u dwrite=%u stest=%u dcull=%u dfront=%u dfmt=%d",
        (unsigned long long)frame, (unsigned long long)pass, (unsigned long long)colour, vs ? vs : "-", fs ? fs : "-",
        int(d.depth_attached), int(d.depth_used), int(d.cull_2d), d.cull_mode, d.front_face,
        unsigned(key.depth.depth_test), unsigned(key.depth.depth_write), unsigned(key.depth.stencil_test),
        unsigned(key.polygon.cull), unsigned(key.polygon.front), int(key.depth_format));
}

// PATCH-STUDIO-SIG: what the studio's draws actually sample, and what fragment uniforms they read (NX_STUDIO_SIG).
//
// WHY THIS EXISTS. The depth identity between bright and dark news frames excludes GEOMETRY as a side effect. The
// studio passes carry a depth attachment (19712cf60d0) that the depth-only world passes fill with ~318 draws, and
// depth is the rasterised result of the vertex positions - a moved triangle would show in the depth profile, which
// matched band for band. What that leaves is the inputs that change COLOUR but not depth: the fragment uniforms and
// the sampled textures. Neither had ever been measured for the studio's own draws (~350 passes/frame into
// 6a00ffe910); NX_FRAME_SIG hashed uniforms only for the composite shaders.
//
// The concrete mechanism this catches is `textures not ready: N no image` (sampled_ready, above): a binding whose
// texture resolves to nothing gets dummy_view - a black stand-in - so the studio target goes black while the depth
// attachment, which needs no sampled texture, stays perfect. That is the measured signature exactly, and it
// alternates with texture availability rather than with any draw state.
//
// Per frame, for each colour target in NX_STUDIO_SIG_TARGET: a hash of the (vs, fs) pair, of every sampled slot's
// (guest handle, GpuImage*, rendered/uploaded flags, would-be-dummy), and of the fragment uniform contents. One line
// per frame at the end of its submit.
//
// READ THIS BEFORE COMPARING TWO FRAMES: `hash` and `uni` are CONTENT FINGERPRINTS, not stable identities. The news
// animation moves every frame, so two ordinary frames differ in both even when nothing about the defect changed. A
// bare bright-vs-dark mismatch therefore proves NOTHING.
//   The sound comparison is a difference-of-differences with a WITHIN-CLASS control, the same discipline that made
//   the depth result decisive:
//       within-class spread (bright vs bright, dark vs dark)   vs   across-class spread (bright vs dark)
//   Only a separation between those two is evidence. The analysers implement this; do not hand-compare two lines.
//
// The slot table is published for EVERY frame (the first draw of the frame at worst), not only when a stand-in
// exists: on run studio1, 11,865 of 13,385 summary lines printed slots=0 because the table used to require a dummy,
// so a healthy frame could never show what it sampled.

namespace {

struct StudioSlot {
    uint64_t texture = 0;
    uint64_t image = 0;
    uint32_t rendered = 0, uploaded = 0, dummy = 0;
};

struct StudioSig {
    uint64_t frame = ~0ull;
    uint64_t target = 0;  // the colour target this frame's signature describes
    uint64_t hash = 0;          // everything below, mixed
    uint64_t draws = 0;         // studio draws seen this frame
    uint64_t uniform_hash = 0;
    // Per-frame totals (accumulated over every draw of this target, so a dummy in ANY draw shows up here).
    uint64_t dummy_slots = 0, no_image = 0, not_ready = 0;
    // The published table is the draw with the most dummies (first on a tie), not the last draw: 6a00ffe910 is
    // re-begun ~350 times a frame and the last draw would hide a stand-in in any of the other 349.
    uint64_t shown_dummies = 0;
    bool published = false;  // a table is always published (the first draw of the frame at worst)
    std::string vs, fs;
    std::vector<StudioSlot> slots;
};
// One signature per colour target. A single shared one was reset by whichever target drew last, and the studio and
// the composite alternate within a frame (the studio is re-begun ~350 times), so their totals wiped each other.
std::map<uint64_t, StudioSig> g_studio_sigs;

uint64_t mix64(uint64_t h, uint64_t v) {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
    return h;
}

// std::hash is deliberately unspecified and differs between standard libraries, so a hash built from it could not be
// compared across builds (or even trusted to be stable between runs). FNV-1a over the bytes instead.
uint64_t hash_str(const char* s) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (; s && *s; s++) h = (h ^ uint64_t(uint8_t(*s))) * 0x100000001b3ull;
    return h;
}

}  // namespace

bool studio_sig_on() {
    static const char* const e = std::getenv("NX_STUDIO_SIG");
    return e && *e;
}

// NX_STUDIO_SIG_TARGET=<hex>[,<hex>...]: the colour targets to watch. Default: the studio target and the composite
// that samples it, because a frame can lose its content at EITHER step (measured: 6488's studio is bright while its
// composite is already 81.87% dark, and the presented viewport then tracks the composite).
static bool studio_sig_target(uint64_t colour) {
    static const std::vector<uint64_t> t = [] {
        std::vector<uint64_t> v;
        const char* e = std::getenv("NX_STUDIO_SIG_TARGET");
        if (!e || !*e) {
            v.push_back(0x6a00ffe910ull);  // the studio
            v.push_back(0x6a00ffea80ull);  // the composite that samples it
            return v;
        }
        while (*e) {
            char* end = nullptr;
            const uint64_t n = std::strtoull(e, &end, 16);
            if (end == e) break;
            v.push_back(n);
            e = *end == ',' ? end + 1 : end;
        }
        return v;
    }();
    for (uint64_t n : t)
        if (n == colour) return true;
    return false;
}

// Whether sampled_view would hand back the dummy for this texture. This re-derives sampled_ready's decision instead
// of calling it: sampled_ready() increments the g_not_ready counters that its own summary line reports, so calling
// it from here would corrupt another instrument's numbers.
static bool studio_slot_not_ready(uint64_t texture) {
    Texture* t = get<Texture>(texture);
    if (!t || !t->image) return true;                                // no image: the dummy
    if (t->dirty && !t->image->rendered) return true;                // an upload is pending
    if (t->has_writes.load(std::memory_order_acquire)) return true;  // texel writes are pending
    const GpuImage& img = *t->image;
    return img.rendered ? img.layout != VK_IMAGE_LAYOUT_GENERAL
                        : !(img.uploaded && img.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static void studio_sig_log_one(uint64_t frame, StudioSig& s);

// Called per studio draw, where the resolved bindings and the uniform ranges are both known (nvn_draw.cpp).
// Frame-gated per CALL: a static initialiser would latch the frame (trap #20).
void studio_sig_note(uint64_t frame, uint64_t colour, const char* vs, const char* fs) {
    if (!studio_sig_on() || !studio_sig_target(colour)) return;
    StudioSig& s = g_studio_sigs[colour];
    if (s.frame != frame) {
        s = StudioSig{};
        s.frame = frame;
        s.target = colour;
    }
    s.draws++;
    const char* v = vs ? vs : "-";
    const char* f = fs ? fs : "-";
    if (s.vs.empty()) s.vs = v, s.fs = f;
    else if (s.vs != v || s.fs != f) s.vs = "MIXED", s.fs = "MIXED";
    uint64_t h = mix64(s.hash, hash_str(v));
    h = mix64(h, hash_str(f));
    // Sampled slots: exactly what the fragment shader will read.
    const replay::DrawTextures& t = replay::g_textures;
    std::vector<StudioSlot> row;  // this draw's table; published below only if it is the worst of the frame
    uint64_t row_dummies = 0;
    for (size_t k = 0; k < t.bindings.size(); k++) {
        const replay::ResolvedTexture r = k < t.resolved.size() ? t.resolved[k] : replay::ResolvedTexture{};
        StudioSlot slot;
        slot.texture = r.texture;
        GpuImage* img = r.texture ? image_of(r.texture) : nullptr;
        if (img) {
            slot.image = reinterpret_cast<uint64_t>(img);
            slot.rendered = img->rendered ? 1 : 0;
            slot.uploaded = img->uploaded ? 1 : 0;
        }
        // build_sets takes dummy_view when the binding resolved no texture; sampled_view takes it when the image is
        // not ready. Both composite as the same stand-in, so both are counted.
        const bool no_tex = slot.texture == 0;
        const bool not_ready = !no_tex && studio_slot_not_ready(slot.texture);
        slot.dummy = (no_tex || !img || not_ready) ? 1 : 0;
        if (no_tex) s.no_image++;
        else if (not_ready) s.not_ready++;
        if (slot.dummy) s.dummy_slots++, row_dummies++;
        h = mix64(h, slot.texture);
        h = mix64(h, slot.image);
        h = mix64(h, uint64_t(slot.rendered) | uint64_t(slot.uploaded) << 1 | uint64_t(slot.dummy) << 2);
        row.push_back(slot);
    }
    // Publish the WORST draw's table, but always publish one: `!s.published` takes the first row of the frame
    // whatever its dummy count, so a healthy frame still shows what its draws sampled. Without that, a frame with no
    // stand-ins published slots=0 and the table -- the only place a bright/dark texture difference could be seen --
    // was never printed (measured: 11,865 of 13,385 summary lines on run studio1).
    if (!s.published || row_dummies > s.shown_dummies) {
        s.published = true;
        s.shown_dummies = row_dummies;
        s.slots = std::move(row);
    }
    // Fragment uniforms. `uni` is built ONLY from these blocks, so it answers "did the uniforms change" without
    // also moving when a texture or shader did: the analyser keys its two verdicts off exactly that separation.
    uint64_t uh_row = 0;
    for (uint32_t b = 0; b < 18; b++) {
        const replay::Range& u = replay::g_state.uniforms[1][b];
        if (!u.address || !u.size) continue;
        uint64_t uh = 0;
        // Bounded per block: the head plus the size. A change past the first 1 KB that leaves the size alone would be
        // missed, which is stated rather than hidden; it keeps 350 draws x 18 blocks per frame affordable.
        if (const uint8_t* p = replay::guest_bytes(u.address))
            for (uint64_t i = 0; i < u.size && i < 1024; i++) uh = mix64(uh, p[i]);
        uh = mix64(uh, u.size);
        uh_row = mix64(uh_row, uh);
        h = mix64(h, uh);  // the combined signature still covers uniforms too
    }
    s.uniform_hash = mix64(s.uniform_hash, uh_row);
    s.hash = h;
}

// One line per frame, at the end of its submit (nvn_draw.cpp draw_end_frame).
void studio_sig_log(uint64_t frame) {
    if (!studio_sig_on()) return;
    for (auto& entry : g_studio_sigs) studio_sig_log_one(frame, entry.second);
}

// One target's lines for one frame.
static void studio_sig_log_one(uint64_t frame, StudioSig& s) {
    if (s.frame != frame || !s.draws) return;
    log("STUDIO f=%llu tgt=%llx draws=%llu hash=%016llx uni=%016llx vs=%s fs=%s", (unsigned long long)frame,
        (unsigned long long)s.target, (unsigned long long)s.draws, (unsigned long long)s.hash,
        (unsigned long long)s.uniform_hash, s.vs.c_str(), s.fs.c_str());
    // dummy/noimage/notready are TOTALS over every draw of this target this frame; `slots` is the one draw whose
    // table is printed below (the worst of the frame, i.e. the one that sampled the most stand-ins).
    log("STUDIO f=%llu tgt=%llx slots=%zu shown_dummy=%llu dummy=%llu noimage=%llu notready=%llu",
        (unsigned long long)frame, (unsigned long long)s.target, s.slots.size(),
        (unsigned long long)s.shown_dummies, (unsigned long long)s.dummy_slots, (unsigned long long)s.no_image,
        (unsigned long long)s.not_ready);
    // Slot detail, so a difference names the slot instead of only the hash.
    for (size_t k = 0; k < s.slots.size() && k < 32; k++) {
        const StudioSlot& sl = s.slots[k];
        log("STUDIO f=%llu tgt=%llx slot=%zu tex=%llx img=%llx rendered=%u uploaded=%u dummy=%u",
            (unsigned long long)frame, (unsigned long long)s.target, k, (unsigned long long)sl.texture,
            (unsigned long long)sl.image, sl.rendered, sl.uploaded, sl.dummy);
    }
}


static auto& pipeline_key_memo(){
    static PipelineKeyMemo<PipelineKey,ByteKey<sizeof(PipelineKey)>,ByteKeyHash> memo;
    return memo;
}

size_t pipeline_capacity() {
    static const size_t cap = [] {
        const char* e = std::getenv("NX_PIPE_CAP");
        return e ? size_t(std::strtoul(e, nullptr, 10)) : size_t(2048);
    }();
    return cap;
}

static VkPipelineDepthStencilStateCreateInfo pipeline_depth_state(const PipelineKey& key){
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    const bool has_depth=key.depth_format!=VK_FORMAT_UNDEFINED;
    ds.depthTestEnable=has_depth&&key.depth.depth_test;
    ds.depthWriteEnable=has_depth&&key.depth.depth_write;
    ds.depthCompareOp=vk_compare(key.depth.depth_func);
#if defined(__APPLE__)
    if(key.depth.depth_func==3&&!key.depth.depth_write){
        static const bool equal_always=std::getenv("NX_EQUAL_ALWAYS")!=nullptr;
        ds.depthCompareOp=equal_always?VK_COMPARE_OP_ALWAYS:VK_COMPARE_OP_LESS_OR_EQUAL;
    }
#endif
    static const bool no_stencil=std::getenv("NX_NO_STENCIL")!=nullptr;
    ds.stencilTestEnable=has_depth&&key.depth.stencil_test&&!no_stencil;
    VkStencilOpState* faces[]={&ds.front,&ds.back};
    for(unsigned face=0;face<2;++face){
        auto& state=*faces[face];
        state.failOp=vk_stencil_op(key.depth.stencil_fail[face]);
        state.depthFailOp=vk_stencil_op(key.depth.depth_fail[face]);
        state.passOp=vk_stencil_op(key.depth.depth_pass[face]);
        state.compareOp=vk_compare(key.depth.stencil_func[face]);
        state.compareMask=state.writeMask=0xff;
    }
    return ds;
}
static VkBool32 pipeline_depth_bias(const PipelineKey& key){
    const uint32_t offset_bit=key.polygon.mode<=2?1u<<key.polygon.mode:4u;
    return (key.polygon.offset_enables&offset_bit)||equal_slack_pass(key.depth)?VK_TRUE:VK_FALSE;
}
void graphics_dynamic_state(VkCommandBuffer cb,const PipelineKey& key,PipelineDynamicState& bound){
    if(!vk_dynamic_pipeline_state())return;
    const auto cull=cull_decision(key);
    const auto ds=pipeline_depth_state(key);
    const uint32_t values[]={cull.cull_mode,uint32_t(cull.front_face),pipeline_depth_bias(key),
        ds.depthTestEnable,ds.depthWriteEnable,uint32_t(ds.depthCompareOp),ds.depthBoundsTestEnable,ds.stencilTestEnable,
        uint32_t(ds.front.failOp),uint32_t(ds.front.passOp),uint32_t(ds.front.depthFailOp),uint32_t(ds.front.compareOp),
        uint32_t(ds.back.failOp),uint32_t(ds.back.passOp),uint32_t(ds.back.depthFailOp),uint32_t(ds.back.compareOp)};
    const auto changed=[&](unsigned first,unsigned count=1){
        return !bound.valid||std::memcmp(bound.values+first,values+first,count*sizeof(uint32_t))!=0;
    };
    if(changed(0))dynamic_commands.cull(cb,cull.cull_mode);
    if(changed(1))dynamic_commands.front(cb,cull.front_face);
    if(changed(2))dynamic_commands.depth_bias(cb,values[2]);
    if(changed(3))dynamic_commands.depth_test(cb,ds.depthTestEnable);
    if(changed(4))dynamic_commands.depth_write(cb,ds.depthWriteEnable);
    if(changed(5))dynamic_commands.depth_compare(cb,ds.depthCompareOp);
    if(changed(6))dynamic_commands.depth_bounds(cb,ds.depthBoundsTestEnable);
    if(changed(7))dynamic_commands.stencil_test(cb,ds.stencilTestEnable);
    if(changed(8,4))dynamic_commands.stencil_op(cb,VK_STENCIL_FACE_FRONT_BIT,ds.front.failOp,ds.front.passOp,ds.front.depthFailOp,ds.front.compareOp);
    if(changed(12,4))dynamic_commands.stencil_op(cb,VK_STENCIL_FACE_BACK_BIT,ds.back.failOp,ds.back.passOp,ds.back.depthFailOp,ds.back.compareOp);
    std::memcpy(bound.values,values,sizeof values);
    bound.valid=true;
}

bool graphics_dynamic_state_capture(const PipelineKey& key, uint32_t out_values[16]) {
    if (!vk_dynamic_pipeline_state()) return false;
    const auto cull = cull_decision(key);
    const auto ds = pipeline_depth_state(key);
    const uint32_t values[16] = {
        cull.cull_mode, uint32_t(cull.front_face), pipeline_depth_bias(key),
        ds.depthTestEnable, ds.depthWriteEnable, uint32_t(ds.depthCompareOp), ds.depthBoundsTestEnable, ds.stencilTestEnable,
        uint32_t(ds.front.failOp), uint32_t(ds.front.passOp), uint32_t(ds.front.depthFailOp), uint32_t(ds.front.compareOp),
        uint32_t(ds.back.failOp), uint32_t(ds.back.passOp), uint32_t(ds.back.depthFailOp), uint32_t(ds.back.compareOp)};
    std::memcpy(out_values, values, sizeof(values));
    return true;
}

// [FAST6-EDS3] Shared helper for blend equation / write mask / vertex input 2EXT.
static VkColorBlendEquationEXT make_blend_eq(const BlendTarget& b, bool ufloat) {
    auto factor = [ufloat](uint32_t f) {
        VkBlendFactor v = vk_blend_factor(f);
        if (!ufloat) return v;
        return v == VK_BLEND_FACTOR_DST_ALPHA             ? VK_BLEND_FACTOR_ONE
               : v == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA ? VK_BLEND_FACTOR_ZERO
               : v == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE  ? VK_BLEND_FACTOR_ZERO
                                                          : v;
    };
    VkColorBlendEquationEXT eq{};
    eq.srcColorBlendFactor = factor(b.src_rgb);
    eq.dstColorBlendFactor = factor(b.dst_rgb);
    eq.colorBlendOp = vk_blend_op(b.eq_rgb);
    eq.srcAlphaBlendFactor = factor(b.src_a);
    eq.dstAlphaBlendFactor = factor(b.dst_a);
    eq.alphaBlendOp = vk_blend_op(b.eq_a);
    return eq;
}

static int eds3_mask_force() {
    static const int mask_force = [] {
        const char* e = std::getenv("NX_MASK_FORCE");
        return e ? int(std::strtol(e, nullptr, 16)) : -1;
    }();
    return mask_force;
}

static bool eds3_no_a2c() {
    static const bool no_a2c = std::getenv("NX_NO_ALPHA_TO_COVERAGE") != nullptr;
    return no_a2c;
}

bool graphics_eds3_capture(const PipelineKey& key, Fast6Eds3Captured& out) {
    const Fast6Eds3State& eds3 = fast6_eds3();
    const uint32_t bits = eds3.feature_bits();
    out.bits = bits;
    if (!bits) return false;
    if (eds3.polygon_mode) {
        out.polygon_mode = key.polygon.mode == 0 ? VK_POLYGON_MODE_POINT
                         : key.polygon.mode == 1 ? VK_POLYGON_MODE_LINE
                                                 : VK_POLYGON_MODE_FILL;
    }
    if (eds3.depth_clamp_enable) {
        out.depth_clamp = key.depth_clamp && vk_features().depthClamp ? VK_TRUE : VK_FALSE;
    }
    if (eds3.alpha_to_coverage_enable) {
        out.alpha_to_coverage = key.alpha_to_coverage && !eds3_no_a2c() ? VK_TRUE : VK_FALSE;
    }
    out.color_count = key.color_count > 8 ? 8u : key.color_count;
    if (out.color_count > 0 && (eds3.color_blend_enable || eds3.color_blend_equation || eds3.color_write_mask)) {
        const int mf = eds3_mask_force();
        for (uint32_t k = 0; k < out.color_count; ++k) {
            if (eds3.color_blend_enable) {
                out.blend_enable[k] = key.color.blend_enable[k] ? VK_TRUE : VK_FALSE;
            }
            if (eds3.color_blend_equation) {
                const bool ufloat = ((key.ufloat_colors >> k) & 1u) && !ufloat_raw();
                out.blend_eq[k] = make_blend_eq(key.blend[k], ufloat);
            }
            if (eds3.color_write_mask) {
                out.color_mask[k] = mf >= 0 ? VkColorComponentFlags(mf & 0xF) : (key.mask.mask[k] & 0xF);
            }
        }
    }
    if (eds3.vertex_input) {
        uint32_t nbind = 0, nattr = 0;
        bool streams_used[16] = {}, zero_used = false;
        if (key.vs) {
            for (const ShaderIo& in : key.vs->refl.inputs) {
                if (nattr >= 16) break;
                VkVertexInputAttributeDescription2EXT a{VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT};
                a.location = in.location;
                a.binding = 15;
                a.format = VK_FORMAT_R32G32B32A32_SFLOAT;
                a.offset = 0;
                if (in.location < key.attrib_count) {
                    const VertexAttrib& va = key.attribs[in.location];
                    const VkFormat f = vk_vertex_format(va.format);
                    if (f != VK_FORMAT_UNDEFINED && va.stream < 15) {
                        a.binding = va.stream;
                        a.format = f;
                        a.offset = va.offset;
                        streams_used[va.stream] = true;
                    }
                }
                if (a.binding == 15) zero_used = true;
                out.vi_attrs[nattr++] = a;
            }
        }
        for (uint32_t s = 0; s < 15; ++s) {
            if (streams_used[s] && nbind < 16) {
                const VertexStream& vs = key.streams[s];
                VkVertexInputBindingDescription2EXT b{VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT};
                b.binding = s;
                b.stride = vs.stride;
                b.inputRate = vs.divisor ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
                b.divisor = 1;  // matches existing VkPipelineVertexInputState behavior; VUID-06226/06227
                out.vi_binds[nbind++] = b;
            }
        }
        if (zero_used && nbind < 16) {
            VkVertexInputBindingDescription2EXT b{VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT};
            b.binding = 15;
            b.stride = 0;
            b.inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
            b.divisor = 1;
            out.vi_binds[nbind++] = b;
        }
        out.vi_bind_count = nbind;
        out.vi_attr_count = nattr;
    }
    return true;
}

uint32_t g_eds3_dirty_mask = EDS3_DIRTY_ALL;

void graphics_eds3_state(VkCommandBuffer cb, const PipelineKey& key, Fast6Eds3Bound& bound) {
    const Fast6Eds3State& eds3 = fast6_eds3();
    if (!eds3.feature_bits()) return;
    uint32_t dirty = bound.dirty_mask | g_eds3_dirty_mask;
    if (bound.last_vs != key.vs) dirty |= EDS3_DIRTY_VI;
    if (bound.last_color_count != key.color_count || bound.last_ufloat_colors != key.ufloat_colors)
        dirty |= EDS3_DIRTY_BLEND;
    if (dirty == 0) return;

    if (dirty & EDS3_DIRTY_POLY) {
        if (eds3.polygon_mode && eds3.cmd_set_polygon_mode) {
            const uint32_t pm = key.polygon.mode == 0 ? VK_POLYGON_MODE_POINT
                              : key.polygon.mode == 1 ? VK_POLYGON_MODE_LINE
                                                      : VK_POLYGON_MODE_FILL;
            if (!bound.polygon_mode_valid || bound.polygon_mode != pm) {
                eds3.cmd_set_polygon_mode(cb, VkPolygonMode(pm));
                bound.polygon_mode = pm;
                bound.polygon_mode_valid = true;
            }
        }
        if (eds3.depth_clamp_enable && eds3.cmd_set_depth_clamp_enable) {
            const VkBool32 dc = key.depth_clamp && vk_features().depthClamp ? VK_TRUE : VK_FALSE;
            if (!bound.depth_clamp_valid || bound.depth_clamp != dc) {
                eds3.cmd_set_depth_clamp_enable(cb, dc);
                bound.depth_clamp = dc;
                bound.depth_clamp_valid = true;
            }
        }
    }

    if (dirty & EDS3_DIRTY_A2C) {
        if (eds3.alpha_to_coverage_enable && eds3.cmd_set_alpha_to_coverage_enable) {
            const VkBool32 a2c = key.alpha_to_coverage && !eds3_no_a2c() ? VK_TRUE : VK_FALSE;
            if (!bound.alpha_to_coverage_valid || bound.alpha_to_coverage != a2c) {
                eds3.cmd_set_alpha_to_coverage_enable(cb, a2c);
                bound.alpha_to_coverage = a2c;
                bound.alpha_to_coverage_valid = true;
            }
        }
    }

    if (dirty & EDS3_DIRTY_BLEND) {
        const uint32_t color_count = key.color_count > 8 ? 8u : key.color_count;
        if (color_count > 0) {
            if (eds3.color_blend_enable && eds3.cmd_set_color_blend_enable) {
                VkBool32 be[8]{};
                for (uint32_t k = 0; k < color_count; ++k)
                    be[k] = key.color.blend_enable[k] ? VK_TRUE : VK_FALSE;
                if (!bound.blend_enable_valid || bound.blend_enable_count != color_count ||
                    std::memcmp(bound.blend_enable, be, color_count * sizeof(VkBool32)) != 0) {
                    eds3.cmd_set_color_blend_enable(cb, 0, color_count, be);
                    bound.blend_enable_count = color_count;
                    std::memcpy(bound.blend_enable, be, color_count * sizeof(VkBool32));
                    bound.blend_enable_valid = true;
                }
            }
            if (eds3.color_blend_equation && eds3.cmd_set_color_blend_equation) {
                VkColorBlendEquationEXT eq[8]{};
                for (uint32_t k = 0; k < color_count; ++k) {
                    const bool ufloat = ((key.ufloat_colors >> k) & 1u) && !ufloat_raw();
                    eq[k] = make_blend_eq(key.blend[k], ufloat);
                }
                if (!bound.blend_eq_valid || bound.blend_eq_count != color_count ||
                    std::memcmp(bound.blend_eq, eq, color_count * sizeof(VkColorBlendEquationEXT)) != 0) {
                    eds3.cmd_set_color_blend_equation(cb, 0, color_count, eq);
                    bound.blend_eq_count = color_count;
                    std::memcpy(bound.blend_eq, eq, color_count * sizeof(VkColorBlendEquationEXT));
                    bound.blend_eq_valid = true;
                }
            }
            if (eds3.color_write_mask && eds3.cmd_set_color_write_mask) {
                const int mf = eds3_mask_force();
                VkColorComponentFlags cm[8]{};
                for (uint32_t k = 0; k < color_count; ++k)
                    cm[k] = mf >= 0 ? VkColorComponentFlags(mf & 0xF) : (key.mask.mask[k] & 0xF);
                if (!bound.color_mask_valid || bound.color_mask_count != color_count ||
                    std::memcmp(bound.color_mask, cm, color_count * sizeof(VkColorComponentFlags)) != 0) {
                    eds3.cmd_set_color_write_mask(cb, 0, color_count, cm);
                    bound.color_mask_count = color_count;
                    std::memcpy(bound.color_mask, cm, color_count * sizeof(VkColorComponentFlags));
                    bound.color_mask_valid = true;
                }
            }
        }
    }

    if ((dirty & EDS3_DIRTY_VI) && eds3.vertex_input && eds3.cmd_set_vertex_input) {
        uint32_t nbind = 0, nattr = 0;
        bool streams_used[16] = {}, zero_used = false;
        VkVertexInputBindingDescription2EXT vi_binds[16]{};
        VkVertexInputAttributeDescription2EXT vi_attrs[16]{};
        if (key.vs) {
            for (const ShaderIo& in : key.vs->refl.inputs) {
                if (nattr >= 16) break;
                VkVertexInputAttributeDescription2EXT a{VK_STRUCTURE_TYPE_VERTEX_INPUT_ATTRIBUTE_DESCRIPTION_2_EXT};
                a.location = in.location;
                a.binding = 15;
                a.format = VK_FORMAT_R32G32B32A32_SFLOAT;
                a.offset = 0;
                if (in.location < key.attrib_count) {
                    const VertexAttrib& va = key.attribs[in.location];
                    const VkFormat f = vk_vertex_format(va.format);
                    if (f != VK_FORMAT_UNDEFINED && va.stream < 15) {
                        a.binding = va.stream;
                        a.format = f;
                        a.offset = va.offset;
                        streams_used[va.stream] = true;
                    }
                }
                if (a.binding == 15) zero_used = true;
                vi_attrs[nattr++] = a;
            }
        }
        for (uint32_t s = 0; s < 15; ++s) {
            if (streams_used[s] && nbind < 16) {
                const VertexStream& vs = key.streams[s];
                VkVertexInputBindingDescription2EXT b{VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT};
                b.binding = s;
                b.stride = vs.stride;
                b.inputRate = vs.divisor ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
                b.divisor = 1;  // matches existing VkPipelineVertexInputState behavior; VUID-06226/06227
                vi_binds[nbind++] = b;
            }
        }
        if (zero_used && nbind < 16) {
            VkVertexInputBindingDescription2EXT b{VK_STRUCTURE_TYPE_VERTEX_INPUT_BINDING_DESCRIPTION_2_EXT};
            b.binding = 15;
            b.stride = 0;
            b.inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;
            b.divisor = 1;
            vi_binds[nbind++] = b;
        }
        const bool same = bound.vertex_input_valid &&
                          bound.vi_bind_count == nbind &&
                          bound.vi_attr_count == nattr &&
                          (nbind == 0 ||
                           std::memcmp(bound.vi_binds, vi_binds,
                                       nbind * sizeof(VkVertexInputBindingDescription2EXT)) == 0) &&
                          (nattr == 0 ||
                           std::memcmp(bound.vi_attrs, vi_attrs,
                                       nattr * sizeof(VkVertexInputAttributeDescription2EXT)) == 0);
        if (!same) {
            eds3.cmd_set_vertex_input(cb, nbind, nbind ? vi_binds : nullptr,
                                      nattr, nattr ? vi_attrs : nullptr);
            bound.vi_bind_count = nbind;
            bound.vi_attr_count = nattr;
            if (nbind) std::memcpy(bound.vi_binds, vi_binds, nbind * sizeof(VkVertexInputBindingDescription2EXT));
            if (nattr) std::memcpy(bound.vi_attrs, vi_attrs, nattr * sizeof(VkVertexInputAttributeDescription2EXT));
            bound.vertex_input_valid = true;
        }
    }

    g_eds3_dirty_mask = 0;
    bound.dirty_mask = 0;
    bound.last_vs = key.vs;
    bound.last_color_count = key.color_count;
    bound.last_ufloat_colors = key.ufloat_colors;
}

VkPipeline graphics_pipeline(const PipelineKey& incoming, const ProgramLayout& layout) {
    CpuReplayScope cpu_scope(CpuReplayStage::Pipelines);
    const auto* vertex=resident_pipeline_shader(incoming.vs);
    const auto* fragment=resident_pipeline_shader(incoming.fs);
    std::optional<PipelineKey> resolved;
    if(vertex!=incoming.vs||fragment!=incoming.fs){
        resolved=incoming;resolved->vs=vertex;resolved->fs=fragment;
    }
    const PipelineKey& key=resolved?*resolved:incoming;
    // By the key's bytes, but hashed (nvn_pipeline.h) instead of a ~700-byte std::string built and compared down a
    // tree per draw; and the last entry first: consecutive draws mostly share their state.
    using Key = ByteKey<sizeof(PipelineKey)>;
    // A bounded LRU retains frequently used plaza/ink pipelines across less common draws.
    // Retired pipelines still follow the existing in-flight-submit grace period below.
    static const size_t cap = pipeline_capacity();
    static PipelineLru<Key,VkPipeline,ByteKeyHash> cache(cap);
    static uint64_t evicted = 0;
    static const bool diff_env = std::getenv("NX_PIPE_DIFF") != nullptr;
    struct FastEds3Key {
        const ShaderInfo* vs = nullptr;
        const ShaderInfo* fs = nullptr;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        uint32_t topology = 0;
        uint32_t color_count = 0;
        VkFormat depth_format = VK_FORMAT_UNDEFINED;
        uint32_t alpha_test = 0;
        uint32_t int_kinds_packed = 0;
        VkFormat color_formats[8]{};
        bool operator==(const FastEds3Key& o) const { return std::memcmp(this, &o, sizeof(*this)) == 0; }
    };
    struct FastEds3Slot {
        uint64_t evicted_gen = UINT64_MAX;
        FastEds3Key key{};
        VkPipeline pipe = VK_NULL_HANDLE;
    };
    static constexpr size_t kFastEds3Slots = 4096;
    static FastEds3Slot fast_eds3_cache[kFastEds3Slots];
    const bool use_fast_eds3 = !diff_env && vk_dynamic_pipeline_state() && fast6_eds3().feature_bits() == 0x7Fu;
    FastEds3Key fast_key{};
    uint32_t fast_idx = 0;
    if (use_fast_eds3) {
        fast_key.vs = key.vs;
        fast_key.fs = key.fs;
        fast_key.layout = layout.layout;
        fast_key.topology = key.topology;
        fast_key.color_count = key.color_count;
        fast_key.depth_format = key.depth_format;
        const uint32_t af = alpha_function(key.color.alpha_test);
        fast_key.alpha_test = (af == 8) ? 0u : af;
        if (key.vs) {
            uint32_t packed = 0;
            for (const ShaderIo& input : key.vs->refl.inputs) {
                if (input.location < 16 && input.location < key.attrib_count)
                    packed |= (uint32_t(vertex_int_kind(key.attribs[input.location].format)) & 3u) << (input.location * 2);
            }
            fast_key.int_kinds_packed = packed;
        }
        for (uint32_t i = 0; i < key.color_count && i < 8; ++i) fast_key.color_formats[i] = key.color_formats[i];
        uint64_t fh = hash_bytes(reinterpret_cast<const unsigned char*>(&fast_key), sizeof(fast_key));
        fast_idx = uint32_t((fh ^ (fh >> 16)) & (kFastEds3Slots - 1));
        const FastEds3Slot& fs_slot = fast_eds3_cache[fast_idx];
        if (fs_slot.evicted_gen == evicted && fs_slot.pipe != VK_NULL_HANDLE && fs_slot.key == fast_key) {
            if (host_stats_on()) g_host_stats.pipe_hits.fetch_add(1, std::memory_order_relaxed);
            return fs_slot.pipe;
        }
    }
    // PATCH-PIPE-DIFF (NX_PIPE_DIFF): which key field made this draw a new pipeline? On a miss the key is compared
    // with the last key any draw used (not the last miss: between two misses many state changes pass by and the first
    // differing byte says little).
    static const bool diff = std::getenv("NX_PIPE_DIFF") != nullptr;
    static std::vector<uint8_t> prev(sizeof key);
    static std::string prev_vs, prev_fs;
    static bool have_prev = false;
    static uint64_t misses = 0, logs = 0;
    // PATCH-PIPELINE-DIFF-HOT-PATH: shader names are read only inside diagnostic branches.
    const Key k = pipeline_key_memo().get(key,canonical_pipeline_key);
    const auto note_used = [&] {
        if (!diff) return;
        prev.assign(k.b, k.b + sizeof key);
        prev_vs = key.vs ? key.vs->hash : "-";
        prev_fs = key.fs ? key.fs->hash : "-";
        have_prev = true;
    };
    if (const auto* found=cache.find(k)) {
        note_used();
        if (use_fast_eds3 && *found != VK_NULL_HANDLE)
            fast_eds3_cache[fast_idx] = {evicted, fast_key, *found};
        if (host_stats_on()) g_host_stats.pipe_hits.fetch_add(1, std::memory_order_relaxed);
        return *found;
    }
    // PATCH-PIPE-DIFF-BEGIN: the first differing field against the key the previous draw used.
    if (diff) {
        const std::string vs_h = key.vs ? key.vs->hash : "-", fs_h = key.fs ? key.fs->hash : "-";
        struct Field { const char* name; size_t off, elem; };
        static const Field fields[] = {
            {"vs", offsetof(PipelineKey, vs), sizeof(const ShaderInfo*)},
            {"fs", offsetof(PipelineKey, fs), sizeof(const ShaderInfo*)},
            {"topology", offsetof(PipelineKey, topology), sizeof(uint32_t)},
            {"attribs", offsetof(PipelineKey, attribs), sizeof(VertexAttrib)},
            {"streams", offsetof(PipelineKey, streams), sizeof(VertexStream)},
            {"attrib_count", offsetof(PipelineKey, attrib_count), sizeof(uint32_t)},
            {"stream_count", offsetof(PipelineKey, stream_count), sizeof(uint32_t)},
            {"blend", offsetof(PipelineKey, blend), sizeof(BlendTarget)},
            {"color", offsetof(PipelineKey, color), sizeof(ColorStateInfo)},
            {"mask", offsetof(PipelineKey, mask), sizeof(ChannelMaskInfo)},
            {"depth", offsetof(PipelineKey, depth), sizeof(DepthStencilInfo)},
            {"polygon", offsetof(PipelineKey, polygon), sizeof(PolygonInfo)},
            {"color_formats", offsetof(PipelineKey, color_formats), sizeof(VkFormat)},
            {"color_count", offsetof(PipelineKey, color_count), sizeof(uint32_t)},
            {"depth_format", offsetof(PipelineKey, depth_format), sizeof(VkFormat)},
            {"depth_clamp", offsetof(PipelineKey, depth_clamp), sizeof(uint32_t)},
            {"ufloat_colors", offsetof(PipelineKey, ufloat_colors), sizeof(uint32_t)},
            {"alpha_to_coverage", offsetof(PipelineKey, alpha_to_coverage), sizeof(uint32_t)},
        };
        if (have_prev && (logs < 2000 || (misses % 25) == 0) && logs < 4000) {
            size_t first = 0;
            while (first < sizeof key && prev[first] == k.b[first]) first++;
            if (first < sizeof key) {
                const char* name = "?";
                size_t idx = 0;
                for (const Field& f : fields)
                    if (first >= f.off && first < f.off + f.elem) {
                        name = f.name, idx = (first - f.off) / f.elem;
                    }
                uint32_t a = 0, b = 0;  // up to 4 bytes at the difference
                for (size_t i = 0; i < 4 && first + i < sizeof key; i++) a |= uint32_t(prev[first + i]) << (8 * i);
                for (size_t i = 0; i < 4 && first + i < sizeof key; i++) b |= uint32_t(k.b[first + i]) << (8 * i);
                logs++;
                log("PIPEDIFF f=%llu miss=%llu off=%zu %s[%zu] old=%08x new=%08x same_vs=%d same_fs=%d vs=%s fs=%s",
                    (unsigned long long)nx::g_frame.load(), (unsigned long long)misses, first, name, idx, a, b,
                    int(vs_h == prev_vs), int(fs_h == prev_fs), vs_h.c_str(), fs_h.c_str());
            } else if (logs < 4000) {
                logs++;
                log("PIPEREUSE f=%llu miss=%llu: the previous draw's exact key missed (evicted by the cap, or a hash "
                    "collision) vs=%s fs=%s", (unsigned long long)nx::g_frame.load(), (unsigned long long)misses,
                    vs_h.c_str(), fs_h.c_str());
            }
        }
        misses++;
        note_used();
    }
    // PATCH-PIPE-DIFF-END

    VkPipelineShaderStageCreateInfo stages[2]{};
    uint32_t nstages = 0;
    uint8_t int_kinds[16] = {};
    for (uint32_t a = 0; a < key.attrib_count && a < 16; a++) int_kinds[a] = uint8_t(vertex_int_kind(key.attribs[a].format));
    // NX_TRACE_PIPELINES=1: every new pipeline's shaders, and each vertex shader's inputs once.
    static std::set<const ShaderInfo*> logged_vs;
    static const bool trace = std::getenv("NX_TRACE_PIPELINES") != nullptr;
    if (trace) log("nvn/vk: new pipeline vs %s fs %s", key.vs ? key.vs->hash.c_str() : "-", key.fs ? key.fs->hash.c_str() : "-");
    if (trace) {
        std::string l = "  state:";
        char b[256];
        std::snprintf(b, sizeof b, " colors %u", key.color_count), l += b;
        for (uint32_t k = 0; k < 8; k++)
            std::snprintf(b, sizeof b, " f%u=%d", k, int(key.color_formats[k])), l += b;
        std::snprintf(b, sizeof b, " cc %u msk", key.color_count), l += b;
        for (uint32_t k = 0; k < 8; k++) std::snprintf(b, sizeof b, " %x", key.mask.mask[k]), l += b;
        std::snprintf(b, sizeof b, " ben", 0), l += b;
        for (uint32_t k = 0; k < 8; k++) std::snprintf(b, sizeof b, " %u", key.color.blend_enable[k]), l += b;
        std::snprintf(b, sizeof b, " bt", 0), l += b;
        for (uint32_t k = 0; k < 8; k++)
            std::snprintf(b, sizeof b, " %u:%u/%u/%u/%u/%x/%x", key.blend[k].target, key.blend[k].src_rgb,
                          key.blend[k].dst_rgb, key.blend[k].src_a, key.blend[k].dst_a, key.blend[k].eq_rgb,
                          key.blend[k].eq_a), l += b;
        std::snprintf(b, sizeof b, " alpha_test %x logic %x dfmt %d dtest %u dwrite %u dfunc %x stest %u sfunc %x/%x",
                      key.color.alpha_test, key.color.logic_op, int(key.depth_format), key.depth.depth_test,
                      key.depth.depth_write, key.depth.depth_func, key.depth.stencil_test, key.depth.stencil_func[0],
                      key.depth.stencil_func[1]), l += b;
        std::snprintf(b, sizeof b, " poly %u/%u/%u/%u topo %u clamp %u a2c %u uf %x", key.polygon.cull,
                      key.polygon.front, key.polygon.mode, key.polygon.offset_enables, key.topology, key.depth_clamp,
                      key.alpha_to_coverage, key.ufloat_colors), l += b;
        std::snprintf(b, sizeof b, " attribs %u", key.attrib_count), l += b;
        for (uint32_t k = 0; k < key.attrib_count; k++)
            std::snprintf(b, sizeof b, " %u:%x/%u+%u", k, key.attribs[k].format, key.attribs[k].stream,
                          key.attribs[k].offset), l += b;
        std::snprintf(b, sizeof b, " streams %u", key.stream_count), l += b;
        for (uint32_t k = 0; k < key.stream_count; k++)
            std::snprintf(b, sizeof b, " %u:%u/%u", k, key.streams[k].stride, key.streams[k].divisor), l += b;
        log("nvn/vk:%s", l.c_str());
    }
    if (trace && key.vs && logged_vs.insert(key.vs).second) {
        std::string line;
        for (const ShaderIo& in : key.vs->refl.inputs) {
            char b[64];
            const VertexAttrib* va = in.location < key.attrib_count ? &key.attribs[in.location] : nullptr;
            std::snprintf(b, sizeof b, " %u:%x/s%u+%u", in.location, va ? va->format : 0, va ? va->stream : 0,
                          va ? va->offset : 0);
            line += b;
        }
        log("nvn/vk: vs %s inputs (location:format/stream+offset)%s", key.vs->hash.c_str(), line.c_str());
    }
    uint32_t unwritten = unwritten_inputs(key.vs, key.fs);
    uint8_t output_kinds[16] = {};
    for (uint32_t k = 0; k < std::min<uint32_t>(key.color_count, 8); k++)
        output_kinds[k] = uint8_t(integer_format_kind(key.color_formats[k]));
    for (const ShaderInfo* s : {key.vs, key.fs}) {
        if (!s) continue;
        auto& st = stages[nstages++];
        st.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st.stage = VkShaderStageFlagBits(stage_bit(s->stage));
        st.module = module_of(s, s == key.vs ? int_kinds : nullptr, s == key.fs ? unwritten : 0,
                             s == key.fs ? output_kinds : nullptr,
                             s == key.fs ? alpha_function(key.color.alpha_test) : 8);
        st.pName = "main";
    }

    // Vertex input: each shader input location reads the attribute of the same index. Locations with no attribute
    // (or an unknown format) read the default vec4 (0,0,0,1) from binding 15.
    std::vector<VkVertexInputAttributeDescription> attrs;
    std::vector<VkVertexInputBindingDescription> binds;
    bool streams_used[16] = {}, zero_used = false;
    if (key.vs)
        for (const ShaderIo& in : key.vs->refl.inputs) {
            VkVertexInputAttributeDescription a{in.location, 15, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
            if (in.location < key.attrib_count) {
                const VertexAttrib& va = key.attribs[in.location];
                VkFormat f = vk_vertex_format(va.format);
                if (f != VK_FORMAT_UNDEFINED && va.stream < 15) {
                    a.binding = va.stream, a.format = f, a.offset = va.offset;
                    streams_used[va.stream] = true;
                }
            }
            if (a.binding == 15) zero_used = true;
            attrs.push_back(a);
        }
    for (uint32_t s = 0; s < 15; s++)
        if (streams_used[s]) {
            const VertexStream& vs = key.streams[s];
            binds.push_back({s, vs.stride, vs.divisor ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
        }
    if (zero_used) binds.push_back({15, 0, VK_VERTEX_INPUT_RATE_INSTANCE});
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = uint32_t(binds.size());
    vi.pVertexBindingDescriptions = binds.data();
    vi.vertexAttributeDescriptionCount = uint32_t(attrs.size());
    vi.pVertexAttributeDescriptions = attrs.data();

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = vk_topology(key.topology);

    VkPipelineViewportDepthClipControlCreateInfoEXT clip{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT};
    clip.negativeOneToOne = VK_TRUE;  // NVN depth mode 0 (Wonder): clip-space z in -1..1
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    if (vk_depth_clip_control() && !depth_remap()) vp.pNext = &clip;

    // PATCH-CULL-TRACE: the one rule (cull_decision above), shared with the recorder so the two cannot disagree.
    const CullDecision d = cull_decision(key);
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = key.polygon.mode == 0 ? VK_POLYGON_MODE_POINT : key.polygon.mode == 1 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    // The shared cull rule retains the existing 2D/inert-depth exception. Neither an
    // attachment nor an enabled depth test is a reason to invert frontFace; use the
    // guest polygon state, with NX_FLIP_WINDING only as an explicit diagnostic override.
    rs.cullMode = d.cull_mode;
    rs.frontFace = d.front_face;
    rs.lineWidth = 1.0f;
    // SetDepthClamp: clamps instead of clipping at the near and far planes, like depthClampEnable (a device feature;
    // nvn_vk.cpp enables every core feature the GPU has, and MoltenVK has it through Metal's depth clip mode).
    rs.depthClampEnable = key.depth_clamp && vk_features().depthClamp ? VK_TRUE : VK_FALSE;
    // Polygon offset: NVNpolygonOffsetEnable has a bit per polygon mode (POINT 1, LINE 2, FILL 4; modes are POINT 0,
    // LINE 1, FILL 2), and the bit of the mode drawn with decides. Factor, units and clamp are dynamic (SetDepthBias
    // at each draw, nvn_raster.cpp): the game sets them on the command buffer, not in the state object.
    rs.depthBiasEnable = pipeline_depth_bias(key);

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    // BindMultisampleState's alpha to coverage (G7; single-sampled targets: alpha under 0.5 drops the fragment),
    // logged once per pipeline that has it. NX_NO_ALPHA_TO_COVERAGE=1: off, as when it was a stub.
    static const bool no_a2c = std::getenv("NX_NO_ALPHA_TO_COVERAGE") != nullptr;
    ms.alphaToCoverageEnable = key.alpha_to_coverage && !no_a2c ? VK_TRUE : VK_FALSE;
    if (key.alpha_to_coverage)
        log("nvn/vk: alpha to coverage%s: fs %s", no_a2c ? " (off)" : "", key.fs ? key.fs->hash.c_str() : "-");

    auto ds = pipeline_depth_state(key);

    VkPipelineColorBlendAttachmentState att[8]{};
    for (uint32_t k = 0; k < key.color_count; k++) {
        const BlendTarget& b = key.blend[k];
        // An R11G11B10F target's destination alpha is 1 on Maxwell; the RGBA16F image holds what the shader wrote.
        bool ufloat = (key.ufloat_colors >> k & 1) && !ufloat_raw();
        auto factor = [ufloat](uint32_t f) {
            VkBlendFactor v = vk_blend_factor(f);
            if (!ufloat) return v;
            return v == VK_BLEND_FACTOR_DST_ALPHA             ? VK_BLEND_FACTOR_ONE
                   : v == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA ? VK_BLEND_FACTOR_ZERO
                   : v == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE  ? VK_BLEND_FACTOR_ZERO  // min(As, 1 - 1)
                                                              : v;
        };
        att[k].blendEnable = key.color.blend_enable[k] ? VK_TRUE : VK_FALSE;
        att[k].srcColorBlendFactor = factor(b.src_rgb);
        att[k].dstColorBlendFactor = factor(b.dst_rgb);
        att[k].colorBlendOp = vk_blend_op(b.eq_rgb);
        att[k].srcAlphaBlendFactor = factor(b.src_a);
        att[k].dstAlphaBlendFactor = factor(b.dst_a);
        att[k].alphaBlendOp = vk_blend_op(b.eq_a);
        // NX_MASK_FORCE=<hex>: bisecting the channel write mask. The game binds masks of a single channel
        // (R, G, B or A alone) around its single-channel uploads, so a lost restore leaves later draws writing
        // one channel, or none: 0x1 here is what a target that came out red-only implies, and 0xF the healthy value.
        static const int mask_force = [] {
            const char* e = std::getenv("NX_MASK_FORCE");
            return e ? int(std::strtol(e, nullptr, 16)) : -1;
        }();
        att[k].colorWriteMask = mask_force >= 0 ? VkColorComponentFlags(mask_force & 0xF) : (key.mask.mask[k] & 0xF);
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = key.color_count;
    cb.pAttachments = att;

    // Stencil reference and masks and depth bias values come from command-buffer calls (nvn_raster.cpp), so they are
    // dynamic: one pipeline for every value the game uses.
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                            VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
                            VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_DEPTH_BIAS};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = uint32_t(sizeof dyn / sizeof dyn[0]);
    dy.pDynamicStates = dyn;
    if(vk_dynamic_pipeline_state()){
        // [FAST6-EDS3] Includes EDS3 + VK_DYNAMIC_STATE_VERTEX_INPUT_EXT when enabled.
        const Fast6Eds3State& eds3 = fast6_eds3();
        if (eds3.dynamic_state_count) {
            dy.dynamicStateCount = eds3.dynamic_state_count;
            dy.pDynamicStates = eds3.dynamic_states;
        } else {
            dy.dynamicStateCount=uint32_t(std::size(pipeline_dynamic_states));
            dy.pDynamicStates=pipeline_dynamic_states;
        }
    }

    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = key.color_count;
    ri.pColorAttachmentFormats = key.color_formats;
    bool stencil = key.depth_format == VK_FORMAT_D32_SFLOAT_S8_UINT || key.depth_format == VK_FORMAT_S8_UINT;
    ri.depthAttachmentFormat = key.depth_format == VK_FORMAT_S8_UINT ? VK_FORMAT_UNDEFINED : key.depth_format;
    ri.stencilAttachmentFormat = stencil ? key.depth_format : VK_FORMAT_UNDEFINED;

    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.pNext = &ri;
    if (render_pass_objects())  // nvn_renderpass.cpp: compatible with every pass of these formats
        ci.pNext = nullptr, ci.renderPass = compatible_render_pass(key.color_count, key.color_formats, key.depth_format);
    ci.stageCount = nstages;
    ci.pStages = stages;
    ci.pVertexInputState = fast6_eds3().vertex_input ? nullptr : &vi;  // [FAST6-EDS3]
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = layout.layout;
    PipelineFeedbackProbe feedback(pipeline_feedback_on(), nstages); // PATCH-PIPELINE-CREATION-FEEDBACK
    feedback.attach(ci); // keeps the dynamic-rendering or existing extension chain
    VkPipeline p = VK_NULL_HANDLE;
    const uint64_t t0 = plat::monotonic_ns();
    gpl_prewarm_drain_completed();
    auto& libraries = graphics_pipeline_libraries();
    const auto previous_libraries = libraries.stats();
    const auto shared_cache = pipeline_cache();
    const auto library_caches = pipeline_library_caches(shared_cache);
    VkResult made = libraries.create(shared_cache, ci, &p, &library_caches);
    if (made == VK_ERROR_DEVICE_LOST) gpu_hung("graphics pipeline creation");
    if (libraries.stats().failed != previous_libraries.failed)
        log("nvn/vk: pipeline library creation/link failed; using monolithic pipelines for this session");
    if (trace || feedback.enabled) {
        const auto& stats = libraries.stats();
        log("nvn/vk: pipeline libraries: %llu built, %llu reused, %llu linked, %llu fallback, %llu failed; %llu reused after LRU eviction",
            (unsigned long long)stats.built, (unsigned long long)stats.reused, (unsigned long long)stats.linked,
            (unsigned long long)stats.fallback, (unsigned long long)stats.failed, (unsigned long long)stats.retained_reused);
    }
    const uint64_t elapsed = plat::monotonic_ns() - t0;
    note_pipeline_created(elapsed);
    // Slow-build attribution does not require verbose per-pipeline feedback.
    // ponytail: first 128 builds >=5 ms; counters continue after log saturation.
    static unsigned slow_build_logs = 0;
    if(elapsed>=5000000 && slow_build_logs<=128){
        if(slow_build_logs++==128)log("nvn/vk: slow pipeline attribution log limit reached; phase counters continue");
        else{
            const auto& stats=libraries.stats();
            double ms[6]{};unsigned calls[6]{};
            for(unsigned n=0;n<6;++n){
                ms[n]=double(stats.create_ns[n]-previous_libraries.create_ns[n])/1e6;
                calls[n]=unsigned(stats.create_calls[n]-previous_libraries.create_calls[n]);
            }
            const auto valid=[&](unsigned n){return unsigned(stats.feedback_valid[n]-previous_libraries.feedback_valid[n]);};
            const auto hit=[&](unsigned n){return unsigned(stats.feedback_hits[n]-previous_libraries.feedback_hits[n]);};
            const auto driver_ms=[&](unsigned n){return double(stats.feedback_ns[n]-previous_libraries.feedback_ns[n])/1e6;};
            log("PIPEBUILD f=%llu total=%.3fms vi=%.3f/%u pre=%.3f/%u fs=%.3f/%u out=%.3f/%u link=%.3f/%u mono=%.3f/%u reused=%llu result=%d vs=%s fs=%s parallel=%llu pre_cache=%u/%u pre_driver=%.3fms fs_cache=%u/%u fs_driver=%.3fms",
                (unsigned long long)nx::g_frame.load(),double(elapsed)/1e6,
                ms[0],calls[0],ms[1],calls[1],ms[2],calls[2],ms[3],calls[3],ms[4],calls[4],ms[5],calls[5],
                (unsigned long long)(stats.reused-previous_libraries.reused),int(made),
                key.vs?key.vs->hash.c_str():"-",key.fs?key.fs->hash.c_str():"-",
                (unsigned long long)(stats.parallel_pairs-previous_libraries.parallel_pairs),
                hit(1),valid(1),driver_ms(1),hit(2),valid(2),driver_ms(2));
        }
    }
    if (feedback.enabled) {
        Key recipe = k;
        std::memset(recipe.b + offsetof(PipelineKey, vs), 0, sizeof(key.vs));
        std::memset(recipe.b + offsetof(PipelineKey, fs), 0, sizeof(key.fs));
        uint64_t codes[2] = {};
        for (uint32_t stage = 0; stage < nstages && stage < 2; ++stage)
            codes[stage] = feedback_code_hash(stages[stage].module);
        uint64_t signature = hash_bytes(recipe.b, sizeof recipe.b) ^ codes[0] ^ (codes[1] << 1) ^ layout.dynamic;
        report_pipeline_feedback("graphics", feedback, made, elapsed, signature, codes[0], codes[1]);
    }
    if (made != VK_SUCCESS)
        log("nvn/vk: pipeline for %s + %s failed", key.vs ? key.vs->hash.c_str() : "-", key.fs ? key.fs->hash.c_str() : "-");
    else if (g_trace)
        log("nvn/vk: pipeline %zu: %s + %s", cache.size() + 1, key.vs ? key.vs->hash.c_str() : "-", key.fs ? key.fs->hash.c_str() : "-");
    g_pipelines_alive++;  // PATCH-PIPELINE-COUNT
    cache.insert(k,p,[&](VkPipeline retired) {
        g_pipe_dead.emplace_back(nx::g_frame.load(),retired);
        ++evicted;
        if (host_stats_on()) g_host_stats.pipe_evicted.fetch_add(1,std::memory_order_relaxed);
    });
    if (evicted && evicted%500==0)
        log("nvn/vk: pipeline cache at its cap (%zu): %llu evicted, %zu live",cap,(unsigned long long)evicted,cache.size());
    if (use_fast_eds3 && p != VK_NULL_HANDLE)
        fast_eds3_cache[fast_idx] = {evicted, fast_key, p};
    if(p)pipeline_recipe_record(key,layout);
    return p;
}

// ---- sampled textures -------------------------------------------------------------------------------------------------

// Pending nvnTextureWriteTexels regions go to the image (a transfer: outside render passes).
void apply_texel_writes(VkCommandBuffer cb, Texture& t, GpuImage& img, uint64_t texture) {
    // Nothing queued (nearly always): no lock. Every sampled texture of every draw comes here, and taking the
    // registry lock alone also invalidated every thread's get<T> cache each time (docs/nvn/PERF-PLAN.md).
    if (!t.has_writes.load(std::memory_order_acquire)) return;
    std::vector<Texture::TexelWrite> writes;
    {
        std::lock_guard lk(objects_lock());
        writes.swap(t.writes);
        t.has_writes.store(false, std::memory_order_release);
    }
    if (writes.empty()) return;
    invalidate_resolved_texture(texture);
    img.texels = true;
    VkImageLayout back = img.layout;
    bool is3d = img.view_type == VK_IMAGE_VIEW_TYPE_3D;
    for (const auto& w : writes) {
        if (w.level >= img.levels) continue;
        Upload u = upload(w.data.data(), w.data.size(), 16);
        VkBufferImageCopy r{};
        r.bufferOffset = u.offset;
        r.imageSubresource = {img.aspect == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
                                  ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT)
                                  : img.aspect,
                              w.level, is3d ? 0 : std::min(w.z, img.layers - 1), is3d ? 1 : std::min(w.d, img.layers)};
        r.imageOffset = {int32_t(w.x), int32_t(w.y), is3d ? int32_t(w.z) : 0};
        r.imageExtent = {w.w, w.h, is3d ? w.d : 1};
        // Queued regions can overlap. Order each write, not just the batch's first.
        transition(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        p_vkCmdCopyBufferToImage(cb, u.buffer, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    }
    if (back != VK_IMAGE_LAYOUT_UNDEFINED) transition(cb, img, back);
}

void pipeline_begin_submit() {
    g_submit_serial++;
    static uint64_t last_key_report=0;
    const uint64_t frame=nx::g_frame.load();
    if(std::getenv("NX_CMD_MEMORY_STATS")&&frame-last_key_report>=600){
        const auto& memo=pipeline_key_memo();const auto& libraries=graphics_pipeline_libraries().stats();
        log("nvn/vk: pipeline reuse: key memo %llu hits, %llu misses (%zu KiB fixed); libraries %llu built, %llu reused, %llu linked, %llu fallback, %llu failed",
            (unsigned long long)memo.hits(),(unsigned long long)memo.misses(),sizeof memo/1024,
            (unsigned long long)libraries.built,(unsigned long long)libraries.reused,(unsigned long long)libraries.linked,
            (unsigned long long)libraries.fallback,(unsigned long long)libraries.failed);
        last_key_report=frame;
    }
    gpl_prewarm_pump();
    // Pipeline creation is synchronous under gpu_lock. At this boundary no
    // create info can still name a module unless background GPL prewarm workers
    // are compiling it; skip module eviction while prewarm jobs are in flight.
    const size_t removed = gpl_prewarm_busy() ? 0 : g_shader_modules.trim(shader_module_cap(), [](VkShaderModule module) {
        g_feedback_module_code.erase(module);
        p_vkDestroyShaderModule(vk_device(), module, nullptr);
    });
    static uint64_t evicted = 0, last_report = 0;
    evicted += removed;
    if ((removed && (!last_report || evicted - last_report >= 128)) || g_submit_serial == 1) {
        log("nvn/vk: shader modules cap=%zu live=%zu variants=%zu evicted=%llu",
            shader_module_cap(), g_shader_modules.live(), g_shader_modules.variants(), (unsigned long long)evicted);
        last_report = evicted;
    }
    // PATCH-PIPE-CAP: a pipeline evicted during frame F can be named by that frame's command buffer (and by no
    // later one: the key was removed, so a later draw builds a fresh pipeline). A submit older than the swapchain's
    // slots (8) is retired before its slot is reused, so 16 frames later nothing in flight can name it.
    while (!g_pipe_dead.empty() && g_pipe_dead.front().first + 16 <= nx::g_frame.load()) {
        graphics_pipeline_libraries().destroy(g_pipe_dead.front().second);
        g_pipe_dead.pop_front();
        g_pipelines_alive--;  // PATCH-PIPELINE-COUNT
    }
}

uint64_t g_not_ready[6];  // why sampled_ready said no: no image, dirty, texel writes, rendered, not uploaded, layout

bool sampled_ready_image_known(uint64_t texture, Texture* t, GpuImage*& image) {
    CpuReplayScope cpu_scope(CpuReplayStage::TextureReady);
    // Registered descriptors may borrow an image owned by image_of's storage cache.
    // Their metadata deliberately does not keep a strong image reference.
    image = t ? image_of_known(texture, t) : nullptr;
    if (!image) return g_not_ready[0]++, false;
    // Before the dirty test below, and therefore before gather_textures decides on kNeedBreak: this is the fix for
    // the in-pass upload (docs/IN_PASS_UPLOAD.md). On Windows with hardware MEM_WRITE_WATCH active, skip the 8 MiB
    // CPU byte-scan in check_atlas_content/check_linear_content whenever zero pages of the texture were written.
    bool skip_cpu_hash = false;
    if ((image->alpha_from_r || t->stride) && !image->rendered && image->uploaded &&
        t->memory && t->storage_size >= 16384 && t->storage_size <= (32ull << 20) &&
        nx::plat::write_watch_enabled() && !t->dirty) {
        const uint32_t cur_ep = g_ww_submit_epoch.load(std::memory_order_relaxed);
        const uint64_t frame = nx::g_frame.load(std::memory_order_relaxed);
        skip_cpu_hash = nx::plat::write_watch_texture_clean(
            reinterpret_cast<uintptr_t>(t->memory), t->storage_size, cur_ep, frame);
    }
    if (!skip_cpu_hash) {
        check_atlas_content(*t, texture, *image);
        check_linear_content(*t, *image);
    }
    if (t->dirty && !image->rendered) return g_not_ready[1]++, false;
    if (t->has_writes.load(std::memory_order_acquire)) return g_not_ready[2]++, false;  // no lock (nvn.h)
    const GpuImage& img = *image;
    bool ok = img.rendered ? img.layout == VK_IMAGE_LAYOUT_GENERAL
                           : img.uploaded && img.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (!ok) g_not_ready[img.rendered ? 3 : !img.uploaded ? 4 : 5]++;
    return ok;
}

bool sampled_ready_image(uint64_t texture, GpuImage*& image) { // PATCH-SAMPLED-IMAGE-REUSE
    return sampled_ready_image_known(texture, get<Texture>(texture), image);
}

bool sampled_ready(uint64_t texture) {
    GpuImage* image = nullptr;
    return sampled_ready_image(texture, image);
}

void sampled_ready_log() {
    log("nvn passes: textures not ready: %llu no image, %llu dirty, %llu texel writes, %llu rendered not GENERAL, "
        "%llu not uploaded, %llu uploaded in another layout",
        (unsigned long long)g_not_ready[0], (unsigned long long)g_not_ready[1], (unsigned long long)g_not_ready[2],
        (unsigned long long)g_not_ready[3], (unsigned long long)g_not_ready[4], (unsigned long long)g_not_ready[5]);
}

VkImageView attachment_view(GpuImage& img, uint32_t level, uint32_t layer, VkFormat format) {
    if (format == VK_FORMAT_UNDEFINED) format = img.format;
    level = std::min(level, img.levels - 1);
    // A 3D image's slice is a layer of its 2D-array-compatible views, counted at this level.
    layer = std::min(layer, img.view_type == VK_IMAGE_VIEW_TYPE_3D ? std::max(1u, img.depth >> level) - 1 : img.layers - 1);
    if (level == 0 && layer == 0 && img.levels == 1 && img.layers == 1 && img.view_type == VK_IMAGE_VIEW_TYPE_2D &&
        format == img.format)
        return img.view;
    auto& cache = g_attachment_views;
    auto& v = cache[{img.image, level, layer, format}];
    if (!v) {
        VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ci.image = img.image;
        ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ci.format = format;
        ci.subresourceRange = {img.aspect, level, 1, layer, 1};
        // A rendering view is an attachment, not whatever else the image was created for
        // (VUID-VkImageViewCreateInfo-usage-02275, the same over-declaration as view_of's).
        VkImageViewUsageCreateInfo restriction{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        restriction.usage = (img.aspect & VK_IMAGE_ASPECT_COLOR_BIT ? VkImageUsageFlags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
                                                                   : VkImageUsageFlags(VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) |
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (format != img.format) ci.pNext = &restriction;
        if (p_vkCreateImageView(vk_device(), &ci, nullptr, &v) != VK_SUCCESS) v = img.view;
    }
    return v;
}

// NX-ATLAS-REFRESH: a CPU-written glyph atlas (R8 read as alpha) whose flushes never reach this texture is uploaded
// again when its sampled bytes change, so a face or size change cannot leave stale glyphs in it.
// WHY THIS IS NOT DONE IN ensure_contents (docs/IN_PASS_UPLOAD.md): ensure_contents runs from sampled_view, i.e.
// AFTER gather_textures has already decided whether the pass must close, and after the pass was re-opened. Marking the
// texture dirty there scheduled a vkCmdCopyBufferToImage for inside an open dynamic-rendering instance -- one
// transition plus one copy, and the five ids 09553/09554/09556/01181/CopyBufferToImage-renderpass with it. Called
// from sampled_ready() instead, the flag is set BEFORE kNeedBreak is computed (nvn_sets.cpp gather_textures), the
// existing draw_end_rendering closes the pass, and the very same upload runs legally in the gap. Nothing is deleted
// and no layout is skipped: only the placement changes.
void check_atlas_content(Texture& t, uint64_t guest, const GpuImage& image) {
    static const bool atlas_refresh = [] {  // on by default; NX_ATLAS_REFRESH=0 turns it off
        const char* e = std::getenv("NX_ATLAS_REFRESH");
        return e == nullptr || std::atoi(e) != 0;
    }();
    const GpuImage* img = &image;
    if (!atlas_refresh || !img || !img->alpha_from_r || !img->uploaded || img->rendered || !t.memory || !t.storage_size)
        return;
    // One signature map for the whole runtime (under atlas_lock, below): a second copy would let the two disagree
    // exactly the way the two dirty detectors did before this change.
    static std::mutex atlas_lock;
    static std::map<uint64_t, std::pair<uint64_t, uint64_t>> atlas_sig;  // texture: {frame checked, signature}
    const uint64_t frame = nx::g_frame.load(std::memory_order_relaxed);
    // [FAST6] Lock-free thread-local skip when this atlas was already checked on this frame.
    struct AtlasChecked { uint64_t guest = 0, frame = UINT64_MAX; };
    static thread_local AtlasChecked tls_checked[16];
    AtlasChecked& slot = tls_checked[((guest >> 4) ^ (guest >> 12)) & 15u];
    if (slot.guest == guest && slot.frame == frame) return;
    bool check = false;
    {
        std::lock_guard lk(atlas_lock);
        auto& e = atlas_sig[guest];
        if (e.first != frame) { e.first = frame; check = true; }
    }
    slot = {guest, frame};
    if (!check) return;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(t.memory);
    uint64_t h = 1469598103934665603ull;
    for (uint64_t k = 0; k < t.storage_size; k += 61) { h ^= p[k]; h *= 1099511628211ull; }
    std::lock_guard lk(atlas_lock);
    auto& e = atlas_sig[guest];
    if (e.second != h) {
        e.second = h;
        t.dirty = true, t.dirty_lo = 0, t.dirty_hi = UINT64_MAX;
        static uint64_t n = 0;
        if (++n <= 40 || n % 100 == 0)
            log("nvn: atlas content changed, marked dirty before the pass decision (%llu so far, tex %llx)",
                (unsigned long long)n, (unsigned long long)guest);
    }
}

static GpuImage* ensure_contents_known(VkCommandBuffer cb, uint64_t texture, Texture* t) {
    CpuReplayScope cpu_scope(CpuReplayStage::TextureContents);
    GpuImage* img = t ? image_of_known(texture, t) : nullptr;
    if (!img) return nullptr;
    // [FAST6] Common hot path: already uploaded, clean, no pending CPU texel writes, initialized layout.
    if ((img->rendered || (img->uploaded && !t->dirty)) &&
        !t->has_writes.load(std::memory_order_acquire) &&
        img->layout != VK_IMAGE_LAYOUT_UNDEFINED) {
        return img;
    }
    const TextureDirtyRange range = consume_texture_dirty(t->dirty, t->dirty_lo, t->dirty_hi);
    const bool dirty = range.dirty;
    const uint64_t dirty_lo = range.lo, dirty_hi = range.hi;
    static const bool reupload = std::getenv("NX_TEXELS_REUPLOAD") != nullptr;  // bisecting: the old way
    bool upload = !img->rendered && (!img->uploaded || (dirty && (!img->texels || reupload)));
    // A render target (COMPRESSIBLE, flag 0x8) the GPU never wrote through this image: its guest memory never holds
    // GPU output here (another target over the same memory left only stale data), so it starts cleared, not uploaded.
    // Compressed source textures also carry COMPRESSIBLE. clear_image cannot clear their blocks, so applying this
    // heuristic to them skips both initialization and upload. Upload their guest contents instead; the !rendered
    // predicate above still preserves images written through a block-compatible attachment view.
    // (G3 cause 2, docs/nvn/DEBUG.md #50). NX_RT_UPLOAD=1: uploaded as before; NX_ALIAS_MAGENTA=1: cleared magenta.
    static const bool rt_upload = std::getenv("NX_RT_UPLOAD") != nullptr;
    static const bool magenta = std::getenv("NX_ALIAS_MAGENTA") != nullptr;
    if (upload && !rt_upload && (t->flags & 0x8) && !compressed_format(img->format) &&
        !img->uploaded && !img->texels && !dirty) {
        if (!t->has_writes.load(std::memory_order_acquire)) {
            clear_image(cb, *img, magenta);
            img->uploaded = true;
            upload = false;
        }
    }
    // A texture already on the GPU that the CPU wrote part of: only those bytes go again (the glyph cache).
    if (upload && (img->width >= 1024 || img->height >= 1024)) {  // NX-FONTLUSH-DIAG
        static int ulogs = 0;
        if (ulogs++ < 400)
            log("big upload: f=%llu tex %llx %ux%u fmt %u was %d dirty %d lo %llx hi %llx", (unsigned long long)nx::g_frame.load(),
                (unsigned long long)texture, img->width, img->height, unsigned(t->format), int(img->uploaded), int(dirty),
                (unsigned long long)dirty_lo, (unsigned long long)dirty_hi);
    }
    if (upload) {
        upload_texture(cb, *t, *img, img->uploaded && dirty ? dirty_lo : 0, img->uploaded && dirty ? dirty_hi : UINT64_MAX);
        // Where the news screen's live target is a cleared buffer while its registered copy holds the video frame,
        // the slot must keep the copy; the plaza's live texture holds the stage and must win. Sample the source a
        // few times instead of scanning it (O(1) per upload, nvn_sets.cpp PATCH-SNAPSHOT-CONTENT).
        const uint8_t* src = reinterpret_cast<const uint8_t*>(t->memory);
        img->content = false;
        if (src && t->storage_size >= 4) {
            const uint64_t step = std::max<uint64_t>(4, t->storage_size / 64);
            for (uint64_t off = 0; off + 4 <= t->storage_size && !img->content; off += step) {
                uint32_t word = 0;
                std::memcpy(&word, src + off, 4);
                img->content = word != 0;
            }
        }
        // Zero is valid texture data, including black lighting/emission maps and empty masks.
        // Preserve the uploaded channels. Missing atlas copies are handled by retaining the
        // copy command's descriptors, not by replacing zero texels with opaque white.
    }
    apply_texel_writes(cb, *t, *img, texture);
    if (img->layout == VK_IMAGE_LAYOUT_UNDEFINED) {  // never written: black, not garbage
        transition(cb, *img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageSubresourceRange r{img->aspect, 0, img->levels, 0, img->layers};
        // Compressed: no clear a software driver can do (nvn_upload.cpp compressed_format); leave it undefined.
        if (img->aspect == VK_IMAGE_ASPECT_COLOR_BIT && !compressed_format(img->format)) {
            VkClearColorValue v{};
            p_vkCmdClearColorImage(cb, img->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &r);
        }
    }
    return img;
}

GpuImage* ensure_contents(VkCommandBuffer cb, uint64_t texture) {
    return ensure_contents_known(cb, texture, get<Texture>(texture));
}

VkImageView sampled_view(VkCommandBuffer cb, uint64_t texture, const ImageShape& shape, const ViewInfo* view,
                         VkImageLayout* layout, GpuImage** image) {
    CpuReplayScope cpu_scope(CpuReplayStage::TextureView);
    *layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    Texture* t = get<Texture>(texture);
    GpuImage* img = ensure_contents_known(cb, texture, t);
    // The image is reported only when the view returned is one OF ITS subresources: every dummy return below is a
    // 1x1 stand-in in its own image, whose layout is SHADER_READ_ONLY and has nothing to do with img's. Reporting img
    // for a dummy made bind_sets declare GENERAL for a SHADER_READ_ONLY view -- the same VUID in the other direction.
    if (image) *image = nullptr;
    static uint64_t no_image = 0, incompatible = 0;
    if (!img) {
        if (++no_image % 100000 == 1) log("nvn/vk: dummy sampled: %llu with no image, %llu with an incompatible view",
                                          (unsigned long long)no_image, (unsigned long long)incompatible);
        return dummy_view(cb, shape);
    }
    *layout = img->rendered ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    transition(cb, *img, *layout);
    // The swizzle belongs to the texture (its builder, or its pool view), not to the image: an image may be shared
    // with or inherited from another texture over the same memory (#36, #42), whose swizzle differs. With the
    // image's, the UI's single-channel masks lost their alpha and drew as rectangles (docs/nvn/DEBUG.md #44).
    // The slot's own view decides: pool_swizzle is whichever slot registered the texture last (the world map's player
    // mask read as G G G G: a flat silhouette, DEBUG-2.md #67). NX_POOL_SWIZZLE_ANY=1: as before.
    static const bool pool_any = std::getenv("NX_POOL_SWIZZLE_ANY") != nullptr;
    ViewInfo vi = view ? *view : ViewInfo{};
    if (!vi.has_swizzle && !vi.swizzle && !img->alpha_from_r)
        if (t) {
            uint32_t s = pool_any || !view ? t->pool_swizzle.load() : 0u;
            if (!s)
                for (int k = 0; k < 4; k++) s |= uint32_t(std::min<uint8_t>(t->swizzle[k], 5)) << (8 * k);
            vi.swizzle = s;
            vi.has_swizzle = true; // even ZERO/ZERO/ZERO/ZERO overrides a shared image's mapping
        }
    // R11G11B10F: a channel reading A (NVNtextureSwizzle 5) reads ONE (1), after the texture's swizzle (G4).
    if (!ufloat_raw() && !img->alpha_from_r && (img->nvn_format == 0x3f || vi.format == 0x3f)) {
        uint32_t s = (vi.has_swizzle || vi.swizzle) ? vi.swizzle : 0x05040302u;
        for (int k = 0; k < 4; k++)
            if ((s >> (8 * k) & 0xFF) == 5) s = (s & ~(0xFFu << (8 * k))) | (1u << (8 * k));
        vi.swizzle = s;
        vi.has_swizzle = true;
    }
    VkImageView v = view_of(*img, view_type(shape), vi, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    if (v && image) *image = img;  // the caller declares this image's layout in a descriptor (nvn_sets.cpp bind_sets)
    if (!v) {
        *layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        if (++incompatible % 1000 == 1)
            log("nvn/vk: texture %llx (%ux%u x%u, view type %d) sampled as view type %d: dummy", (unsigned long long)texture,
                img->width, img->height, img->layers, int(img->view_type), int(view_type(shape)));
        return dummy_view(cb, shape);
    }
    return v;
}

VkPipeline compute_pipeline(const ShaderInfo* cs, const ProgramLayout& layout) {
    static std::map<std::pair<const ShaderInfo*, VkPipelineLayout>, VkPipeline> cache;
    auto& p = cache[{cs, layout.layout}];
    if (!p) {
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = module_of(cs);
        ci.stage.pName = "main";
        ci.layout = layout.layout;
        PipelineFeedbackProbe feedback(pipeline_feedback_on(), 1); // PATCH-PIPELINE-CREATION-FEEDBACK
        feedback.attach(ci);
        const uint64_t t0 = plat::monotonic_ns();
        VkResult made = p_vkCreateComputePipelines(vk_device(), pipeline_cache(), 1, &ci, nullptr, &p);
        const uint64_t elapsed = plat::monotonic_ns() - t0;
        note_pipeline_created(elapsed); // compute creation was previously missing from the frame CSV
        if (feedback.enabled) {
            uint64_t code = feedback_code_hash(ci.stage.module);
            report_pipeline_feedback("compute", feedback, made, elapsed, code ^ layout.dynamic, code, 0);
        }
        if (made != VK_SUCCESS) {
            log("nvn/vk: compute pipeline for %s failed", cs->hash.c_str());
            p = VK_NULL_HANDLE;
        }
    }
    return p;
}

VkImageView storage_view(VkCommandBuffer cb, uint64_t texture, const ImageShape& shape, const ViewInfo* view) {
    GpuImage* img = texture ? ensure_contents(cb, texture) : nullptr;
    if (img && img->storage) {
        transition(cb, *img, VK_IMAGE_LAYOUT_GENERAL);
        img->rendered = true;  // the shader may write it
        ViewInfo v = view ? *view : ViewInfo{};
        v.levels = 1, v.swizzle = 0x05040302u, v.has_swizzle = true; // storage views: one level, identity
        if (VkImageView iv = view_of(*img, view_type(shape), v, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT))
            return iv;
    }
    static std::map<VkImageViewType, GpuImage> dummies;
    VkImageViewType type = view_type(shape);
    auto& d = dummies[type];
    if (!d.image) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = type == VK_IMAGE_VIEW_TYPE_3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_R32_UINT;
        ci.extent = {1, 1, 1};
        ci.mipLevels = 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_STORAGE_BIT;
        p_vkCreateImage(vk_device(), &ci, nullptr, &d.image);
        VkMemoryRequirements req{};
        p_vkGetImageMemoryRequirements(vk_device(), d.image, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        p_vkAllocateMemory(vk_device(), &ai, nullptr, &d.memory);
        p_vkBindImageMemory(vk_device(), d.image, d.memory, 0);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = d.image;
        vi.viewType = type == VK_IMAGE_VIEW_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D
                      : (type == VK_IMAGE_VIEW_TYPE_2D_ARRAY ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D);
        vi.format = ci.format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        p_vkCreateImageView(vk_device(), &vi, nullptr, &d.view);
        d.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        d.format = ci.format;
    }
    transition(cb, d, VK_IMAGE_LAYOUT_GENERAL);
    return d.view;
}

void fg_forget_image(VkImage image);

void forget_image_views(const GpuImage& img) {
    fg_forget_image(img.image);
    invalidate_resolved_texture_image(&img);
    // The caches are ordered by image first: its views are one run from the smallest key with that image (this was
    // a scan of every cached view per destroyed texture, a visible share of the replay time).
    auto drop = [&](auto& cache, auto lowest) {
        for (auto it = cache.lower_bound(lowest); it != cache.end() && std::get<0>(it->first) == img.image;) {
            forget_framebuffers(it->second);
            if (it->second && it->second != img.view) p_vkDestroyImageView(vk_device(), it->second, nullptr);
            it = cache.erase(it);
        }
    };
    forget_framebuffers(img.view);  // nvn_renderpass.cpp (attachments may use the whole-image view)
    drop(g_sampled_views,
         std::make_tuple(img.image, VkImageViewType(0), 0u, uint64_t(0), uint64_t(0), VkImageUsageFlags(0)));
    for (ViewHit& h : g_view_hits)
        if (std::get<0>(h.key) == img.image) h = {};
    drop(g_attachment_views, std::make_tuple(img.image, 0u, 0u, VkFormat(0)));
}

}  // namespace nx::nvn
