#include "nvn_descriptor_trace.h"
#include "cpu_replay_profile.h"
#include "resource_stall_profile.h"
#include "pipeline_preparation.h"
#include "module_variant_cache.h"
#include "file_metadata_profile.h"
#include "transition_cpu_profile.h"
#include "present_semaphore_bank.h"
#include "thread_cpu_clock.h"
#include "parallel_upload_prepare.h"
#include "upload_workload_trace.h"
// NVN's GPU side on Vulkan (docs/NVN.md, N3): the host device, a VkImage per NVN texture the GPU touches, the
// replay of recorded command lists, and presenting a window texture on the host swapchain.
//
// First version: every submit is recorded into one Vulkan command buffer and waited for (NX_PIPELINED, NX_ASYNC_GPU:
// into a slot's, not waited for, nvn_frames.cpp); image layouts are tracked per image, in submission order. The image
// behind a texture is nvn_image.cpp. On macOS this is MoltenVK: the instance enumerates portability drivers and the
// device enables VK_KHR_portability_subset.
#if !defined(_WIN32)
#include <unistd.h>  // _exit (stdlib.h on Windows)
#endif

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "nvn_draw_state.h"
#include "nvn_fast6_eds3.h"  // [FAST6-EDS3]
#include "nvn_frame_gen.h"
#include "nvn_stats.h"
#include "nvn_vk.h"
#include "nvn_parallel_replay.h"
#include "platform.h"

#include <nx/game.h>
#include <nx/runtime.h>  // NX_SHADER_STATS (nx::g_frame)
#include "present_geometry.h"
#include "temporal_input_inventory.h"
#include "slow_load_scope.h"
#include "ray_query_device.h"
#include "reflection_native_device.h"
#include "reflection_scene_capture.h"
#include "live_reflections.h"
#include "win_perf_tuning.h"
#include "nvn_write_watch.h"

#if defined(_WIN32)
namespace nx::plat { void fps_presented(uint64_t now); }
#endif

namespace nx::nvn {

uint32_t rebar_memory_type(uint32_t bits, uint64_t* out_heap_bytes = nullptr);
void set_upload_ring_uncached_wc(bool uncached);  // defined in nvn_frames.cpp

using namespace nx::vk;
void counter_queries_discard(VkCommandBuffer cb);
void counter_queries_collect(VkCommandBuffer cb,const std::vector<WriteBack>* pending_write_backs=nullptr);
bool counter_queries_pending(VkCommandBuffer cb);

void pipeline_compile_totals(uint64_t& count, uint64_t& ns);


namespace {

std::recursive_mutex g_gpu;  // the whole GPU side: one submitting thread at a time
std::mutex g_vk_queue_mu;    // strict acyclic leaf mutex for vkQueueSubmit/vkQueuePresentKHR/vkQueueWaitIdle

// Optional bounded frame-time capture. No per-frame file I/O: write once when the
// window closes, outside gameplay. Useful for p95/p99 checks rather than averages.
// PATCH-RECENT-FRAME-COSTS: bounded recent history; final file I/O only.
const char* frame_csv_path() {
    static const char* path = std::getenv("NX_FRAME_CSV");
    return path && *path ? path : nullptr;
}
size_t frame_sample_limit() {
    static const size_t limit = [] {
        const char* value=std::getenv("NX_FRAME_SAMPLE_LIMIT");
        if(!value||!*value||*value<'0'||*value>'9')return size_t(16384);
        char* end=nullptr;const unsigned long count=std::strtoul(value,&end,10);
        if(*end||!count)return size_t(16384);
        return size_t(std::clamp(count,64ul,120000ul));
    }();
    return limit;
}
std::atomic<uint32_t> g_present_interval{1};
struct SubmitCost { uint64_t replay_ns = 0, encode_ns = 0, fence_ns = 0, total_ns = 0, draws = 0; };
struct PresentSample { uint64_t frame, ns; uint32_t interval; uint64_t pipeline_count, pipeline_ns; SubmitCost cost; };
std::vector<PresentSample> g_present_samples;
size_t g_present_next = 0;
SubmitCost g_submit_cost;
uint64_t g_last_present_ns = 0, g_last_pipeline_count = 0, g_last_pipeline_ns = 0;
void note_submit_cost(uint64_t replay, uint64_t encode, uint64_t fence, uint64_t total, uint64_t draws) {
    if (!frame_csv_path()) return;
    g_submit_cost.replay_ns += replay; g_submit_cost.encode_ns += encode;
    g_submit_cost.fence_ns += fence; g_submit_cost.total_ns += total; g_submit_cost.draws += draws;
}
void sample_present(uint64_t now) {
    if (!frame_csv_path()) return;
    resource_stall_presented(nx::g_frame.load(),g_last_present_ns&&now>=g_last_present_ns?now-g_last_present_ns:0,g_submit_cost.total_ns);
    nx::load_work_note_present(nx::g_frame.load(),g_last_present_ns&&now>=g_last_present_ns?now-g_last_present_ns:0,g_submit_cost.total_ns);
    uint64_t count, ns;
    pipeline_compile_totals(count, ns);
    if(auto* capture=upload_workload_capture())capture->presented(nx::g_frame.load(),g_submit_cost.draws,g_present_interval.load(),count-g_last_pipeline_count);
    if (g_last_present_ns) {
        PresentSample sample{nx::g_frame.load(), now - g_last_present_ns, g_present_interval.load(),
                             count - g_last_pipeline_count, ns - g_last_pipeline_ns, g_submit_cost};
        const size_t limit=frame_sample_limit();
        if(g_present_samples.capacity()==0)g_present_samples.reserve(limit);
        if (g_present_samples.size() < limit) g_present_samples.push_back(sample);
        else { g_present_samples[g_present_next] = sample; g_present_next = (g_present_next + 1) % limit; }
    }
    g_submit_cost = {};
    g_last_present_ns = now; g_last_pipeline_count = count; g_last_pipeline_ns = ns;
}
void flush_present_samples() {
    if(auto* capture=upload_workload_capture()){
        const char* trace_path=upload_workload_path();
        if(capture->events()){
            if(FILE* trace=plat::fopen_utf8(trace_path,"wb")){
                const bool written=capture->write(trace);const bool closed=std::fclose(trace)==0;
                log("nvn: upload workload capture: %s frame %llu, %llu draws, %zu requests, %zu events; %zu bytes fixed; metadata only, no guest bytes; path %s",
                    written&&closed?"saved":"write failed",(unsigned long long)capture->frame(),(unsigned long long)capture->draws(),capture->requests(),capture->events(),sizeof(UploadWorkloadCapture),trace_path);
            }else log("nvn: upload workload capture: could not open %s",trace_path);
        }else log("nvn: upload workload capture: no complete qualifying heavy frame; %llu candidate frames rejected",(unsigned long long)capture->rejected());
    }
    const char* path = frame_csv_path();
    if (!path || g_present_samples.empty()) return;
    if (FILE* f = plat::fopen_utf8(path, "wb")) {
        std::fprintf(f, "frame,interval_ms,requested_interval,pipeline_count,pipeline_ms,replay_ms,encode_ms,fence_ms,submit_ms,draws\n");
        for (size_t i = 0; i < g_present_samples.size(); ++i) {
            const auto& sample = g_present_samples[(g_present_next + i) % g_present_samples.size()];
            std::fprintf(f, "%llu,%.6f,%u,%llu,%.6f,%.6f,%.6f,%.6f,%.6f,%llu\n",
                         (unsigned long long)sample.frame, double(sample.ns) / 1e6, sample.interval,
                         (unsigned long long)sample.pipeline_count, double(sample.pipeline_ns) / 1e6,
                         double(sample.cost.replay_ns) / 1e6, double(sample.cost.encode_ns) / 1e6,
                         double(sample.cost.fence_ns) / 1e6, double(sample.cost.total_ns) / 1e6,
                         (unsigned long long)sample.cost.draws);
        }
        std::fclose(f);
        log("nvn/vk: frame recording saved %zu intervals (limit %zu, %.2f MiB backing); CPU replay and fence waits are host time, not GPU execution time",g_present_samples.size(),frame_sample_limit(),double(g_present_samples.capacity()*sizeof(PresentSample))/(1024*1024));
    } else {
        log("nvn/vk: could not write frame recording: %s",path);
    }
}

bool g_ready = false, g_failed = false;
VkInstance g_instance = VK_NULL_HANDLE;
VkPhysicalDevice g_physical = VK_NULL_HANDLE;
VkDevice g_device = VK_NULL_HANDLE;
VkQueue g_queue = VK_NULL_HANDLE;
uint32_t g_family = 0;
VkPhysicalDeviceMemoryProperties g_memory{};
VkCommandPool g_pool = VK_NULL_HANDLE;
VkCommandBuffer g_cb = VK_NULL_HANDLE;
VkFence g_fence = VK_NULL_HANDLE;

VkSurfaceKHR g_surface = VK_NULL_HANDLE;
VkSwapchainKHR g_swapchain = VK_NULL_HANDLE;
std::vector<VkImage> g_sc_images;
VkExtent2D g_sc_extent{};
VkExtent2D g_sc_current{};  // the surface's currentExtent when the swapchain was made (SUBOPTIMAL: did it change?)
VkSurfaceTransformFlagBitsKHR g_sc_transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
VkFormat g_sc_format = VK_FORMAT_B8G8R8A8_UNORM;
VkSemaphore g_acquired = VK_NULL_HANDLE;
PresentSemaphoreBank<VkSemaphore> g_present_semaphores;
VkBool32 g_depth_clip_control = VK_FALSE;
bool g_mirror_clamp_to_edge = false;
VkPhysicalDeviceFeatures g_features{};  // the core features enabled (vk_features())
uint64_t g_compact_uniform_alignment=0;
bool g_pipeline_libraries = false;
bool g_ray_queries = false;
bool g_native_reflection_features = false;
bool g_native_vertex_robustness = false;
// [FAST6-EDS3]
Fast6Eds3State g_fast6_eds3;
VkDescriptorPool g_descriptors = VK_NULL_HANDLE;

// The per-submit upload buffer (nvn_vk.h): one host-visible buffer, bump-allocated, reset at every submit.
VkBuffer g_upload = VK_NULL_HANDLE;
VkDeviceMemory g_upload_memory = VK_NULL_HANDLE;
uint8_t* g_upload_ptr = nullptr;
uint64_t g_upload_size = 0, g_upload_used = 0;
void make_upload_buffer(uint64_t size);

// Commands the Hades bridge intercepts are not in the generated table: ours are loaded here.
PFN_vkEnumerateInstanceExtensionProperties p_enum_instance_ext = nullptr;
PFN_vkCreateInstance p_create_instance = nullptr;
PFN_vkEnumeratePhysicalDevices p_enum_physical = nullptr;
PFN_vkCreateDevice p_create_device = nullptr;

}  // namespace

// A lost device means the GPU hung (a shader looping for ever): the process ends at once. Submitting more work, or
// waiting, keeps the GPU stuck, and on macOS that froze WindowServer and restarted the machine.
uint64_t fence_timeout_ns() {
    // A frame's work takes milliseconds on a GPU; a software rasterizer needs much longer (NX_FENCE_TIMEOUT_MS).
    static const uint64_t ns = [] {
        const char* e = std::getenv("NX_FENCE_TIMEOUT_MS");
        if (!e || !e[0]) return uint64_t(2'000'000'000);
        return uint64_t(std::strtoull(e, nullptr, 10) * 1000000ull);
    }();
    return ns;
}

[[noreturn]] void gpu_hung(const char* why) {
    log("nvn/vk: GPU hang (%s): stopping", why);
    std::fprintf(stderr, "nvn/vk: GPU hang (%s): stopping\n", why);
    _exit(4);
}

namespace {

bool check(VkResult r, const char* what) {
    if (r >= 0) return true;
    log("nvn/vk: %s failed (%d)", what, int(r));
    if (r == VK_ERROR_DEVICE_LOST) gpu_hung(what);
    return false;
}

bool has_extension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (auto& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

void* g_gipa = nullptr;  // vkGetInstanceProcAddr, for surfaces made later (make_surface)
PFN_vkCreateDebugUtilsMessengerEXT g_dbg_messenger_create = nullptr;
VkDebugUtilsMessengerEXT g_dbg_messenger = VK_NULL_HANDLE;
uint64_t g_dbg_lines = 0;

VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT,
                                             const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    // A bounded, greppable line: the marker "[VK]" is what the run scripts and the docs look for, so a run can
    // prove the layer was live rather than infer it from silence.
    if (g_dbg_lines++ < 4000)
        log("[VK] %s %s: %s", severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT ? "ERROR" : "WARN",
            data && data->pMessageIdName ? data->pMessageIdName : "-",
            data && data->pMessage ? data->pMessage : "-");
    return VK_FALSE;
}

bool make_surface();

bool init() {
    if (g_ready || g_failed) return g_ready;
    g_failed = true;  // until everything below succeeds
    nx::perf::init_process_qos(&log);
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(plat::vulkan_get_instance_proc_addr());
    if (!gipa) {
        log("nvn/vk: no Vulkan loader");
        return false;
    }
    for (size_t k = 0; k < g_entry_count; k++) *g_entries[k].pfn = gipa(nullptr, g_entries[k].name);
    p_enum_instance_ext = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
    p_create_instance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));

    uint32_t n = 0;
    p_enum_instance_ext(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> iext(n);
    p_enum_instance_ext(nullptr, &n, iext.data());
    std::vector<const char*> exts = {VK_KHR_SURFACE_EXTENSION_NAME, plat::vulkan_surface_extension()};
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    if (has_extension(iext, "VK_KHR_portability_enumeration")) {
        exts.push_back("VK_KHR_portability_enumeration");
        ici.flags |= 0x00000001;  // VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = nx::game::kInfo.title;
    app.apiVersion = VK_API_VERSION_1_3;
    ici.pApplicationInfo = &app;

    // NX_VK_VALIDATION=1: ask the loader for the Khronos validation layer on the instance the port ACTUALLY
    // creates. Before this, the switch lived only in vk_bridge.cpp's w_vkCreateInstance -- a path the port never
    // takes -- so validation could not be enabled even with the SDK installed (docs/VALIDATION_LAYER_GAP.md).
    ////
    // The layer alone produces NO output: it needs a VK_EXT_debug_utils messenger to report through. Enabling
    // only the layer here would repeat the silent-switch defect this project has already paid for three times
    // (the hard-coded data root, -Window on run-headless, and this very switch), so both go in together and the
    // layers+extensions actually enabled are logged at startup. A run with NX_VK_VALIDATION=1 that cannot get
    // the layer says so loudly instead of looking clean.
    static const bool want_validation = [] {
        const char* v = std::getenv("NX_VK_VALIDATION");
        return v && *v == '1';
    }();
    std::vector<const char*> layers;
    bool have_debug_utils = has_extension(iext, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    if (want_validation) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        if (have_debug_utils) exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        log("nvn/vk: NX_VK_VALIDATION=1: requesting %s, debug-utils %s", layers.back(),
            have_debug_utils ? "available" : "MISSING (validation will be silent)");
    }
    ici.enabledExtensionCount = uint32_t(exts.size());
    ici.ppEnabledExtensionNames = exts.data();
    ici.enabledLayerCount = uint32_t(layers.size());
    ici.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();
    if (!check(p_create_instance(&ici, nullptr, &g_instance), "vkCreateInstance")) {
        if (want_validation) log("nvn/vk: vkCreateInstance failed WITH validation requested -- is the layer registered?");
        return false;
    }
    if (want_validation) {
        // Report through the messenger, not through an assumption: without this the layer validates into the void.
        g_dbg_messenger_create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            gipa(g_instance, "vkCreateDebugUtilsMessengerEXT"));
        if (have_debug_utils && g_dbg_messenger_create) {
            VkDebugUtilsMessengerCreateInfoEXT dci{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
            dci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                  VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            dci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                              VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            dci.pfnUserCallback = &debug_callback;
            if (g_dbg_messenger_create(g_instance, &dci, nullptr, &g_dbg_messenger) == VK_SUCCESS)
                log("nvn/vk: validation messenger installed -- [VK] lines below come from the layer");
            else
                log("nvn/vk: validation messenger FAILED to install -- the layer cannot report, treat this run as unvalidated");
        } else {
            log("nvn/vk: no debug-utils messenger -- the layer cannot report, treat this run as unvalidated");
        }
    }
    for (size_t k = 0; k < g_entry_count; k++)
        if (auto p = gipa(g_instance, g_entries[k].name)) *g_entries[k].pfn = p;
    p_enum_physical = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(g_instance, "vkEnumeratePhysicalDevices"));
    p_create_device = reinterpret_cast<PFN_vkCreateDevice>(gipa(g_instance, "vkCreateDevice"));

    n = 0;
    p_enum_physical(g_instance, &n, nullptr);
    std::vector<VkPhysicalDevice> gpus(n);
    p_enum_physical(g_instance, &n, gpus.data());
    gpus.resize(n);
    g_physical = pick_physical_device(gpus);  // NX_GPU, default: the first discrete GPU (nvn_gpu_pick.cpp)
    if (!g_physical) {
        log("nvn/vk: no GPU");
        return false;
    }
    VkPhysicalDeviceProperties props{};
    p_vkGetPhysicalDeviceProperties(g_physical, &props);
    p_vkGetPhysicalDeviceMemoryProperties(g_physical, &g_memory);

    g_gipa = reinterpret_cast<void*>(gipa);
    // A window needs the surface; headless only needs a graphics queue (present_headless does no swapchain).
    const bool preparation_only=std::getenv("NX_PIPELINE_PREPARE_ONLY")!=nullptr;
    if (!preparation_only&&!make_surface()&&!plat::headless()) return false;

    p_vkGetPhysicalDeviceQueueFamilyProperties(g_physical, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    p_vkGetPhysicalDeviceQueueFamilyProperties(g_physical, &n, families.data());
    g_family = UINT32_MAX;
    for (uint32_t k = 0; k < n; k++) {
        VkBool32 present = VK_FALSE;
        if (g_surface) p_vkGetPhysicalDeviceSurfaceSupportKHR(g_physical, k, g_surface, &present);
        if ((families[k].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (present || !g_surface)) {
            g_family = k;
            break;
        }
    }
    if (g_family == UINT32_MAX) {
        log("nvn/vk: no graphics + present queue");
        return false;
    }

    p_vkEnumerateDeviceExtensionProperties(g_physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> dext(n);
    p_vkEnumerateDeviceExtensionProperties(g_physical, nullptr, &n, dext.data());
    std::vector<const char*> dexts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    // vk_wrap uses MIRROR_CLAMP_TO_EDGE. Core promotion alone does not enable
    // samplerMirrorClampToEdge; the advertised KHR extension authorizes it
    // without adding Vulkan12Features alongside the separate RT address chain.
    const bool mirror_clamp_to_edge=has_extension(dext,VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);
    if(mirror_clamp_to_edge)
        dexts.push_back(VK_KHR_SAMPLER_MIRROR_CLAMP_TO_EDGE_EXTENSION_NAME);
    // Features: everything core the GPU has, dynamic rendering (1.3), 8-bit indices (NVN has them), clip-space
    // depth -1..1 (NVN's default depth mode, what Wonder uses), and on MoltenVK the portability subset's own
    // features, which must be enabled to be used.
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    // The translated shaders use the BaseVertex/BaseInstance builtins (the DrawParameters capability), which needs
    // the Vulkan 1.1 shaderDrawParameters feature to be enabled: without it the SPIR-V is invalid (validation
    // VUID-VkShaderModuleCreateInfo-pCode-08740) and llvmpipe's vertex path faults.
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    RayQueryDeviceConfig ray_queries;
    const char* ray_query_env = std::getenv("NX_RAY_QUERY");
    const bool ray_query_requested = ray_query_env && !std::strcmp(ray_query_env, "1");
    ray_queries.probe(ray_query_requested, g_physical, dext, p_vkGetPhysicalDeviceFeatures2);
    ReflectionNativeDeviceConfig native_reflections;
    const char* native_env=std::getenv("NX_RT_NATIVE_MATERIALS");const bool native_requested=native_env&&!std::strcmp(native_env,"1");
    native_reflections.probe(native_requested,ray_queries.enabled(),g_physical,dext,p_vkGetPhysicalDeviceFeatures2);
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT fgpl{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT};
    VkPhysicalDeviceGraphicsPipelineLibraryPropertiesEXT gpl{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT};
    const char* gpl_env = std::getenv("NX_PIPELINE_LIBRARIES");
    const bool gpl_extensions = has_extension(dext, VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME) &&
                                has_extension(dext, VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
    if (gpl_extensions && (!gpl_env || std::strcmp(gpl_env, "0"))) {
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &gpl;
        p_vkGetPhysicalDeviceProperties2(g_physical, &properties);
    }
    struct {  // VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT, without its header (1.3-era)
        VkStructureType sType = VkStructureType(1000544000);
        void* pNext = nullptr;
        VkBool32 dynamicRenderingUnusedAttachments = VK_FALSE;
    } fdu;
    VkPhysicalDeviceIndexTypeUint8FeaturesEXT fu8{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT};
    VkPhysicalDeviceDepthClipControlFeaturesEXT fclip{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT};
    struct {  // VkPhysicalDevicePortabilitySubsetFeaturesKHR, without its header (beta extensions)
        VkStructureType sType = VkStructureType(1000163000);
        void* pNext = nullptr;
        VkBool32 fields[15] = {};
    } fport;
    features.pNext = &f11;
    f11.pNext = &f13;
    void** tail = &f13.pNext;
    VkPhysicalDeviceRobustness2FeaturesEXT robust2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT};
    VkPhysicalDeviceRobustness2PropertiesEXT robust2_props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_PROPERTIES_EXT};
    const char* compact_env=std::getenv("NX_COMPACT_UNIFORMS");
    const bool compact_requested=compact_env&&compact_env[0]=='1';
    const char* native_capture_env=std::getenv("NX_RT_NATIVE_VERTEX_CAPTURE");
    const bool native_capture_requested=native_capture_env&&std::strcmp(native_capture_env,"1")==0;
    if((compact_requested||native_capture_requested)&&has_extension(dext,VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)){
        dexts.push_back(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
        *tail=&robust2;tail=&robust2.pNext;
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};properties.pNext=&robust2_props;
        p_vkGetPhysicalDeviceProperties2(g_physical,&properties);
    }
    if (gpl.graphicsPipelineLibraryFastLinking) {
        dexts.push_back(VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME);
        dexts.push_back(VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME);
        *tail = &fgpl, tail = &fgpl.pNext;
    }
    if (has_extension(dext, "VK_EXT_dynamic_rendering_unused_attachments")) {
        // Draws leave color slots NULL while the pipeline keeps their formats (NVN's targets come and go).
        dexts.push_back("VK_EXT_dynamic_rendering_unused_attachments");
        *tail = &fdu, tail = &fdu.pNext;
    }
    if (has_extension(dext, "VK_EXT_index_type_uint8")) {
        dexts.push_back("VK_EXT_index_type_uint8");
        *tail = &fu8, tail = &fu8.pNext;
    }
    if (has_extension(dext, "VK_EXT_depth_clip_control")) {
        dexts.push_back("VK_EXT_depth_clip_control");
        *tail = &fclip, tail = &fclip.pNext;
    }
    if (has_extension(dext, "VK_KHR_portability_subset")) {
        dexts.push_back("VK_KHR_portability_subset");
        *tail = &fport, tail = &fport.pNext;
    }
    // [FAST6-EDS3] Probe EDS3 and dynamic vertex input when NX_DYNAMIC_PIPELINE_STATE=1.
    const char* dynamic_state_env = std::getenv("NX_DYNAMIC_PIPELINE_STATE");
    const bool dynamic_state_requested = dynamic_state_env && !std::strcmp(dynamic_state_env, "1");
    const bool eds3_want = dynamic_state_requested && fast6_eds3_want_eds3();
    const bool dyn_vi_want = dynamic_state_requested && fast6_eds3_want_dyn_vi();
    const bool eds3_ext_avail = eds3_want && has_extension(dext, VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
    const bool dyn_vi_ext_avail = dyn_vi_want && has_extension(dext, VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT feds3{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT};
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT fvids{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT};
    if (eds3_ext_avail) {
        dexts.push_back(VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME);
        *tail = &feds3;
        tail = &feds3.pNext;
    }
    if (dyn_vi_ext_avail) {
        dexts.push_back(VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);
        *tail = &fvids;
        tail = &fvids.pNext;
    }
    p_vkGetPhysicalDeviceFeatures2(g_physical, &features);  // fills every chained struct with what it supports
    // [FAST6-EDS3] Keep only the 6 EDS3 sub-features we actually drive dynamically.
    if (eds3_ext_avail) {
        const VkPhysicalDeviceExtendedDynamicState3FeaturesEXT probed = feds3;
        feds3 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT};
        feds3.pNext = probed.pNext;
        feds3.extendedDynamicState3PolygonMode = probed.extendedDynamicState3PolygonMode;
        feds3.extendedDynamicState3DepthClampEnable = probed.extendedDynamicState3DepthClampEnable;
        feds3.extendedDynamicState3AlphaToCoverageEnable = probed.extendedDynamicState3AlphaToCoverageEnable;
        feds3.extendedDynamicState3ColorBlendEnable = probed.extendedDynamicState3ColorBlendEnable;
        feds3.extendedDynamicState3ColorBlendEquation = probed.extendedDynamicState3ColorBlendEquation;
        feds3.extendedDynamicState3ColorWriteMask = probed.extendedDynamicState3ColorWriteMask;
    }
    // The optional RT chain was queried separately and narrowed to required bits.
    ray_queries.append(dexts, tail);
    native_reflections.append(dexts, tail);
    if (ray_query_requested) log("nvn/vk: ray queries %s", ray_queries.reason());
    if(native_requested)log("nvn/vk: native reflection features %s",native_reflections.reason());
    // Enable only buffer robustness2. Image/null-descriptor behavior is unchanged.
    robust2.robustImageAccess2=VK_FALSE;robust2.nullDescriptor=VK_FALSE;
    f13.robustImageAccess=VK_FALSE;
    const uint64_t robust_alignment=std::max<uint64_t>(16,std::max(robust2_props.robustUniformBufferAccessSizeAlignment,robust2_props.robustStorageBufferAccessSizeAlignment));
    const uint64_t bounded_alignment=robust2.robustBufferAccess2&&features.features.robustBufferAccess&&
        robust2_props.robustUniformBufferAccessSizeAlignment&&robust2_props.robustStorageBufferAccessSizeAlignment&&
        robust_alignment<=256&&!(robust_alignment&(robust_alignment-1))?robust_alignment:0;
    g_compact_uniform_alignment=compact_requested?bounded_alignment:0;
    g_native_vertex_robustness=native_capture_requested&&bounded_alignment;
    robust2.robustBufferAccess2=(g_compact_uniform_alignment||g_native_vertex_robustness)?VK_TRUE:VK_FALSE;
    const char* robust_env = std::getenv("NX_ROBUST_ACCESS");
    if (robust_env && robust_env[0] == '0' && robust_env[1] == '\0' &&
        !compact_requested && !native_capture_requested) {
        features.features.robustBufferAccess = VK_FALSE;
        log("nvn/vk: robustBufferAccess disabled (NX_ROBUST_ACCESS=0)");
    }
    if(native_capture_requested)log("nvn/vk: native vertex bounded storage robustness2 %s",g_native_vertex_robustness?"enabled":"unavailable: capture rejected");
    if(compact_requested)log("nvn/vk: compact uniforms %s; robust2 %u, UBO alignment %llu, SSBO alignment %llu, upload alignment %llu",
        g_compact_uniform_alignment?"enabled":"unavailable: original padding retained",robust2.robustBufferAccess2,
        (unsigned long long)robust2_props.robustUniformBufferAccessSizeAlignment,(unsigned long long)robust2_props.robustStorageBufferAccessSizeAlignment,(unsigned long long)g_compact_uniform_alignment);
    log("nvn/vk: shaderDrawParameters %u, dynamicRendering %u, dynamicRenderingUnusedAttachments %u",
        f11.shaderDrawParameters, f13.dynamicRendering, fdu.dynamicRenderingUnusedAttachments);
    g_depth_clip_control = fclip.depthClipControl;
    g_features = features.features;
    g_pipeline_libraries = gpl.graphicsPipelineLibraryFastLinking && fgpl.graphicsPipelineLibrary;
    log("nvn/vk: graphics pipeline libraries %s (extensions %u, fast linking %u, feature %u; NX_PIPELINE_LIBRARIES=0 disables)",
        g_pipeline_libraries ? "enabled" : "disabled: monolithic fallback", unsigned(gpl_extensions),
        gpl.graphicsPipelineLibraryFastLinking, fgpl.graphicsPipelineLibrary);
    // NX_ASTC_DECODE=1|linear|srgb: the CPU decoder even where the GPU has ASTC (to compare the two on one GPU).
    set_astc_native(g_features.textureCompressionASTC_LDR);
    log("nvn/vk: ASTC %s", astc_native() ? "native" : "decoded to RGBA8 at upload (no textureCompressionASTC_LDR)");
    log("nvn/vk: depthClamp %u, depthBiasClamp %u, depthBounds %u, depth clip control %u (extension %u)",
        g_features.depthClamp, g_features.depthBiasClamp, g_features.depthBounds, g_depth_clip_control,
        has_extension(dext, "VK_EXT_depth_clip_control") ? 1u : 0u);
    log("nvn/vk: portability: format reinterpretation %u, format swizzle %u", fport.fields[2], fport.fields[3]);
    log_device_caps(g_physical, dext);  // nvn_caps.cpp
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = g_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = uint32_t(dexts.size());
    dci.ppEnabledExtensionNames = dexts.data();
    dci.pNext = &features;
    if (!check(p_create_device(g_physical, &dci, nullptr, &g_device), "vkCreateDevice")) return false;
    const bool dynamic_state_enabled=configure_pipeline_dynamic_state(g_device,vk_device_proc(),props.apiVersion,dynamic_state_requested);
    log("nvn/vk: dynamic pipeline raster/depth/stencil state %s (Vulkan 1.3; NX_DYNAMIC_PIPELINE_STATE=1)",
        dynamic_state_enabled?"enabled":"disabled: original static state");
    if(dynamic_state_requested&&!dynamic_state_enabled){
        log("nvn/vk: requested dynamic pipeline state unavailable; refusing incompatible recipe mode");
        return false;
    }
    // [FAST6-EDS3] Resolve EDS3 + dynamic vertex input PFNs (each gated on feature + non-null PFN).
    g_fast6_eds3.reset();
    if (dynamic_state_enabled) {
        auto gdpa = vk_device_proc();
        if (eds3_ext_avail && gdpa) {
            if (feds3.extendedDynamicState3PolygonMode) {
                g_fast6_eds3.cmd_set_polygon_mode =
                    reinterpret_cast<PFN_vkCmdSetPolygonModeEXT>(gdpa(g_device, "vkCmdSetPolygonModeEXT"));
                g_fast6_eds3.polygon_mode = g_fast6_eds3.cmd_set_polygon_mode != nullptr;
            }
            if (feds3.extendedDynamicState3DepthClampEnable) {
                g_fast6_eds3.cmd_set_depth_clamp_enable =
                    reinterpret_cast<PFN_vkCmdSetDepthClampEnableEXT>(gdpa(g_device, "vkCmdSetDepthClampEnableEXT"));
                g_fast6_eds3.depth_clamp_enable = g_fast6_eds3.cmd_set_depth_clamp_enable != nullptr;
            }
            if (feds3.extendedDynamicState3AlphaToCoverageEnable) {
                g_fast6_eds3.cmd_set_alpha_to_coverage_enable =
                    reinterpret_cast<PFN_vkCmdSetAlphaToCoverageEnableEXT>(
                        gdpa(g_device, "vkCmdSetAlphaToCoverageEnableEXT"));
                g_fast6_eds3.alpha_to_coverage_enable = g_fast6_eds3.cmd_set_alpha_to_coverage_enable != nullptr;
            }
            if (feds3.extendedDynamicState3ColorBlendEnable) {
                g_fast6_eds3.cmd_set_color_blend_enable =
                    reinterpret_cast<PFN_vkCmdSetColorBlendEnableEXT>(gdpa(g_device, "vkCmdSetColorBlendEnableEXT"));
                g_fast6_eds3.color_blend_enable = g_fast6_eds3.cmd_set_color_blend_enable != nullptr;
            }
            if (feds3.extendedDynamicState3ColorBlendEquation) {
                g_fast6_eds3.cmd_set_color_blend_equation =
                    reinterpret_cast<PFN_vkCmdSetColorBlendEquationEXT>(
                        gdpa(g_device, "vkCmdSetColorBlendEquationEXT"));
                g_fast6_eds3.color_blend_equation = g_fast6_eds3.cmd_set_color_blend_equation != nullptr;
            }
            if (feds3.extendedDynamicState3ColorWriteMask) {
                g_fast6_eds3.cmd_set_color_write_mask =
                    reinterpret_cast<PFN_vkCmdSetColorWriteMaskEXT>(gdpa(g_device, "vkCmdSetColorWriteMaskEXT"));
                g_fast6_eds3.color_write_mask = g_fast6_eds3.cmd_set_color_write_mask != nullptr;
            }
        }
        if (dyn_vi_ext_avail && gdpa && fvids.vertexInputDynamicState) {
            g_fast6_eds3.cmd_set_vertex_input =
                reinterpret_cast<PFN_vkCmdSetVertexInputEXT>(gdpa(g_device, "vkCmdSetVertexInputEXT"));
            g_fast6_eds3.vertex_input = g_fast6_eds3.cmd_set_vertex_input != nullptr;
        }
        g_fast6_eds3.rebuild_dynamic_state_list();
        log("nvn/vk: [FAST6-EDS3] polygon=%u depthClamp=%u alphaToCov=%u blendEn=%u blendEq=%u writeMask=%u dynVI=%u (dynStates=%u; NX_EDS3=0 / NX_DYN_VERTEX_INPUT=0 disable)",
            unsigned(g_fast6_eds3.polygon_mode), unsigned(g_fast6_eds3.depth_clamp_enable),
            unsigned(g_fast6_eds3.alpha_to_coverage_enable), unsigned(g_fast6_eds3.color_blend_enable),
            unsigned(g_fast6_eds3.color_blend_equation), unsigned(g_fast6_eds3.color_write_mask),
            unsigned(g_fast6_eds3.vertex_input), g_fast6_eds3.dynamic_state_count);
    }
    g_ray_queries = ray_queries.enabled();
    g_native_reflection_features=native_reflections.enabled();
    g_mirror_clamp_to_edge=mirror_clamp_to_edge;
    log("nvn/vk: sampler mirror clamp to edge %s",mirror_clamp_to_edge?"enabled (VK_KHR_sampler_mirror_clamp_to_edge)":"unsupported: mirror-clamp samplers fail-stop");
    p_vkGetDeviceQueue(g_device, g_family, 0, &g_queue);

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = g_family;
    p_vkCreateCommandPool(g_device, &pci, nullptr, &g_pool);
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = g_pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    p_vkAllocateCommandBuffers(g_device, &cai, &g_cb);
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    p_vkCreateFence(g_device, &fci, nullptr, &g_fence);
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    p_vkCreateSemaphore(g_device, &sci, nullptr, &g_acquired);

    // A busy submit reached 67 MB (uniforms padded to 4 KB, storage to 64 KB). Android: 128 MB, half, for an 8 GB
    // phone (docs/nvn/android-perf/MEMORY.md: the phone never filled it; big uploads have staging buffers, #72).
#if defined(__ANDROID__)
    if(!preparation_only)make_upload_buffer(128ull << 20);
#else
    if(!preparation_only)make_upload_buffer(256ull << 20);
#endif
    if(!preparation_only)nx::nvn::static_upload_cache_init(g_device, g_memory);
    if (!preparation_only&&(async_gpu() || synchronous_chunks())) // PATCH-SYNC-CHUNKS
        frame_init(g_pool, g_family, g_upload, g_upload_ptr, g_upload_size);
    if (!preparation_only&&!async_gpu())
        g_descriptors = make_descriptor_pool();
    log("nvn/vk: %s, Vulkan %u.%u, queue family %u", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
        VK_API_VERSION_MINOR(props.apiVersion), g_family);
    g_failed = false;
    g_ready = true;
    if (!p_vkCmdExecuteCommands && vk_device_proc()) {
        p_vkCmdExecuteCommands = reinterpret_cast<PFN_vkCmdExecuteCommands>(
            vk_device_proc()(g_device, "vkCmdExecuteCommands"));
    }
    if(parallel_upload_prepare_on())parallel_upload_preparer(); // bounded workers ready before first large copy
    return true;
}

// The window's surface, and the swapchain format from what the surface offers: B8G8R8A8_UNORM (the Mac), else
// R8G8B8A8_UNORM (Android surfaces offer no BGRA: a swapchain made with it showed nothing on a Galaxy S23), else the
// first. A new Android window (the app back from home or the lock screen) needs a new surface (gpu_present).
void* g_window = nullptr;
uint64_t g_window_gen = 0;
bool make_surface() {
    if (g_surface) p_vkDestroySurfaceKHR(g_instance, g_surface, nullptr);
    if (g_window) plat::release_window(g_window);
    g_surface = VK_NULL_HANDLE;
    g_window = plat::create_window();  // waits for a window (Android); the generation is read once it is there
    g_window_gen = plat::window_generation();
    uint64_t surface = 0;
    if (!check(VkResult(plat::vulkan_create_surface(g_instance, g_window, &surface, g_gipa)), "surface")) return false;
    g_surface = reinterpret_cast<VkSurfaceKHR>(surface);
    uint32_t n = 0;
    p_vkGetPhysicalDeviceSurfaceFormatsKHR(g_physical, g_surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(n);
    p_vkGetPhysicalDeviceSurfaceFormatsKHR(g_physical, g_surface, &n, formats.data());
    auto offered = [&](VkFormat f) {
        for (const VkSurfaceFormatKHR& x : formats)
            if (x.format == f) return true;
        return false;
    };
    g_sc_format = offered(VK_FORMAT_B8G8R8A8_UNORM)   ? VK_FORMAT_B8G8R8A8_UNORM
                  : offered(VK_FORMAT_R8G8B8A8_UNORM) ? VK_FORMAT_R8G8B8A8_UNORM
                  : n                                  ? formats[0].format
                                                       : VK_FORMAT_B8G8R8A8_UNORM;
    log("nvn/vk: surface: %u formats offered, swapchain format %d", n, int(g_sc_format));
    return true;
}

bool make_swapchain() {
    if (g_swapchain) {
        if (async_gpu()) frame_wait_all();
        fg_present_thread_drain();
        p_vkDeviceWaitIdle(g_device);
        present_pass_release();
        p_vkDestroySwapchainKHR(g_device, g_swapchain, nullptr);
        g_swapchain = VK_NULL_HANDLE;
        g_present_semaphores.clear([](VkSemaphore semaphore){p_vkDestroySemaphore(g_device,semaphore,nullptr);});
    }
    VkSurfaceCapabilitiesKHR caps{};
    p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_physical, g_surface, &caps);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        uint32_t w = 0, h = 0;
        plat::window_size(w, h);
        extent = {w ? w : 1280, h ? h : 720};
    }
    if (!extent.width || !extent.height) return false;  // minimized
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = g_surface;
    ci.minImageCount = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = g_sc_format;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    // The present pass (nvn_present.cpp) draws the picture pre-rotated: the images are in the display's own
    // orientation (portrait on a phone held sideways). Without it the images stay upright (the Mac: identity).
    bool sideways = caps.currentTransform & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);
    bool pass = present_pass_wanted() && !present_pass_failed();
    g_sc_current = caps.currentExtent;
    if (pass && sideways && extent.width > extent.height) std::swap(extent.width, extent.height);
    if (!pass && (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR))
        ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    // Some drivers report maxImageExtent in the other orientation: the larger side bounds both.
    uint32_t most = std::max(caps.maxImageExtent.width, caps.maxImageExtent.height);
    if (most) extent.width = std::min(extent.width, most), extent.height = std::min(extent.height, most);
    ci.imageExtent = extent;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & ci.compositeAlpha))
        for (VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                              VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
            if (caps.supportedCompositeAlpha & a) {
                ci.compositeAlpha = a;
                break;
            }
    log("nvn/vk: surface %ux%u (current %ux%u), transform %u of %#x, composite alpha %#x of %#x, usage %#x",
        extent.width, extent.height, caps.currentExtent.width, caps.currentExtent.height, unsigned(caps.currentTransform),
        caps.supportedTransforms, unsigned(ci.compositeAlpha), caps.supportedCompositeAlpha,
        caps.supportedUsageFlags);
    // The game paces itself on its vsync event (hle_vi.cpp, 60 Hz): a FIFO present also waited for the display's own
    // refresh, two clocks drifting against each other (stutter near 60 fps, docs/nvn/DEBUG.md #33). MAILBOX never
    // blocks and shows the newest frame at each refresh; else IMMEDIATE (MoltenVK: no display sync in the Metal
    // layer, the macOS compositor still shows whole frames at its refresh), FIFO last. NX_FIFO=1: FIFO (DEBUG.md #62).
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t modes_n = 0;
    p_vkGetPhysicalDeviceSurfacePresentModesKHR(g_physical, g_surface, &modes_n, nullptr);
    std::vector<VkPresentModeKHR> modes(modes_n);
    p_vkGetPhysicalDeviceSurfacePresentModesKHR(g_physical, g_surface, &modes_n, modes.data());
    auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    if (!std::getenv("NX_FIFO")) {
        if (has(VK_PRESENT_MODE_MAILBOX_KHR))
            ci.presentMode = VK_PRESENT_MODE_MAILBOX_KHR;
        else if (has(VK_PRESENT_MODE_IMMEDIATE_KHR))
            ci.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    static const char* const mode_names[] = {"IMMEDIATE", "MAILBOX", "FIFO", "FIFO_RELAXED"};
    log("nvn/vk: present mode %s (%u modes offered)", ci.presentMode <= 3 ? mode_names[ci.presentMode] : "?", modes_n);
    ci.clipped = VK_TRUE;
    if (!check(p_vkCreateSwapchainKHR(g_device, &ci, nullptr, &g_swapchain), "vkCreateSwapchainKHR")) return false;
    uint32_t n = 0;
    p_vkGetSwapchainImagesKHR(g_device, g_swapchain, &n, nullptr);
    g_sc_images.resize(n);
    p_vkGetSwapchainImagesKHR(g_device, g_swapchain, &n, g_sc_images.data());
    g_sc_extent = extent;
    g_sc_transform = ci.preTransform;
    if(!g_present_semaphores.reset(n,[](VkSemaphore& semaphore){
        VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};VkSemaphore created{};
        if(p_vkCreateSemaphore(g_device,&ci,nullptr,&created)!=VK_SUCCESS)return false;
        semaphore=created;return true;
    },[](VkSemaphore semaphore){p_vkDestroySemaphore(g_device,semaphore,nullptr);})){p_vkDestroySwapchainKHR(g_device,g_swapchain,nullptr);g_swapchain=VK_NULL_HANDLE;return false;}
    log("nvn/vk: presentation synchronization: %u image-indexed semaphores",n);
    bool drawn = pass && present_pass_targets(g_sc_format, g_sc_images, extent, ci.preTransform);
    if (pass && !drawn && present_pass_failed()) {  // the pass is out: an upright swapchain for the blit
        log("nvn/vk: present pass failed: swapchain made again for the blit");
        return make_swapchain();
    }
    log("nvn/vk: swapchain %ux%u, %u images, transform %u, %s", extent.width, extent.height, n,
        unsigned(ci.preTransform), drawn ? "drawn by the present pass" : "blitted");
    return true;
}

}  // namespace

std::recursive_mutex& gpu_lock() { return g_gpu; }
std::mutex& vk_queue_mutex() { return g_vk_queue_mu; }
PFN_vkCmdExecuteCommands vk_cmd_execute_commands() { return p_vkCmdExecuteCommands; }

#ifdef NX_PIPELINE_PREPARATION_FIXTURE
void upload_workload_fixture_flush(){
    if(auto* capture=upload_workload_capture())capture->presented(123,1200,1,0);
    flush_present_samples();
}
#endif

void record_present_interval(uint32_t interval) { g_present_interval = interval; }

void gpu_shutdown() {
    std::lock_guard lk(g_gpu);
    parallel_replay_shutdown();
    nx::nvn::static_upload_cache_shutdown(g_device);
    fg_shutdown(g_device);
}

void save_pipeline_cache_on_exit() {
    // WM_CLOSE runs on the window thread. Serialize with graphics/compute pipeline
    // creation; saving here cannot interrupt an otherwise healthy presented frame.
    std::lock_guard lk(g_gpu);
    pipeline_recipe_save();
    reflection_scene_capture_save();
    live_reflections_shutdown();
    nx::file_metadata_profile_save();
    flush_present_samples();
    resource_stall_save();
    image_reuse_log();staging_reuse_log();
    module_variants_save();
    module_variants_log();
    synchronous_chunks_log();
    replay::lookup_hint_log();
    replay::descriptor_input_validation_log();
    if(const char* path=temporal_audit_path()){
        auto& inventory=temporal_input_inventory();
        if(inventory.size())if(FILE* file=plat::fopen_utf8(path,"wb")){
            const bool written=inventory.write(file);const bool closed=std::fclose(file)==0;
            log("temporal inputs: %s %zu metadata records (limit %zu, evicted %llu); motion vectors NOT verified; no GPU readback",
                written&&closed?"saved":"failed to save",inventory.size(),inventory.limit,(unsigned long long)inventory.evicted());
        }
    }
    extern void gpl_prewarm_shutdown();
    gpl_prewarm_shutdown();
    pipeline_cache_save();
    if (descriptor_cache_trace_on()) {
        auto& trace = descriptor_cache_trace();
        if (trace.save()) log("descriptor trace: saved %llu of %llu events at normal close",
            (unsigned long long)trace.retained(), (unsigned long long)trace.total());
        else log("descriptor trace: failed to save at normal close");
    }
    nx::nvn::static_upload_cache_log();
    fg_shutdown(g_device);
}

VkDevice vk_device() { return g_device; }
PFN_vkGetDeviceProcAddr vk_device_proc(){
    return g_gipa?reinterpret_cast<PFN_vkGetDeviceProcAddr>(reinterpret_cast<PFN_vkGetInstanceProcAddr>(g_gipa)(g_instance,"vkGetDeviceProcAddr")):nullptr;
}
const uint8_t* mapped_upload_bytes(VkBuffer buffer,uint64_t offset,uint64_t bytes){
    if(buffer!=g_upload||!g_upload_ptr||offset>g_upload_size||bytes>g_upload_size-offset)return nullptr;
    return g_upload_ptr+offset;
}
bool vk_ray_queries() { return g_ray_queries; }
bool vk_native_reflection_features(){return g_native_reflection_features;}
bool vk_native_vertex_robustness(){return g_native_vertex_robustness;}
bool pipeline_preparation_device_init(){return init();}
VkPhysicalDevice vk_physical() { return g_physical; }
VkQueue vk_queue() { return g_queue; }
uint32_t vk_queue_family() { return g_family; }
bool vk_depth_clip_control() { return g_depth_clip_control; }
bool vk_mirror_clamp_to_edge() { return g_mirror_clamp_to_edge; }
const VkPhysicalDeviceFeatures& vk_features() { return g_features; }
Fast6Eds3State& fast6_eds3() { return g_fast6_eds3; }
uint64_t compact_uniform_alignment(){return g_compact_uniform_alignment;}
bool vk_graphics_pipeline_libraries() { return g_pipeline_libraries; }

uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t k = 0; k < g_memory.memoryTypeCount; k++)
        if ((bits >> k) & 1 && (g_memory.memoryTypes[k].propertyFlags & want) == want) return k;
    return 0;
}

// PATCH-SYNC-UPLOAD-STAGING: capacity/usage of the allocator upload_alloc uses.
uint64_t upload_capacity() { return async_gpu() ? frame_ring_size() : g_upload_size; }
uint64_t upload_bytes_used() { return async_gpu() ? frame_upload_used() : g_upload_used; }
namespace { uint64_t g_upload_overwrites=0,g_submit_upload_overwrites=0; }
uint64_t upload_overwrite_generation(){return g_upload_overwrites;}
bool upload_submit_unwrapped(){return g_submit_upload_overwrites==g_upload_overwrites;}
void upload_note_overwrite(){++g_upload_overwrites;}

Upload upload_alloc(uint64_t size, uint64_t align) {
    if (async_gpu()) return frame_upload_alloc(size, align);
    uint64_t at = (g_upload_used + align - 1) & ~(align - 1);
    if (at + size > g_upload_size) {
        log("nvn/vk: upload buffer full (%llu + %llu bytes)", (unsigned long long)at, (unsigned long long)size);
        at = 0;  // wraps: this submit's earlier data may be overwritten (grow the buffer when this shows)
        upload_note_overwrite();
        replay::dedup_reset();  // shared copies may be among them
    }
    g_upload_used = at + size;
    return {g_upload, at, g_upload_ptr + at};
}

Upload upload(const void* data, uint64_t size, uint64_t align) {
    Upload u = upload_alloc(size, align);
    if (data && size) std::memcpy(u.ptr, data, size);
    return u;
}

VkDescriptorSet descriptor_set(VkDescriptorSetLayout layout) {
    if (async_gpu()) return frame_descriptor_set(layout);
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g_descriptors;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (p_vkAllocateDescriptorSets(g_device, &ai, &set) != VK_SUCCESS) log("nvn/vk: descriptor pool exhausted");
    return set;
}

VkDescriptorPool make_descriptor_pool() {
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 65536}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16384},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 65536}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4096},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1024}, {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1024},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 65536}};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 32768;
    dpi.poolSizeCount = uint32_t(sizeof sizes / sizeof sizes[0]);
    dpi.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    p_vkCreateDescriptorPool(g_device, &dpi, nullptr, &pool);
    return pool;
}

namespace {

void make_upload_buffer(uint64_t size) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size;
    bi.usage = kUploadUsage;
    p_vkCreateBuffer(g_device, &bi, nullptr, &g_upload);
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(g_device, g_upload, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    uint64_t rebar_heap = 0;
    const uint32_t rebar_idx = rebar_memory_type(req.memoryTypeBits, &rebar_heap);
    if (rebar_idx != UINT32_MAX) {
        ai.memoryTypeIndex = rebar_idx;
        log("nvn/vk: upload ring %llu MiB using ReBAR memory type %u (heap %.2f GiB)",
            (unsigned long long)(size >> 20), rebar_idx, double(rebar_heap) / double(1024ULL << 20));
    } else {
        ai.memoryTypeIndex = upload_memory_type(req.memoryTypeBits);  // nvn_caps.cpp (NX_RING_CACHED)
        log("nvn/vk: upload ring %llu MiB using fallback memory type %u (ReBAR unavailable or disabled)",
            (unsigned long long)(size >> 20), ai.memoryTypeIndex);
    }
    const bool has_cached =
        (g_memory.memoryTypes[ai.memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0;
    set_upload_ring_uncached_wc(!has_cached);
    p_vkAllocateMemory(g_device, &ai, nullptr, &g_upload_memory);
    p_vkBindBufferMemory(g_device, g_upload, g_upload_memory, 0);
    void* p = nullptr;
    p_vkMapMemory(g_device, g_upload_memory, 0, VK_WHOLE_SIZE, 0, &p);
    g_upload_ptr = static_cast<uint8_t*>(p);
    g_upload_size = size;
}

bool begin(bool replay = false) {
    // PATCH-SYNC-CHUNKS: presentation keeps its own original command buffer.
    static const VkCommandBuffer legacy_cb = g_cb;
    if (async_gpu() || (replay && synchronous_chunks()))
        return (g_cb = frame_begin(replay)) != VK_NULL_HANDLE;
    g_cb = legacy_cb;
    p_vkResetCommandBuffer(g_cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    const bool ok=check(p_vkBeginCommandBuffer(g_cb,&bi),"vkBeginCommandBuffer");
    if (ok) {counter_queries_discard(g_cb);frame_legacy_begin();}
    return ok;
}

// Where the submitting thread's time goes, logged with the draw stats, per presented frame: the replay (recording
// into Vulkan), vkQueueSubmit (Metal encoding happens inside it), fences waited for, the rest of gpu_submit (object
// drain, image frees, write-backs), and gpu_present as a whole; bytes through the upload buffer.
struct Timing {
    uint64_t submits = 0, replay_ns = 0, encode_ns = 0, fence_ns = 0, submit_ns = 0, present_ns = 0, upload_bytes = 0;
} g_timing;
struct ReplayThreadTiming {uint64_t cpu=0,wall=0,samples=0,unavailable=0;} g_replay_thread_timing;
bool replay_thread_timing_on(){static const bool on=[](){const char* e=std::getenv("NX_REPLAY_THREAD_CPU");return e&&e[0]=='1';}();return on;}

bool end_and_wait(VkSemaphore wait, VkSemaphore signal) {
    batch_upload_flush();
    uint64_t t0 = plat::monotonic_ns();
    if(!check(p_vkEndCommandBuffer(g_cb),"vkEndCommandBuffer")){
        if(p_vkResetCommandBuffer(g_cb,0)!=VK_SUCCESS)gpu_hung("failed to abandon command buffer");
        counter_queries_discard(g_cb);frame_legacy_retire(false);return false;
    }
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g_cb;
    if (wait) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &wait;
        si.pWaitDstStageMask = &stage;
    }
    if (signal) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &signal;
    }
    if(!check(p_vkResetFences(g_device, 1, &g_fence),"vkResetFences")){
        if(p_vkResetCommandBuffer(g_cb,0)!=VK_SUCCESS)gpu_hung("failed to abandon command buffer");
        counter_queries_discard(g_cb);frame_legacy_retire(false);return false;
    }
    bool queued;
    {
        std::lock_guard<std::mutex> ql(vk_queue_mutex());
        queued = check(p_vkQueueSubmit(g_queue, 1, &si, g_fence), "vkQueueSubmit");
    }
    uint64_t t1 = plat::monotonic_ns();
    // PATCH-SUBMIT-TIMING: log every submit's encode and its fence wait above 250 ms, so a frame that stalls in the
    // driver (a submit that never completes) is told apart from one that stalls in the guest. Nothing here assumes the
    // fence completes: the timeout below turns a hung submit into a logged GPU hang, which the port can report.
    // 2 s at most: a frame's work takes milliseconds; longer is a shader that does not end.
    if (queued) {
        VkResult w = p_vkWaitForFences(g_device, 1, &g_fence, VK_TRUE, fence_timeout_ns());
        uint64_t waited = plat::monotonic_ns() - t1;
        if (waited > 250'000'000ull)
            log("nvn/vk: submit fence waited %.1f ms (encode %.1f ms, wait %s signal %s)", double(waited) / 1e6,
                double(t1 - t0) / 1e6, wait ? "set" : "none", signal ? "set" : "none");
        if (w == VK_TIMEOUT) gpu_hung("a submit did not finish in 2 s");
        if(w!=VK_SUCCESS)gpu_hung("submit fence failed; resources cannot retire");
        counter_queries_collect(g_cb);
        frame_legacy_retire(true);
    } else {
        if(p_vkResetCommandBuffer(g_cb,0)!=VK_SUCCESS)gpu_hung("failed to abandon unqueued command buffer");
        counter_queries_discard(g_cb);
        frame_legacy_retire(false);
    }
    frame_times().encode_ns += t1 - t0, frame_times().fence_ns += plat::monotonic_ns() - t1;
    return queued;
}

bool render_stats_enabled() {
    static const bool on = [] { const char* e = std::getenv("NX_RENDER_STATS"); return e && e[0] == '1'; }();
    return on;
}

void log_timing(uint64_t frames) {
    auto ms = [&](uint64_t ns) { return double(ns) / 1e6 / double(frames); };
    static uint64_t last = 0;  // wall clock: the real frame rate
    uint64_t now = plat::monotonic_ns();
    double fps = last ? double(frames) * 1e9 / double(now - last) : 0.0;
    last = now;
    const Timing& t = g_timing;
    uint64_t known = t.replay_ns + t.encode_ns + t.fence_ns;
    if (render_stats_enabled() || frame_csv_path()) log("nvn/vk: per frame over %llu: %.1f fps, %.1f submits, replay %.2f ms, submit (encode) %.2f ms, fence wait "
        "%.2f ms, other %.2f ms, present %.2f ms, upload %.2f MB",
        (unsigned long long)frames, fps, double(t.submits) / double(frames), ms(t.replay_ns), ms(t.encode_ns),
        ms(t.fence_ns), ms(t.submit_ns > known ? t.submit_ns - known : 0), ms(t.present_ns),
        double(t.upload_bytes) / 1e6 / double(frames));
    static const bool gpu_stats = std::getenv("NX_GPU_PROFILE") != nullptr;
    if (render_stats_enabled() || gpu_stats) frame_log(frames);
    cpu_replay_profile_log(frames);
    if(replay_thread_timing_on()){
        const auto& r=g_replay_thread_timing;
        log("thread replay: %.3f CPU ms/frame, %.3f wall ms/frame, %.2f samples/frame; %llu unavailable; thread CPU excludes scheduler/driver waits; wall includes chunk submission/waits",
            double(r.cpu)/double(frames)/1e6,double(r.wall)/double(frames)/1e6,double(r.samples)/double(frames),(unsigned long long)r.unavailable);
        g_replay_thread_timing={};
    }
    replay::descriptor_input_validation_log();
    creation_log(frames);  // pipelines and ASTC decodes of the window; saves the pipeline cache now and then
    g_timing = {};
}

// gpu_present's time, whatever way it returns.
struct PresentTimer {
    uint64_t t0 = plat::monotonic_ns();
    ~PresentTimer() {
        const uint64_t now = plat::monotonic_ns();
        g_timing.present_ns += now - t0;
    }
};

}  // namespace

uint64_t draw_take_dump_request();          // nvn_draw.cpp

namespace {
std::shared_ptr<const DeferredValues> g_deferred;  // the submit being replayed (replay thread only)
}
const DeferredValues* current_deferred() { return g_deferred.get(); }

void gpu_submit(const std::vector<std::shared_ptr<CmdList>>& lists, std::shared_ptr<const DeferredValues> deferred) {
    g_deferred = std::move(deferred);
    std::lock_guard lk(g_gpu);
    // NX_SHADER_STATS: a submit that reflects/paches/compiles on first use blocks the loop that waits for it, and
    // there is no present log until it returns. Start/end lines bracket it, so a start without an end is the stall.
    const bool stats_on = host_stats_on();
    const uint64_t stats_frame = nx::g_frame.load();
    const HostStatsSnapshot stats_before = stats_on ? host_stats_snapshot() : HostStatsSnapshot{};
    const uint64_t stats_draws_before = replay::g_stats.total;
    const uint64_t stats_replay_before = g_timing.replay_ns, stats_fence_before = g_timing.fence_ns;
    static uint64_t stats_submits = 0;
    const bool stats_start = stats_on && stats_frame >= 1 && stats_frame < 300;
    if (stats_start)
        log("NSUB start f=%llu lists=%zu draws=%llu refl=%llu modules=%llu pipes=%llu", (unsigned long long)stats_frame,
            lists.size(), (unsigned long long)replay::g_stats.total, (unsigned long long)stats_before.reflect_calls,
            (unsigned long long)stats_before.module_calls, (unsigned long long)stats_before.pipe_builds);
    uint64_t t_in = plat::monotonic_ns();
    // NX_SHADER_STATS: the submit's phases, so a slow one is not just "not replay and not the fence". 0 pre, 1 setup,
    // 2 replay, 3 wait, 4 write-backs, 5 profile/dump.
    uint64_t ph[8] = {};
    ph[0] = t_in;
    const FrameTimes f_in = frame_times();
    uint64_t lists_epoch = 0;
    for (auto& l : lists) lists_epoch = std::max(lists_epoch, l->epoch);
    ReplayScope replay(lists_epoch);  // the texture mark (#55, #57), then drain_objects (under the GPU lock, #50)
    if (!init()) return;
    CpuReplaySession cpu_profile(g_frame.load(std::memory_order_relaxed));
    bool async = async_gpu();
    if (!async) {  // the previous submit was waited for: all of it is free
        free_retired_images(UINT64_MAX);
        p_vkResetDescriptorPool(g_device, g_descriptors, 0);
        g_upload_used = 0;
        maintain_image_residency(); // no main command buffer is recording yet
    } else if (pipelined()) {  // what the retired submits were the last to use (they free nothing themselves)
        free_retired_images(frame_completed());
    }
    if (!begin(true)) return;
    const uint64_t ww_t0 = plat::monotonic_ns();
    nx::nvn::ww_on_submit(async ? frame_completed() : UINT64_MAX, frame_pending_serial());
    const uint64_t ww_ns = plat::monotonic_ns() - ww_t0;
    g_submit_upload_overwrites=g_upload_overwrites;
    draw_begin_submit();
    rdoc_capture_begin(stats_frame, lists);  // opt-in only; inspect the same nested-list snapshots as replay
    gpu_profile_begin(g_cb);
    zero_draws_begin_submit(g_cb);
    ph[1] = plat::monotonic_ns();
    // Pipelined: the part up to the last dispatch is queued as soon as it is recorded (nvn_frames.cpp). Not with the
    // profile or the zero-draw queries: they span the submit, which is then waited for whole.
    size_t split_after = gpu_profile_on() || zero_draws_on() ? SIZE_MAX : frame_plan_split(lists);
    uint64_t t0 = plat::monotonic_ns();
    const FrameTimes f0 = frame_times();
    const bool thread_timing=replay_thread_timing_on();uint64_t thread_start=0;
    const bool thread_start_valid=thread_timing&&thread_cpu_ns(thread_start);
    Targets st;
    for (size_t k = 0; k < lists.size(); k++) {
        replay_list(g_cb, st, *lists[k], 0);
        // After the last list with a dispatch, unless nothing follows it (replay_list may have split inside a list).
        g_cb = k == split_after && k + 1 < lists.size() ? frame_split(g_cb) : frame_cb(g_cb);
    }
    draw_end_rendering(g_cb);
    nx::nvn::draw_end_frame(g_cb);  // NX_SNAP_PASSES: the frame's per-pass report and end-of-pass snapshots
    if(thread_timing){
        uint64_t thread_end=0;const uint64_t wall_end=plat::monotonic_ns();
        if(thread_start_valid&&thread_cpu_ns(thread_end)&&thread_end>=thread_start){
            g_replay_thread_timing.cpu+=thread_end-thread_start;g_replay_thread_timing.wall+=wall_end-t0;++g_replay_thread_timing.samples;
        }else ++g_replay_thread_timing.unavailable;
    }
    const FrameTimes f1 = frame_times();  // the first part's submit and ring waits are not replay time
    g_timing.submits++;
    g_timing.replay_ns += plat::monotonic_ns() - t0 - (f1.encode_ns - f0.encode_ns) - (f1.fence_ns - f0.fence_ns);
    g_timing.upload_bytes += async ? frame_upload_used() : g_upload_used;
    gpu_profile_mark(g_cb, "end");
    ph[2] = plat::monotonic_ns();
    bool submitted=false;
    if (async || synchronous_chunks()) // PATCH-SYNC-CHUNKS: all parts retire before a synchronous return
        submitted=frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, draw_take_write_backs(),
                     !async || gpu_profile_on() || zero_draws_on() || debug_snapshots_pending());
    else
        submitted=end_and_wait(VK_NULL_HANDLE, VK_NULL_HANDLE);
    ph[3] = plat::monotonic_ns();
    rdoc_capture_end(stats_frame);  // NX_RDCAP: the frame's submit is in, so the capture is one complete frame
     if (!submitted) {
         debug_snapshots_discard(); // queued parts drained, unqueued commands reset
         // Record-time image layouts and guest query state cannot be rolled back
         // after an abandoned suffix. Never continue or publish partial results.
         gpu_hung("incomplete submission; diagnostic outputs discarded");
     }
     draw_end_submit(); // pending snapshots forced the complete submission fence above
    ph[4] = plat::monotonic_ns();
    gpu_profile_collect(), zero_draws_collect();
    debug_dump_requested(draw_take_dump_request());  // reads back in a submit of its own, which it waits for
    ph[5] = plat::monotonic_ns();
    const FrameTimes f2 = frame_times();
    g_timing.encode_ns += f2.encode_ns - f_in.encode_ns, g_timing.fence_ns += f2.fence_ns - f_in.fence_ns;
    const uint64_t stats_end_ns = plat::monotonic_ns();
    g_timing.submit_ns += stats_end_ns - t_in;
    note_submit_cost(g_timing.replay_ns - stats_replay_before,
                     f2.encode_ns - f_in.encode_ns, f2.fence_ns - f_in.fence_ns,
                     stats_end_ns - t_in, replay::g_stats.total - stats_draws_before);
    if (stats_on) {
        stats_submits++;
        const uint64_t elapsed = stats_end_ns - t_in;
        if (stats_start || elapsed > 20'000'000ull) {
            const HostStatsSnapshot a = stats_before, b = host_stats_snapshot();
            log("NSUB end f=%llu %.1fms draws=+%llu replay=%.1fms fence=%.1fms rfl=+%llu %.1fms %lluKB mod=+%llu "
                "%.1fms pipe=+%llu %.1fms hit=+%llu ev=+%llu enc=%.1fms ww=%.2fms",
                (unsigned long long)stats_frame, double(elapsed) / 1e6,
                (unsigned long long)(replay::g_stats.total - stats_draws_before),
                double(g_timing.replay_ns - stats_replay_before) / 1e6,
                double(g_timing.fence_ns - stats_fence_before) / 1e6,
                (unsigned long long)(b.reflect_calls - a.reflect_calls),
                double(b.reflect_ns - a.reflect_ns) / 1e6, (unsigned long long)((b.reflect_bytes - a.reflect_bytes) >> 10),
                (unsigned long long)(b.module_calls - a.module_calls), double(b.module_ns - a.module_ns) / 1e6,
                (unsigned long long)(b.pipe_builds - a.pipe_builds), double(b.pipe_build_ns - a.pipe_build_ns) / 1e6,
                (unsigned long long)(b.pipe_hits - a.pipe_hits), (unsigned long long)(b.pipe_evicted - a.pipe_evicted),
                double(f2.encode_ns - f_in.encode_ns) / 1e6, double(ww_ns) / 1e6);
            if (elapsed > 35'000'000ull || stats_frame <= 12)
                log("NSUB phase f=%llu pre=%.1f replay=%.1f wait=%.1f wb=%.1f post=%.1f", (unsigned long long)stats_frame,
                    double(ph[1] - ph[0]) / 1e6, double(ph[2] - ph[1]) / 1e6, double(ph[3] - ph[2]) / 1e6,
                    double(ph[4] - ph[3]) / 1e6, double(stats_end_ns - ph[5]) / 1e6);
        }
    }
    if (g_fg_curr_pending && !frame_slot_active()) fg_maybe_present_curr();
}

// Headless: the presented texture is only counted, logged and dumped (no swapchain). Nothing is submitted unless a
// frame dump is due: the empty submit was a Metal command buffer and a fence wait per frame.
void present_headless(uint64_t texture) {
    GpuImage* src = image_of(texture);  // made here if new, as before (the targets rendered into it share it, #44)
    static uint64_t presents = 0;
    presents++;
    if (host_stats_on() && presents <= 200)
        log("NP p=%llu f=%llu draws=%llu", (unsigned long long)presents, (unsigned long long)nx::g_frame.load(),
            (unsigned long long)replay::g_stats.total);
    // NX_PRESENT_TRACE=1: the first presents' texture identity and image state (why a frame reads back black).
    static const bool present_trace = std::getenv("NX_PRESENT_TRACE") != nullptr;
    static int traced = 0;
    if (present_trace && (traced < 12 || (presents % 1200 == 0 && traced < 40))) {
        traced++;
        log("nvn/vk: present %llu texture %llx image %p %ux%u fmt %d layout %d rendered %d uploaded %d texels %d at %llu",
            (unsigned long long)presents, (unsigned long long)texture, (void*)src, src ? src->width : 0u,
            src ? src->height : 0u, src ? int(src->format) : 0, src ? int(src->layout) : 0, src ? int(src->rendered) : 0,
            src ? int(src->uploaded) : 0, src ? int(src->texels) : 0,
            src ? (unsigned long long)src->rendered_at : 0ull);
    }
    if (render_stats_enabled() && presents % (presents < 300 ? 60 : 300) == 0) draw_log_stats();
    if (presents % 60 == 0) log_timing(60), gpu_profile_log(60);
    if (presents % 300 == 0) zero_draws_log();
    // NX_PRESENT_TEST_ALL=1 (with NX_PRESENT_TEST): the present pass runs for every frame, and its submit is timed.
    static const bool every = std::getenv("NX_PRESENT_TEST_ALL") != nullptr;
    bool due = frame_dump_due(presents);
    if (!due && !every) return;
    static uint64_t timed_ns = 0, timed = 0;
    const uint64_t t0 = plat::monotonic_ns();
    if (src && src->layout != VK_IMAGE_LAYOUT_UNDEFINED && begin()) {
        GpuImage* shown = src;  // NX_PRESENT_TEST: what the present pass would put on a display (nvn_present.cpp)
        if (GpuImage* test = present_pass_test_target(); test && present_pass_record(g_cb, *src, nullptr, 0))
            test->layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, shown = test;
        transition(g_cb, *shown, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        // NX_PRESENT_FILL=RRGGBB: bisecting "why does every readback come back black". A vkCmdClearColorImage of the
        // presented image, in this very command buffer and right before the copy to host, is the smallest write the
        // device can do. If the dumped file shows this colour, the command buffer, the image and the readback all
        // work, and black means the game's own draws put nothing there. If it is still black, the device is not
        // storing these writes at all (a host/driver fault, not a rendering defect).
        static const int fill = [] {
            const char* e = std::getenv("NX_PRESENT_FILL");
            return e ? int(std::strtol(e, nullptr, 16)) : -1;
        }();
        if (fill >= 0) {
            transition(g_cb, *shown, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkClearColorValue v{};
            v.float32[0] = float((fill >> 16) & 0xFF) / 255.0f;
            v.float32[1] = float((fill >> 8) & 0xFF) / 255.0f;
            v.float32[2] = float(fill & 0xFF) / 255.0f;
            v.float32[3] = 1.0f;
            VkImageSubresourceRange rr{shown->aspect, 0, 1, 0, 1};
            p_vkCmdClearColorImage(g_cb, shown->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &rr);
            transition(g_cb, *shown, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        }
        bool dump = due && frame_dump_record(g_cb, *shown);
         const bool submitted = async_gpu()
             ? frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, dump)
             : end_and_wait(VK_NULL_HANDLE, VK_NULL_HANDLE);
         if (!submitted) {
             debug_snapshots_discard();
             gpu_hung("incomplete headless present; no dump published");
         }
        if (dump) frame_dump_write(*shown, presents);
        if (every && !due && ++timed % 120 == 0) {
            log("nvn/vk: present test: pass + wait %.2f ms/frame over the last %llu", double(timed_ns) / 1e6 / 120, 120ull);
            timed_ns = 0;
        } else if (every && !due) {
            timed_ns += plat::monotonic_ns() - t0;
        }
    }
    debug_dump_textures(presents);
}

namespace {

// Record and submit a single swapchain present on a real begin()/frame_begin() slot so g_current
// is always non-null under NX_PIPELINED=2 (required by nvn_present.o descriptor_set()).
// When fg_synth_src is non-null, optical-flow midpoint synthesis is recorded on the same command
// buffer immediately before present_pass_record() — one vkQueueSubmit, zero fence stall.
bool present_image_on_new_slot(GpuImage& img, const int32_t* crop, bool is_mid_frame,
                               GpuImage* fg_synth_src = nullptr, int fg_curr_idx = 0, int fg_prev_idx = 0,
                               bool* out_presented = nullptr) {
    if (out_presented) *out_presented = false;
    if (!g_swapchain || g_sc_images.empty() || plat::window_minimized()) return false;
    uint32_t index = 0;
    VkSemaphore acquired = async_gpu() ? frame_acquire_semaphore() : g_acquired;
    VkResult ar = p_vkAcquireNextImageKHR(g_device, g_swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
    if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
        make_swapchain();
        return false;
    }
    if (!check(ar, is_mid_frame ? "fg vkAcquireNextImageKHR (mid)" : "fg vkAcquireNextImageKHR (curr)") || !begin())
        return false;

    if (fg_synth_src)
        fg_record_synthesize_mid(g_cb, *fg_synth_src, fg_curr_idx, fg_prev_idx,
                                 g_fg.crop_x, g_fg.crop_y, g_fg.crop_w, g_fg.crop_h);

    GpuImage dst;
    dst.image = g_sc_images[index];
    dst.format = g_sc_format;
    bool drawn = present_pass_record(g_cb, img, crop, index);
    if (!drawn) {
        transition(g_cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        transition(g_cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {int32_t(img.width), int32_t(img.height), 1};
        if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] + crop[2] <= int32_t(img.width) &&
            crop[1] + crop[3] <= int32_t(img.height)) {
            blit.srcOffsets[0] = {crop[0], crop[1], 0};
            blit.srcOffsets[1] = {crop[0] + crop[2], crop[1] + crop[3], 1};
        }
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        const uint32_t source_w = uint32_t(blit.srcOffsets[1].x - blit.srcOffsets[0].x);
        const uint32_t source_h = uint32_t(blit.srcOffsets[1].y - blit.srcOffsets[0].y);
        const auto fitted = fit_present(g_sc_extent.width, g_sc_extent.height, presentation_aspect(source_w, source_h));
        VkClearColorValue black{{0, 0, 0, 1}};
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        p_vkCmdClearColorImage(g_cb, dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        VkImageMemoryBarrier clear_barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        clear_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        clear_barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        clear_barrier.oldLayout = clear_barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        clear_barrier.srcQueueFamilyIndex = clear_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        clear_barrier.image = dst.image;
        clear_barrier.subresourceRange = range;
        p_vkCmdPipelineBarrier(g_cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &clear_barrier);
        blit.dstOffsets[0] = {int32_t(fitted.x), int32_t(fitted.y), 0};
        blit.dstOffsets[1] = {int32_t(fitted.x + fitted.width), int32_t(fitted.y + fitted.height), 1};
        p_vkCmdBlitImage(g_cb, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        transition(g_cb, dst, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }

    VkSemaphore rendered = g_present_semaphores.image(index);
    const bool submitted = async_gpu()
        ? frame_submit(acquired, rendered, {}, false)
        : end_and_wait(acquired, rendered);
    if (!submitted) {
        debug_snapshots_discard();
        gpu_hung("incomplete fg present; no semaphore wait published");
    }

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered;
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_swapchain;
    pi.pImageIndices = &index;
    VkResult pr;
    {
        std::lock_guard<std::mutex> ql(vk_queue_mutex());
        pr = p_vkQueuePresentKHR(g_queue, &pi);
    }
    const bool presented = (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR);
    if (out_presented) *out_presented = presented;
    if (presented) {
        const uint64_t now = plat::monotonic_ns();
        if (!is_mid_frame) {
            nx::transition_cpu_present(nx::g_frame.load(), now);
            sample_present(now);
            live_reflections_presented(now);
        }
#if defined(_WIN32)
        plat::fps_presented(now);
#endif
    }
    if (!is_mid_frame) plat::frame_presented();

    bool remake = pr == VK_ERROR_OUT_OF_DATE_KHR;
    if (pr == VK_SUBOPTIMAL_KHR) {
        VkSurfaceCapabilitiesKHR caps{};
        p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_physical, g_surface, &caps);
        remake = caps.currentExtent.width != g_sc_current.width || caps.currentExtent.height != g_sc_current.height ||
                 (present_pass_wanted() && !present_pass_failed() && caps.currentTransform != g_sc_transform);
    }
    if (remake) make_swapchain();
    return true;
}

// Flush the pending real `curr` frame under gpu_lock() when due (or forced before the next guest present).
bool fg_flush_curr_locked(bool force) {
    if (!g_fg.curr_pending || !g_fg.ready || frame_slot_active()) return false;
    const uint64_t now_check = plat::monotonic_ns();
    if (!force && now_check < g_fg.curr_due_ns) return false;

    const int curr_idx = g_fg.parity ^ 1;

    // Clear pending state BEFORE submitting so nothing can re-enter.
    g_fg.parity = curr_idx;
    g_fg.has_prev = true;
    g_fg.prev_luma_valid = true;
    g_fg.curr_pending = false;
    g_fg_curr_pending = false;

    if (!g_swapchain || g_sc_images.empty() || plat::window_minimized()) return false;
    // img[curr_idx] already holds the exact cropped active picture.
    return present_image_on_new_slot(g_fg.img[curr_idx], nullptr, false);
}

// Record & submit optical-flow 2x midpoint synthesis + present `mid` on a real begin() slot,
// then arm `curr` for half-interval pacing.
// Returns true if this present was handled by Frame Gen (caller returns immediately with zero sleep!).
bool fg_present_frame(GpuImage* src, const int32_t* crop, bool& out_seed_on_present) {
    out_seed_on_present = false;
    if (!fg_enabled() || !src || src->width < 16 || src->height < 16) return false;
    if (g_fg.failed || frame_slot_active()) return false;
    if (!fg_init_static(g_device, g_physical, g_instance, g_gipa)) return false;

    // Flush previous pending `curr` before accepting a new guest frame (e.g. fast menu frames).
    if (g_fg.curr_pending) fg_flush_curr_locked(true);

    if (!g_swapchain && !make_swapchain()) return false;

    int32_t cx = 0, cy = 0;
    uint32_t cw = src->width, ch = src->height;
    fg_active_rect(*src, crop, cx, cy, cw, ch);
    if (!fg_ensure_size(g_device, cw, ch)) return false;
    g_fg.crop_x = cx;
    g_fg.crop_y = cy;
    g_fg.crop_w = cw;
    g_fg.crop_h = ch;

    const uint64_t t_now = plat::monotonic_ns();
    if (g_fg.last_guest_ns && t_now > g_fg.last_guest_ns) {
        const uint64_t sample_dt = fg_clamp_dt(t_now - g_fg.last_guest_ns);
        g_fg.dt_ema_ns = (g_fg.dt_ema_ns * 3 + sample_dt) / 4;
    }
    g_fg.last_guest_ns = t_now;

    if (src->layout == VK_IMAGE_LAYOUT_UNDEFINED) return false;

    // Frame 0 (or after resize): seed prev_img + prev_luma inside gpu_present()'s real begin() slot.
    if (!g_fg.has_prev) {
        out_seed_on_present = true;
        return false;
    }

    // Frame >= 1: optical-flow compute (pyramid -> flow2/1/0 -> median -> interp) + present `mid`.
    const int prev_idx = g_fg.parity;
    const int curr_idx = prev_idx ^ 1;
    bool mid_presented = false;
    // mid_img already holds the exact cropped active picture.
    if (!present_image_on_new_slot(g_fg.mid_img, nullptr, true, src, curr_idx, prev_idx, &mid_presented))
        return false;

    if (mid_presented) {
        const uint64_t now = plat::monotonic_ns();
        g_fg.curr_due_ns = now + (g_fg.dt_ema_ns / 2);
    } else {
        g_fg.curr_due_ns = plat::monotonic_ns();
    }

    g_fg.curr_pending = true;
    g_fg_curr_pending = true;
    return true;
}

// ============================================================================
// Step 2: Dedicated Async Present + FSR 3.1 FG Thread (NX_ASYNC_PRESENT=1)
// ============================================================================
struct FgPresentJob {
    int curr_idx = 0;
    int prev_idx = 0;
    int capture_slot = 0;
    int copy_idx = 0;
    VkSemaphore copy_done_sem = VK_NULL_HANDLE;
    uint64_t frame_id = 0;
    bool reset = false;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D sc_extent{};
    uint32_t sc_count = 0;
    VkImage sc_images[8]{};
    int32_t crop[4]{};
    FgSceneSnapshot scene{};
};

struct FgAsyncPresentState {
    // Replay Thread's tiny 2-slot copy resources (touched only under gpu_lock()).
    VkCommandPool copy_pool = VK_NULL_HANDLE;
    VkCommandBuffer copy_cb[2]{};
    VkFence copy_fence[2]{};
    VkSemaphore copy_done_sem[2]{};
    int copy_idx = 0;

    // Present Thread's completely independent Vulkan resources (ZERO touches to g_slots[] / g_current).
    VkCommandPool pres_pool = VK_NULL_HANDLE;
    VkCommandBuffer pres_cb[2]{};
    VkFence pres_fence[2]{};
    VkSemaphore acq_sem[2]{};
    VkSemaphore done_sem[2]{};

    std::thread thread;
    std::mutex mu;
    std::condition_variable cv;
    std::condition_variable done_cv;
    bool resources_ready = false;
    bool started = false;
    bool stop = false;
    bool has_job = false;
    bool busy = false;
    FgPresentJob pending_job{};
    std::atomic<bool> sc_dirty{false};
};

FgAsyncPresentState g_fg_ap;

void fg_blit_to_swapchain(VkCommandBuffer cb, GpuImage& src_im, VkImage sc_img, VkExtent2D sc_extent) {
    fg_barrier(cb, src_im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                   VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);

    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    fg_barrier_raw(cb, sc_img, VK_IMAGE_ASPECT_COLOR_BIT,
                   VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

    const auto fitted = fit_present(sc_extent.width, sc_extent.height,
                                    presentation_aspect(src_im.width, src_im.height));
    const bool needs_clear = (fitted.x != 0 || fitted.y != 0 ||
                              fitted.width != sc_extent.width || fitted.height != sc_extent.height);
    if (needs_clear) {
        VkClearColorValue black{{0, 0, 0, 1}};
        p_vkCmdClearColorImage(cb, sc_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        VkImageMemoryBarrier cb_bar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        cb_bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        cb_bar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        cb_bar.oldLayout = cb_bar.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        cb_bar.srcQueueFamilyIndex = cb_bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        cb_bar.image = sc_img;
        cb_bar.subresourceRange = range;
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, 0, nullptr, 0, nullptr, 1, &cb_bar);
    }

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {0, 0, 0};
    blit.srcOffsets[1] = {int32_t(src_im.width), int32_t(src_im.height), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[0] = {int32_t(fitted.x), int32_t(fitted.y), 0};
    blit.dstOffsets[1] = {int32_t(fitted.x + fitted.width), int32_t(fitted.y + fitted.height), 1};
    const VkFilter filter = (fitted.width == src_im.width && fitted.height == src_im.height)
                                ? VK_FILTER_NEAREST
                                : VK_FILTER_LINEAR;
    p_vkCmdBlitImage(cb, src_im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     sc_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);

    fg_barrier_raw(cb, sc_img, VK_IMAGE_ASPECT_COLOR_BIT,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
    fg_barrier(cb, src_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
}

void fg_present_thread_main() {
    plat::perf_hint_thread();
    nx::perf::pin_current_thread_pcores("fg-present", &log);
    for (;;) {
        FgPresentJob job{};
        {
            std::unique_lock<std::mutex> lk(g_fg_ap.mu);
            g_fg_ap.cv.wait(lk, [] { return g_fg_ap.stop || g_fg_ap.has_job; });
            if (g_fg_ap.stop && !g_fg_ap.has_job) break;
            job = g_fg_ap.pending_job;
            g_fg_ap.has_job = false;
            g_fg_ap.busy = true;
            g_fg_ap.done_cv.notify_all();  // allow Replay Thread to prepare Frame N+1 immediately
        }

        // CRITICAL: Present Thread NEVER acquires gpu_lock()!
        // Only vk_queue_mutex() is taken briefly around vkQueueSubmit / vkQueuePresentKHR.
        bool copy_sem_consumed = false;
        GpuImage& curr_im = g_fg.img[job.curr_idx];

        auto consume_copy_sem_only = [&]() {
            if (copy_sem_consumed || !job.copy_done_sem) return;
            p_vkWaitForFences(g_device, 1, &g_fg_ap.pres_fence[0], VK_TRUE, fence_timeout_ns());
            p_vkResetFences(g_device, 1, &g_fg_ap.pres_fence[0]);
            p_vkResetCommandBuffer(g_fg_ap.pres_cb[0], 0);
            VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            if (p_vkBeginCommandBuffer(g_fg_ap.pres_cb[0], &bi) == VK_SUCCESS) {
                p_vkEndCommandBuffer(g_fg_ap.pres_cb[0]);
                VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
                VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                si.waitSemaphoreCount = 1;
                si.pWaitSemaphores = &job.copy_done_sem;
                si.pWaitDstStageMask = &stage;
                si.commandBufferCount = 1;
                si.pCommandBuffers = &g_fg_ap.pres_cb[0];
                std::lock_guard<std::mutex> ql(vk_queue_mutex());
                p_vkQueueSubmit(g_queue, 1, &si, g_fg_ap.pres_fence[0]);
            }
            copy_sem_consumed = true;
        };

        if (job.swapchain && job.sc_count > 0 && !g_fg_ap.sc_dirty.load(std::memory_order_acquire)) {
            if (job.reset) {
                // Step 2a (Frame 0 / post-resize): seed FFX OF/FI with reset=true, consuming copy_done_sem.
                VkResult wr = p_vkWaitForFences(g_device, 1, &g_fg_ap.pres_fence[0], VK_TRUE, fence_timeout_ns());
                if (wr == VK_SUCCESS) {
                    p_vkResetFences(g_device, 1, &g_fg_ap.pres_fence[0]);
                    VkCommandBuffer cb0 = g_fg_ap.pres_cb[0];
                    p_vkResetCommandBuffer(cb0, 0);
                    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                    if (p_vkBeginCommandBuffer(cb0, &bi) == VK_SUCCESS) {
                        fg_barrier(cb0, curr_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                        fg_barrier_discard(cb0, g_fg.mid_img, VK_IMAGE_LAYOUT_GENERAL,
                                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                                           VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                           VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                        fg_dispatch_fsr31(cb0, curr_im, /*reset=*/true, 0, job.capture_slot, &job.scene);
                        fg_barrier(cb0, g_fg.mid_img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                                   VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                        p_vkEndCommandBuffer(cb0);

                        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
                        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                        si.waitSemaphoreCount = 1;
                        si.pWaitSemaphores = &job.copy_done_sem;
                        si.pWaitDstStageMask = &stage;
                        si.commandBufferCount = 1;
                        si.pCommandBuffers = &cb0;
                        std::lock_guard<std::mutex> ql(vk_queue_mutex());
                        p_vkQueueSubmit(g_queue, 1, &si, g_fg_ap.pres_fence[0]);
                        copy_sem_consumed = true;
                    }
                }
            } else {
                // Step 2 (Frame >= 1): synthesize `mid` + blit + present on pres_cb[0].
                uint32_t idx_mid = 0;
                VkResult ar0 = p_vkAcquireNextImageKHR(g_device, job.swapchain, UINT64_MAX,
                                                       g_fg_ap.acq_sem[0], VK_NULL_HANDLE, &idx_mid);
                if (ar0 == VK_ERROR_OUT_OF_DATE_KHR) {
                    g_fg_ap.sc_dirty.store(true, std::memory_order_release);
                } else if (ar0 == VK_SUCCESS || ar0 == VK_SUBOPTIMAL_KHR) {
                    if (ar0 == VK_SUBOPTIMAL_KHR) g_fg_ap.sc_dirty.store(true, std::memory_order_release);
                    VkResult wr0 = p_vkWaitForFences(g_device, 1, &g_fg_ap.pres_fence[0], VK_TRUE, fence_timeout_ns());
                    if (wr0 == VK_SUCCESS && idx_mid < job.sc_count) {
                        p_vkResetFences(g_device, 1, &g_fg_ap.pres_fence[0]);
                        VkCommandBuffer cb0 = g_fg_ap.pres_cb[0];
                        p_vkResetCommandBuffer(cb0, 0);
                        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                        if (p_vkBeginCommandBuffer(cb0, &bi) == VK_SUCCESS) {
                            fg_barrier(cb0, curr_im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                            fg_barrier(cb0, g_fg.mid_img, VK_IMAGE_LAYOUT_GENERAL,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                            fg_barrier(cb0, g_fg.of_vector, VK_IMAGE_LAYOUT_GENERAL,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                            fg_barrier(cb0, g_fg.of_scd, VK_IMAGE_LAYOUT_GENERAL,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                            fg_barrier(cb0, g_fg.dummy_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                            fg_barrier(cb0, g_fg.dummy_mvs, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
                            fg_barrier(cb0, g_fg.dummy_prev_depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);

                            const bool ok = fg_dispatch_fsr31(cb0, curr_im, /*reset=*/false,
                                                              job.frame_id, job.capture_slot, &job.scene);
                            if (ok) {
                                fg_blit_to_swapchain(cb0, g_fg.mid_img, job.sc_images[idx_mid], job.sc_extent);
                            } else {
                                fg_blit_to_swapchain(cb0, curr_im, job.sc_images[idx_mid], job.sc_extent);
                            }
                            p_vkEndCommandBuffer(cb0);

                            VkSemaphore waits[2] = {job.copy_done_sem, g_fg_ap.acq_sem[0]};
                            VkPipelineStageFlags stages[2] = {
                                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT};
                            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                            si.waitSemaphoreCount = 2;
                            si.pWaitSemaphores = waits;
                            si.pWaitDstStageMask = stages;
                            si.commandBufferCount = 1;
                            si.pCommandBuffers = &cb0;
                            si.signalSemaphoreCount = 1;
                            si.pSignalSemaphores = &g_fg_ap.done_sem[0];

                            VkResult sr;
                            {
                                std::lock_guard<std::mutex> ql(vk_queue_mutex());
                                sr = p_vkQueueSubmit(g_queue, 1, &si, g_fg_ap.pres_fence[0]);
                            }
                            copy_sem_consumed = true;
                            if (sr == VK_SUCCESS) {
                                VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
                                pi.waitSemaphoreCount = 1;
                                pi.pWaitSemaphores = &g_fg_ap.done_sem[0];
                                pi.swapchainCount = 1;
                                pi.pSwapchains = &job.swapchain;
                                pi.pImageIndices = &idx_mid;
                                VkResult pr;
                                {
                                    std::lock_guard<std::mutex> ql(vk_queue_mutex());
                                    pr = p_vkQueuePresentKHR(g_queue, &pi);
                                }
                                if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
                                    g_fg_ap.sc_dirty.store(true, std::memory_order_release);
                                }
                                if (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR) {
#if defined(_WIN32)
                                    plat::fps_presented(plat::monotonic_ns());
#endif
                                }
                            }
                        }
                    }
                }
            }

            // Step 3: Present real `curr` frame on pres_cb[1].
            if (!g_fg_ap.sc_dirty.load(std::memory_order_acquire)) {
                uint32_t idx_curr = 0;
                VkResult ar1 = p_vkAcquireNextImageKHR(g_device, job.swapchain, UINT64_MAX,
                                                       g_fg_ap.acq_sem[1], VK_NULL_HANDLE, &idx_curr);
                if (ar1 == VK_ERROR_OUT_OF_DATE_KHR) {
                    g_fg_ap.sc_dirty.store(true, std::memory_order_release);
                } else if (ar1 == VK_SUCCESS || ar1 == VK_SUBOPTIMAL_KHR) {
                    if (ar1 == VK_SUBOPTIMAL_KHR) g_fg_ap.sc_dirty.store(true, std::memory_order_release);
                    VkResult wr1 = p_vkWaitForFences(g_device, 1, &g_fg_ap.pres_fence[1], VK_TRUE, fence_timeout_ns());
                    if (wr1 == VK_SUCCESS && idx_curr < job.sc_count) {
                        p_vkResetFences(g_device, 1, &g_fg_ap.pres_fence[1]);
                        VkCommandBuffer cb1 = g_fg_ap.pres_cb[1];
                        p_vkResetCommandBuffer(cb1, 0);
                        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                        if (p_vkBeginCommandBuffer(cb1, &bi) == VK_SUCCESS) {
                            fg_blit_to_swapchain(cb1, curr_im, job.sc_images[idx_curr], job.sc_extent);
                            p_vkEndCommandBuffer(cb1);

                            VkSemaphore waits[2] = {g_fg_ap.acq_sem[1], job.copy_done_sem};
                            VkPipelineStageFlags stages[2] = {
                                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT};
                            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                            si.waitSemaphoreCount = copy_sem_consumed ? 1u : 2u;
                            si.pWaitSemaphores = waits;
                            si.pWaitDstStageMask = stages;
                            si.commandBufferCount = 1;
                            si.pCommandBuffers = &cb1;
                            si.signalSemaphoreCount = 1;
                            si.pSignalSemaphores = &g_fg_ap.done_sem[1];

                            VkResult sr;
                            {
                                std::lock_guard<std::mutex> ql(vk_queue_mutex());
                                sr = p_vkQueueSubmit(g_queue, 1, &si, g_fg_ap.pres_fence[1]);
                            }
                            copy_sem_consumed = true;
                            if (sr == VK_SUCCESS) {
                                VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
                                pi.waitSemaphoreCount = 1;
                                pi.pWaitSemaphores = &g_fg_ap.done_sem[1];
                                pi.swapchainCount = 1;
                                pi.pSwapchains = &job.swapchain;
                                pi.pImageIndices = &idx_curr;
                                VkResult pr;
                                {
                                    std::lock_guard<std::mutex> ql(vk_queue_mutex());
                                    pr = p_vkQueuePresentKHR(g_queue, &pi);
                                }
                                if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
                                    g_fg_ap.sc_dirty.store(true, std::memory_order_release);
                                }
                                if (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR) {
                                    const uint64_t now = plat::monotonic_ns();
                                    nx::transition_cpu_present(nx::g_frame.load(), now);
                                    sample_present(now);
                                    live_reflections_presented(now);
#if defined(_WIN32)
                                    plat::fps_presented(now);
#endif
                                }
                                plat::frame_presented();
                            }
                        }
                    }
                }
            }
        }

        if (!copy_sem_consumed) consume_copy_sem_only();

        {
            std::lock_guard<std::mutex> lk(g_fg_ap.mu);
            g_fg_ap.busy = false;
            g_fg_ap.done_cv.notify_all();
        }
    }
}

bool fg_present_thread_init() {
    if (g_fg_ap.started) return true;
    if (!g_fg_ap.resources_ready) {
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = g_family;
        if (!check(p_vkCreateCommandPool(g_device, &pci, nullptr, &g_fg_ap.copy_pool), "fg copy pool") ||
            !check(p_vkCreateCommandPool(g_device, &pci, nullptr, &g_fg_ap.pres_pool), "fg pres pool")) {
            return false;
        }
        VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 2;
        cai.commandPool = g_fg_ap.copy_pool;
        if (!check(p_vkAllocateCommandBuffers(g_device, &cai, g_fg_ap.copy_cb), "fg copy cb")) return false;
        cai.commandPool = g_fg_ap.pres_pool;
        if (!check(p_vkAllocateCommandBuffers(g_device, &cai, g_fg_ap.pres_cb), "fg pres cb")) return false;

        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (int i = 0; i < 2; ++i) {
            if (!check(p_vkCreateFence(g_device, &fci, nullptr, &g_fg_ap.copy_fence[i]), "fg copy fence") ||
                !check(p_vkCreateSemaphore(g_device, &sci, nullptr, &g_fg_ap.copy_done_sem[i]), "fg copy sem") ||
                !check(p_vkCreateFence(g_device, &fci, nullptr, &g_fg_ap.pres_fence[i]), "fg pres fence") ||
                !check(p_vkCreateSemaphore(g_device, &sci, nullptr, &g_fg_ap.acq_sem[i]), "fg acq sem") ||
                !check(p_vkCreateSemaphore(g_device, &sci, nullptr, &g_fg_ap.done_sem[i]), "fg done sem")) {
                return false;
            }
        }
        g_fg_ap.resources_ready = true;
    }
    g_fg_ap.stop = false;
    g_fg_ap.has_job = false;
    g_fg_ap.busy = false;
    g_fg_ap.sc_dirty.store(false, std::memory_order_release);
    g_fg_ap.started = true;
    g_fg_ap.thread = std::thread(fg_present_thread_main);
    log("nvn/fg: dedicated async present thread started (NX_ASYNC_PRESENT=1)");
    return true;
}

bool fg_async_present_frame(GpuImage* src, const int32_t* crop) {
    if (!fg_async_present_enabled() || !src || src->width < 16 || src->height < 16) return false;
    if (g_fg.failed || frame_slot_active() || src->layout == VK_IMAGE_LAYOUT_UNDEFINED) return false;
    if (!fg_init_static(g_device, g_physical, g_instance, g_gipa)) return false;

    if (g_fg_ap.sc_dirty.exchange(false, std::memory_order_acq_rel)) {
        fg_present_thread_drain();
        make_swapchain();
    }
    if (!g_swapchain && !make_swapchain()) return false;
    if (!g_swapchain || g_sc_images.empty() || plat::window_minimized()) return false;

    int32_t cx = 0, cy = 0;
    uint32_t cw = src->width, ch = src->height;
    fg_active_rect(*src, crop, cx, cy, cw, ch);
    if (g_fg.width != cw || g_fg.height != ch || !g_fg.mid_img.image || !g_fg.of_ready || !g_fg.fi_ready) {
        fg_present_thread_drain();
        if (!fg_ensure_size(g_device, cw, ch)) return false;
    }
    g_fg.crop_x = cx;
    g_fg.crop_y = cy;
    g_fg.crop_w = cw;
    g_fg.crop_h = ch;

    if (!fg_present_thread_init()) return false;

    const uint64_t t_now = plat::monotonic_ns();
    if (g_fg.last_guest_ns && t_now > g_fg.last_guest_ns) {
        const uint64_t sample_dt = fg_clamp_dt(t_now - g_fg.last_guest_ns);
        g_fg.dt_ema_ns = (g_fg.dt_ema_ns * 3 + sample_dt) / 4;
    }
    g_fg.last_guest_ns = t_now;

    // Wait briefly if a prior unpopped job is still sitting in the 1-deep slot so capture_slot stays race-free.
    {
        std::unique_lock<std::mutex> lk(g_fg_ap.mu);
        g_fg_ap.done_cv.wait(lk, [] { return !g_fg_ap.has_job || g_fg_ap.stop; });
        if (g_fg_ap.stop) return false;
    }

    const int copy_idx = g_fg_ap.copy_idx;
    g_fg_ap.copy_idx ^= 1;
    VkResult wr = p_vkWaitForFences(g_device, 1, &g_fg_ap.copy_fence[copy_idx], VK_TRUE, fence_timeout_ns());
    if (wr != VK_SUCCESS) {
        gpu_hung("fg async copy fence timeout");
        return false;
    }
    p_vkResetFences(g_device, 1, &g_fg_ap.copy_fence[copy_idx]);

    const bool is_reset = !g_fg.has_prev;
    const int prev_idx = g_fg.parity;
    const int curr_idx = is_reset ? prev_idx : (prev_idx ^ 1);
    const int cap_slot = g_fg_scene.capture_slot & 1;

    VkCommandBuffer ccb = g_fg_ap.copy_cb[copy_idx];
    p_vkResetCommandBuffer(ccb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (p_vkBeginCommandBuffer(ccb, &bi) != VK_SUCCESS) return false;

    // Tiny 1-blit copy: guest src -> g_fg.img[curr_idx] (restoring src layout).
    fg_blit_src_to_img(ccb, *src, g_fg.img[curr_idx], cx, cy, cw, ch);
    fg_clear_dummies_once(ccb);
    fg_barrier(ccb, g_fg.img[curr_idx], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
               VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
    p_vkEndCommandBuffer(ccb);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &ccb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g_fg_ap.copy_done_sem[copy_idx];
    VkResult sr;
    {
        std::lock_guard<std::mutex> ql(vk_queue_mutex());
        sr = p_vkQueueSubmit(g_queue, 1, &si, g_fg_ap.copy_fence[copy_idx]);
    }
    if (sr != VK_SUCCESS) {
        log("nvn/fg: async copy vkQueueSubmit failed (%d)", int(sr));
        return false;
    }

    FgPresentJob job{};
    job.curr_idx = curr_idx;
    job.prev_idx = prev_idx;
    job.capture_slot = cap_slot;
    job.copy_idx = copy_idx;
    job.copy_done_sem = g_fg_ap.copy_done_sem[copy_idx];
    job.reset = is_reset;
    job.frame_id = is_reset ? 0 : (++g_fg.frame_id);
    if (is_reset) g_fg.frame_id = 0;
    job.swapchain = g_swapchain;
    job.sc_extent = g_sc_extent;
    job.sc_count = uint32_t(std::min<size_t>(g_sc_images.size(), 8));
    for (uint32_t i = 0; i < job.sc_count; ++i) job.sc_images[i] = g_sc_images[i];
    job.crop[0] = cx; job.crop[1] = cy; job.crop[2] = int32_t(cw); job.crop[3] = int32_t(ch);

    job.scene.depth_captured = g_fg_scene.depth_captured;
    job.scene.mvs_valid = g_fg_scene.mvs_valid;
    job.scene.hudless_captured = g_fg_scene.hudless_captured;
    job.scene.has_camera = g_fg_scene.has_camera;
    job.scene.obs_3d_count = g_fg_scene.obs_3d_count;
    job.scene.tm_match_count = g_fg_scene.tm_match_count;
    std::memcpy(job.scene.curr_view, g_fg_scene.curr_view, sizeof(job.scene.curr_view));
    std::memcpy(job.scene.curr_eye, g_fg_scene.curr_eye, sizeof(job.scene.curr_eye));
    std::memcpy(job.scene.curr_fwd, g_fg_scene.curr_fwd, sizeof(job.scene.curr_fwd));
    job.scene.znear = g_fg_scene.znear;
    job.scene.zfar = g_fg_scene.zfar;
    job.scene.fovy = g_fg_scene.fovy;
    job.scene.dt_ema_ns = g_fg.dt_ema_ns;

    g_fg.parity = curr_idx;
    g_fg.has_prev = true;
    g_fg.prev_luma_valid = true;
    g_fg_scene.capture_slot ^= 1;
    fg_commit_camera_and_reset_scene();

    {
        std::lock_guard<std::mutex> lk(g_fg_ap.mu);
        g_fg_ap.pending_job = job;
        g_fg_ap.has_job = true;
        g_fg_ap.cv.notify_one();
    }
    return true;
}

}  // namespace

void fg_present_thread_drain() {
    if (!g_fg_ap.started) return;
    {
        std::unique_lock<std::mutex> lk(g_fg_ap.mu);
        g_fg_ap.done_cv.wait(lk, [] { return !g_fg_ap.has_job && !g_fg_ap.busy; });
    }
    if (g_queue) {
        std::lock_guard<std::mutex> ql(vk_queue_mutex());
        p_vkQueueWaitIdle(g_queue);
    }
}

void fg_present_thread_stop() {
    if (g_fg_ap.started) {
        fg_present_thread_drain();
        {
            std::lock_guard<std::mutex> lk(g_fg_ap.mu);
            g_fg_ap.stop = true;
            g_fg_ap.cv.notify_all();
        }
        if (g_fg_ap.thread.joinable()) g_fg_ap.thread.join();
        g_fg_ap.started = false;
    }
    if (g_fg_ap.resources_ready && g_device) {
        for (int i = 0; i < 2; ++i) {
            if (g_fg_ap.copy_fence[i]) p_vkDestroyFence(g_device, g_fg_ap.copy_fence[i], nullptr);
            if (g_fg_ap.copy_done_sem[i]) p_vkDestroySemaphore(g_device, g_fg_ap.copy_done_sem[i], nullptr);
            if (g_fg_ap.pres_fence[i]) p_vkDestroyFence(g_device, g_fg_ap.pres_fence[i], nullptr);
            if (g_fg_ap.acq_sem[i]) p_vkDestroySemaphore(g_device, g_fg_ap.acq_sem[i], nullptr);
            if (g_fg_ap.done_sem[i]) p_vkDestroySemaphore(g_device, g_fg_ap.done_sem[i], nullptr);
            g_fg_ap.copy_fence[i] = VK_NULL_HANDLE;
            g_fg_ap.copy_done_sem[i] = VK_NULL_HANDLE;
            g_fg_ap.pres_fence[i] = VK_NULL_HANDLE;
            g_fg_ap.acq_sem[i] = VK_NULL_HANDLE;
            g_fg_ap.done_sem[i] = VK_NULL_HANDLE;
        }
        if (g_fg_ap.copy_pool) p_vkDestroyCommandPool(g_device, g_fg_ap.copy_pool, nullptr);
        if (g_fg_ap.pres_pool) p_vkDestroyCommandPool(g_device, g_fg_ap.pres_pool, nullptr);
        g_fg_ap.copy_pool = VK_NULL_HANDLE;
        g_fg_ap.pres_pool = VK_NULL_HANDLE;
        g_fg_ap.resources_ready = false;
    }
}

namespace {

}  // namespace

void fg_maybe_present_curr() {
    if (!g_fg_curr_pending || frame_slot_active()) return;
    fg_flush_curr_locked(false);
}

void fg_forget_image(VkImage img) {
    fg_forget_image_cached(img);
}

bool fg_needs_scene_observe() {
    return fg_enabled() && !g_fg_scene.observe_locked;
}

bool fg_needs_tonemap_probe() {
    return fg_enabled() && g_fg_scene.hdr_vk != VK_NULL_HANDLE &&
           (!g_fg_scene.depth_captured || (g_fg_scene.hudless_captured && !g_fg_scene.hudless_copy_done));
}

void fg_draw_note_blend_on_target(VkImage target_img) {
    if (fg_enabled() && g_fg_scene.hudless_captured && !g_fg_scene.hudless_copy_done &&
        g_fg_scene.tonemap_vk != VK_NULL_HANDLE && target_img == g_fg_scene.tonemap_vk) {
        g_fg_scene.hudless_copy_done = true;
    }
}

void fg_draw_observe_3d(VkImage hdr_img, int32_t hdr_fmt, uint32_t hdr_w, uint32_t hdr_h,
                        GpuImage* depth_gpu,
                        uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h,
                        const float* vp_c3, size_t vp_c3_floats) {
    if (!fg_enabled()) return;
    if (!hdr_img || !depth_gpu || !depth_gpu->image) return;
    if (hdr_fmt != 97 && hdr_fmt != 109 && hdr_fmt != 122) return;
    const int32_t depth_fmt = int32_t(depth_gpu->format);
    if (depth_fmt != int32_t(VK_FORMAT_D32_SFLOAT) && depth_fmt != int32_t(VK_FORMAT_D32_SFLOAT_S8_UINT)) return;
    if (hdr_w < 640 || hdr_h < 360 || hdr_w != depth_gpu->width || hdr_h != depth_gpu->height) return;

    g_fg_scene.obs_3d_count++;
    const uint64_t new_area = uint64_t(hdr_w) * uint64_t(hdr_h);
    const uint64_t cur_area = uint64_t(g_fg_scene.hdr_w) * uint64_t(g_fg_scene.hdr_h);
    const bool have_valid = g_fg_scene.hdr_vk && g_fg_scene.depth_gpu && g_fg_scene.depth_gpu->image;
    if (!have_valid || new_area > cur_area) {
        g_fg_scene.hdr_vk = hdr_img;
        g_fg_scene.hdr_fmt = hdr_fmt;
        g_fg_scene.hdr_w = hdr_w;
        g_fg_scene.hdr_h = hdr_h;
        g_fg_scene.depth_gpu = depth_gpu;
        g_fg_scene.vp_x = vp_x;
        g_fg_scene.vp_y = vp_y;
        g_fg_scene.vp_w = vp_w;
        g_fg_scene.vp_h = vp_h;
    }

    if (!g_fg_scene.has_camera && vp_c3 && vp_c3_floats >= 44) {
        fg_validate_and_store_vp_c3(vp_c3, vp_c3_floats);
    }

    if (g_fg_scene.has_camera && g_fg_scene.hdr_vk != VK_NULL_HANDLE &&
        g_fg_scene.depth_gpu != nullptr &&
        g_fg_scene.hdr_w >= 1152 && g_fg_scene.hdr_h >= 648) {
        g_fg_scene.observe_locked = true;
    }
}

bool fg_draw_is_tonemap_candidate(VkImage target_img, int32_t target_fmt,
                                  uint32_t target_w, uint32_t target_h,
                                  uint32_t vp_w, uint32_t vp_h,
                                  const VkImage* sampled_vks, size_t sampled_count) {
    if (!fg_enabled() || !g_fg_scene.hdr_vk || !g_fg_scene.depth_gpu || !g_fg_scene.depth_gpu->image) return false;
    if (target_fmt != 37 && target_fmt != 43 && target_fmt != 64) return false;
    if (!target_img || target_img == g_fg_scene.hdr_vk) return false;
    if (target_w != g_fg_scene.hdr_w || target_h != g_fg_scene.hdr_h) return false;
    if (vp_w < target_w || vp_h < target_h) return false;

    for (size_t i = 0; i < sampled_count; ++i) {
        if (sampled_vks[i] == g_fg_scene.hdr_vk) return true;
    }
    return false;
}

bool fg_draw_before_tonemap(VkCommandBuffer cb, GpuImage* target_gpu, int32_t target_fmt,
                            uint32_t target_w, uint32_t target_h,
                            uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h,
                            const VkImage* sampled_vks, size_t sampled_count) {
    if (!target_gpu || !fg_draw_is_tonemap_candidate(target_gpu->image, target_fmt, target_w, target_h,
                                                     vp_w, vp_h, sampled_vks, sampled_count))
        return false;

    if (!g_fg.ready && !g_fg.failed) {
        fg_init_static(g_device, g_physical, g_instance, g_gipa);
    }
    if (!g_fg.ready) return false;
    if (g_fg.width == 0 && !fg_ensure_size(g_device, vp_w, vp_h)) return false;

    g_fg_scene.tm_match_count++;
    if (!g_fg_scene.depth_captured && g_fg_scene.depth_gpu && g_fg_scene.depth_gpu->image &&
        g_fg_scene.depth_gpu->layout != VK_IMAGE_LAYOUT_UNDEFINED) {
        fg_record_capture_depth_mvs(cb, g_fg_scene.depth_gpu->image, g_fg_scene.depth_gpu->layout,
                                    g_fg_scene.depth_gpu->format, g_fg_scene.depth_gpu->width,
                                    g_fg_scene.depth_gpu->height,
                                    g_fg_scene.vp_x, g_fg_scene.vp_y, g_fg_scene.vp_w, g_fg_scene.vp_h);
    }
    g_fg_scene.tonemap_gpu = target_gpu;
    g_fg_scene.tonemap_vk = target_gpu->image;
    g_fg_scene.tonemap_pending = true;
    return true;
}

void fg_draw_after_tonemap(VkCommandBuffer cb, GpuImage* target_gpu,
                           uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h) {
    if (!fg_enabled() || !g_fg_scene.tonemap_pending || !target_gpu || !target_gpu->image ||
        g_fg_scene.tonemap_vk == VK_NULL_HANDLE) return;
    g_fg_scene.tonemap_pending = false;
    if (target_gpu->image != g_fg_scene.tonemap_vk || target_gpu->layout == VK_IMAGE_LAYOUT_UNDEFINED) return;
    fg_record_capture_hudless(cb, target_gpu->image, target_gpu->layout,
                              target_gpu->width, target_gpu->height, vp_x, vp_y, vp_w, vp_h);
}

bool fg_draw_is_hudless_copy_candidate(VkImage target_img,
                                       uint32_t target_w, uint32_t target_h,
                                       uint32_t vp_w, uint32_t vp_h,
                                       const VkImage* sampled_vks, size_t sampled_count) {
    if (!fg_enabled() || !fg_hudless_enabled() || !g_fg_scene.hudless_captured ||
        g_fg_scene.hudless_copy_done || !g_fg_scene.tonemap_vk)
        return false;
    if (!target_img || target_img == g_fg_scene.tonemap_vk) return false;
    if (target_w != g_fg_scene.hdr_w || target_h != g_fg_scene.hdr_h) return false;
    if (vp_w < target_w || vp_h < target_h) return false;

    for (size_t i = 0; i < sampled_count; ++i) {
        if (sampled_vks[i] == g_fg_scene.tonemap_vk) return true;
    }
    return false;
}

void fg_draw_maybe_copy_hudless(VkCommandBuffer cb, GpuImage* target_gpu,
                                uint32_t vp_x, uint32_t vp_y, uint32_t vp_w, uint32_t vp_h,
                                const VkImage* sampled_vks, size_t sampled_count) {
    if (!target_gpu || target_gpu->layout == VK_IMAGE_LAYOUT_UNDEFINED) return;
    if (!fg_draw_is_hudless_copy_candidate(target_gpu->image, target_gpu->width, target_gpu->height,
                                           vp_w, vp_h, sampled_vks, sampled_count))
        return;
    fg_record_capture_hudless(cb, target_gpu->image, target_gpu->layout,
                              target_gpu->width, target_gpu->height, vp_x, vp_y, vp_w, vp_h);
    g_fg_scene.hudless_copy_done = true;
}

void gpu_present(uint64_t texture, const int32_t* crop) {
    plat::perf_hint_thread();  // the thread that presents takes part in the frame (perf_hint.cpp)
    std::lock_guard lk(g_gpu);
    PresentTimer timer;
    drain_objects();  // under the GPU lock, as in gpu_submit
    if (!init()) return;
    // PATCH-PRESENT-DRAIN (diagnostic, NX_PRESENT_DRAIN=1): wait for ALL GPU work before this present.
    //
    // Why: the news viewport alternates bright/dark, the recorded commands and every resolved resource are identical
    // per frame, yet the same build goes UNIFORMLY DARK when a diagnostic logs per line (nview2, blend1: ten
    // consecutive frames at 91.5-91.7% dark) and alternates when logging is light (dummy1: 6484-6491 dark, 6492
    // bright at 7.2%). A defect whose PRESENCE depends on how fast the host loop runs is a synchronisation/timing
    // hazard, not a data defect. A full drain per present is the bluntest possible ordering probe: if the flicker
    // disappears with it, the hazard is in the submit/present ordering and the fix belongs in the barrier/semaphore
    // handoff, not in any rendering path.
    static const bool present_drain = std::getenv("NX_PRESENT_DRAIN") != nullptr;
    if (present_drain) {
        if (async_gpu()) frame_wait_all();
        p_vkDeviceWaitIdle(g_device);
    }
    if (!async_gpu() || pipelined()) free_retired_images(async_gpu() ? frame_completed() : UINT64_MAX);
    if (plat::headless()) return present_headless(texture);
    if (plat::window_minimized()) return;
    if (plat::window_generation() != g_window_gen) {  // Android: a new window after home or the lock screen
        if (async_gpu()) frame_wait_all();
        fg_present_thread_drain();
        p_vkDeviceWaitIdle(g_device);
        present_pass_release();
        if (g_swapchain) p_vkDestroySwapchainKHR(g_device, g_swapchain, nullptr);
        g_swapchain = VK_NULL_HANDLE;
        g_present_semaphores.clear([](VkSemaphore semaphore){p_vkDestroySemaphore(g_device,semaphore,nullptr);});
        log("nvn/vk: new window: surface and swapchain re-made");
        if (!make_surface()) return;
    }
    if (!g_swapchain && !make_swapchain()) return;
    if (g_fg_curr_pending && !frame_slot_active()) fg_flush_curr_locked(true);
    bool fg_seed_on_present = false;
    if (fg_enabled()) {
        static uint64_t fg_presents = 0;
        GpuImage* fg_src = image_of(texture);
        if (fg_async_present_enabled()) {
            if (fg_async_present_frame(fg_src, crop)) {
                fg_presents++;
                if (render_stats_enabled() && fg_presents % (fg_presents < 300 ? 60 : 300) == 0) draw_log_stats();
                if (fg_presents % 60 == 0) log_timing(60), gpu_profile_log(60);
                if (fg_presents % 300 == 0) zero_draws_log();
                frame_sig_flush(fg_presents);
                return;
            }
        } else if (fg_present_frame(fg_src, crop, fg_seed_on_present)) {
            fg_presents++;
            if (render_stats_enabled() && fg_presents % (fg_presents < 300 ? 60 : 300) == 0) draw_log_stats();
            if (fg_presents % 60 == 0) log_timing(60), gpu_profile_log(60);
            if (fg_presents % 300 == 0) zero_draws_log();
            frame_sig_flush(fg_presents);
            return;
        }
    }
    uint32_t index = 0;
    VkSemaphore acquired = async_gpu() ? frame_acquire_semaphore() : g_acquired;
    VkResult r = p_vkAcquireNextImageKHR(g_device, g_swapchain, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        make_swapchain();
        return;
    }
    if (!check(r, "vkAcquireNextImageKHR") || !begin()) return;
    GpuImage* src = image_of(texture);
    GpuImage dst;
    dst.image = g_sc_images[index];
    dst.format = g_sc_format;
    if (src) {
        if (src->layout == VK_IMAGE_LAYOUT_UNDEFINED) {  // never rendered: dark grey, to tell it from a failure
            transition(g_cb, *src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkClearColorValue v{{0.08f, 0.08f, 0.1f, 1.0f}};
            VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            p_vkCmdClearColorImage(g_cb, src->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &rr);
        }
        if (fg_seed_on_present && g_fg.ready && src->layout != VK_IMAGE_LAYOUT_UNDEFINED) {
            fg_record_seed_prev(g_cb, *src, g_fg.parity,
                                g_fg.crop_x, g_fg.crop_y, g_fg.crop_w, g_fg.crop_h);
            g_fg.has_prev = true;
            g_fg.prev_luma_valid = true;
        }
    }
    bool drawn = src && present_pass_record(g_cb, *src, crop, index);  // nvn_present.cpp: leaves dst PRESENT_SRC
    if (src && !drawn) transition(g_cb, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (!drawn) transition(g_cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (src && !drawn) {
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {int32_t(src->width), int32_t(src->height), 1};
        if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] + crop[2] <= int32_t(src->width) &&
            crop[1] + crop[3] <= int32_t(src->height))  // nvnWindowSetCrop
            blit.srcOffsets[0] = {crop[0], crop[1], 0}, blit.srcOffsets[1] = {crop[0] + crop[2], crop[1] + crop[3], 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        const uint32_t source_w=blit.srcOffsets[1].x-blit.srcOffsets[0].x;
        const uint32_t source_h=blit.srcOffsets[1].y-blit.srcOffsets[0].y;
        const auto fitted=fit_present(g_sc_extent.width,g_sc_extent.height,presentation_aspect(source_w,source_h));
        // Clear every acquired image so bars cannot contain an older frame.
        VkClearColorValue black{{0,0,0,1}};
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        p_vkCmdClearColorImage(g_cb,dst.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&black,1,&range);
        VkImageMemoryBarrier clear_barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        clear_barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;clear_barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        clear_barrier.oldLayout=clear_barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        clear_barrier.srcQueueFamilyIndex=clear_barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        clear_barrier.image=dst.image;clear_barrier.subresourceRange=range;
        p_vkCmdPipelineBarrier(g_cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&clear_barrier);
        blit.dstOffsets[0] = {int32_t(fitted.x),int32_t(fitted.y),0};
        blit.dstOffsets[1] = {int32_t(fitted.x+fitted.width),int32_t(fitted.y+fitted.height),1};
        p_vkCmdBlitImage(g_cb, src->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    }
    if (!drawn) transition(g_cb, dst, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    static uint64_t presents = 0;
    presents++;
    if (render_stats_enabled() && presents % (presents < 300 ? 60 : 300) == 0) draw_log_stats();
    if (presents % 60 == 0) log_timing(60), gpu_profile_log(60);
    if (presents % 300 == 0) zero_draws_log();
    frame_sig_flush(presents);
    const char* rt_capture_directory=reflection_scene_capture_present_due();
    const bool due = frame_dump_due(presents)||rt_capture_directory;
    bool dump = src && due;
    if (dump) transition(g_cb, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);  // the present pass left it sampled
    dump = dump && frame_dump_record(g_cb, *src);
    // NX_DUMP_SC=1: also dump the swapchain image the driver scans out, copied right after the blit that filled it (so
    // it still holds the frame, and no second submit is needed). The dump above is the game's window texture; a window
    // that shows something else (a flicker, a missing model) is only ever visible in the image the driver presents, and
    // nothing else reads that one back.
    static const bool dump_sc = std::getenv("NX_DUMP_SC") != nullptr;
    bool dump_swap = false;
    if (dump_sc && due && src && !drawn) {  // dst is PRESENT_SRC here: the blit just wrote every pixel of it
        dst.width = g_sc_extent.width, dst.height = g_sc_extent.height, dst.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        transition(g_cb, dst, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        dump_swap = frame_dump_record(g_cb, dst, 1);
        transition(g_cb, dst, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);  // back, in the same command buffer
    }
    VkSemaphore rendered = g_present_semaphores.image(index);
     // Present waits on rendered; readbacks require the complete submission fence.
     const bool submitted = async_gpu()
         ? frame_submit(acquired, rendered, {}, dump || dump_swap)
         : end_and_wait(acquired, rendered);
     if (!submitted) {
         debug_snapshots_discard();
         gpu_hung("incomplete present; no semaphore wait or dump published");
     }
    if (dump) {
        if(rt_capture_directory){frame_dump_write_to(*src,presents,0,"_present",rt_capture_directory);reflection_scene_capture_present_saved();}
        else frame_dump_write(*src, presents);
    }
    if (dump_swap) frame_dump_write(dst, presents, 1, "_sc");
    if (due) debug_dump_textures(presents);
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &rendered;
    pi.swapchainCount = 1;
    pi.pSwapchains = &g_swapchain;
    pi.pImageIndices = &index;
    {
        std::lock_guard<std::mutex> ql(vk_queue_mutex());
        r = p_vkQueuePresentKHR(g_queue, &pi);
    }
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
        const uint64_t now = plat::monotonic_ns();
        nx::transition_cpu_present(nx::g_frame.load(),now);
        sample_present(now);
        live_reflections_presented(now);
#if defined(_WIN32)
        plat::fps_presented(now);
#endif
    }
    plat::frame_presented();  // cores, CPU time, present intervals (frame_stats.cpp)
    // SUBOPTIMAL re-makes the swapchain only when the surface size changed: Android returns it for every present when
    // the swapchain's transform is not the display's (a Galaxy S23 did for Hades), a rebuild per frame.
    bool remake = r == VK_ERROR_OUT_OF_DATE_KHR;
    if (r == VK_SUBOPTIMAL_KHR) {  // compared with what the swapchain was made from (its extent may be turned)
        VkSurfaceCapabilitiesKHR caps{};
        p_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_physical, g_surface, &caps);
        remake = caps.currentExtent.width != g_sc_current.width || caps.currentExtent.height != g_sc_current.height ||
                 (present_pass_wanted() && !present_pass_failed() && caps.currentTransform != g_sc_transform);
    }
    if (remake) make_swapchain();
}

}  // namespace nx::nvn
