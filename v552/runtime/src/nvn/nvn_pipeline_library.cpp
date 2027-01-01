#include "nvn_pipeline_library.h"
#include "nvn_pipeline_dynamic.h"
#include <chrono>
#include <future>
#include <system_error>
#include <cstring>
#include <vector>

namespace nx::nvn {
using namespace nx::vk;
namespace {

// Keys contain values, never C-structure padding, transient pNext/array pointers
// or unconsumed pipeline state. The renderer supplies stable identities for its
// actual patched variants; native shader handles may be destroyed and recycled.
struct Key {
    std::string bytes;
    template<class T> void add(const T& value) {
        bytes.append(reinterpret_cast<const char*>(&value), sizeof value);
    }
    template<class... T> void values(const T&... value) { (add(value), ...); }
};

void multisample(Key& k, const VkPipelineMultisampleStateCreateInfo& s) {
    k.values(s.flags, s.rasterizationSamples, s.sampleShadingEnable, s.minSampleShading,
             s.alphaToCoverageEnable, s.alphaToOneEnable);
}
void stencil(Key& k, const VkStencilOpState& s,bool enabled) {
    // The supported encoder declares masks/reference dynamic. Disabled stencil
    // ops are not consumed either, so neither can create a shader-library variant.
    k.values(enabled?s.failOp:VK_STENCIL_OP_KEEP,enabled?s.passOp:VK_STENCIL_OP_KEEP,
        enabled?s.depthFailOp:VK_STENCIL_OP_KEEP,enabled?s.compareOp:VK_COMPARE_OP_ALWAYS);
}

struct Parts {
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkPipelineRenderingCreateInfo shader_rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineLibraryCreateInfoEXT subset[4]{};
    VkGraphicsPipelineCreateInfo info[4]{};
    VkPipelineShaderStageCreateInfo vertex{}, fragment{};
    const VkPipelineCreationFeedbackCreateInfo* feedback = nullptr;
    std::array<Key, 4> key;

    bool prepare(const VkGraphicsPipelineCreateInfo& full, GraphicsPipelineLibraries::ShaderIdentity identity) {
        // Deliberately limited to the existing single-sample dynamic-rendering
        // encoder. New/unknown extensions and legacy render passes keep the
        // proven monolithic path rather than silently losing any state.
        if (full.flags || full.renderPass || full.subpass || full.pTessellationState ||
            !full.layout || full.stageCount < 1 || full.stageCount > 2 || !full.pStages ||
            !full.pInputAssemblyState || !full.pViewportState ||
            !full.pRasterizationState || !full.pMultisampleState || !full.pDepthStencilState ||
            !full.pColorBlendState || !full.pDynamicState) return false;
        const auto& dy = *full.pDynamicState;
        if (dy.pNext || !dy.pDynamicStates) return false;
        const VkDynamicState expected[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
            VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_DEPTH_BIAS};
        const bool dynamic = dy.dynamicStateCount >= std::size(pipeline_dynamic_states);
        if (!dynamic && dy.dynamicStateCount != 7) return false;
        const size_t base_count = dynamic ? std::size(pipeline_dynamic_states) : 7;
        for (size_t n = 0; n < base_count; ++n)
            if (dy.pDynamicStates[n] != (dynamic ? pipeline_dynamic_states[n] : expected[n])) return false;
        // [FAST6-EDS3] Parse optional EDS3 / dynamic vertex input trailing states.
        uint32_t eds3_bits = 0;
        bool dyn_poly = false, dyn_dclamp = false, dyn_a2c = false;
        bool dyn_blend_en = false, dyn_blend_eq = false, dyn_write_mask = false, dyn_vi = false;
        for (size_t n = base_count; n < dy.dynamicStateCount; ++n) {
            switch (dy.pDynamicStates[n]) {
                case VK_DYNAMIC_STATE_POLYGON_MODE_EXT: dyn_poly = true; eds3_bits |= 1u << 0; break;
                case VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT: dyn_dclamp = true; eds3_bits |= 1u << 1; break;
                case VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT: dyn_a2c = true; eds3_bits |= 1u << 2; break;
                case VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT: dyn_blend_en = true; eds3_bits |= 1u << 3; break;
                case VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT: dyn_blend_eq = true; eds3_bits |= 1u << 4; break;
                case VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT: dyn_write_mask = true; eds3_bits |= 1u << 5; break;
                case VK_DYNAMIC_STATE_VERTEX_INPUT_EXT: dyn_vi = true; eds3_bits |= 1u << 6; break;
                default: return false;
            }
        }
        if (!dyn_vi && !full.pVertexInputState) return false;

        bool found_rendering = false;
        for (auto next = static_cast<const VkBaseInStructure*>(full.pNext); next; next = next->pNext) {
            if (next->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) {
                if (found_rendering) return false;
                rendering = *reinterpret_cast<const VkPipelineRenderingCreateInfo*>(next);
                rendering.pNext = nullptr;
                found_rendering = true;
            } else if (next->sType == VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO) {
                if (feedback) return false;
                feedback = reinterpret_cast<const VkPipelineCreationFeedbackCreateInfo*>(next);
            } else return false;
        }
        if (!found_rendering || rendering.colorAttachmentCount > 8 ||
            (rendering.colorAttachmentCount && !rendering.pColorAttachmentFormats)) return false;
        const auto& ia = *full.pInputAssemblyState;
        const auto& vp = *full.pViewportState;
        const auto& rs = *full.pRasterizationState;
        const auto& ms = *full.pMultisampleState;
        const auto& ds = *full.pDepthStencilState;
        const auto& cb = *full.pColorBlendState;
        if (!dyn_vi) {
            const auto& vi = *full.pVertexInputState;
            if (vi.pNext ||
                vi.vertexBindingDescriptionCount > 16 || vi.vertexAttributeDescriptionCount > 16 ||
                (vi.vertexBindingDescriptionCount && !vi.pVertexBindingDescriptions) ||
                (vi.vertexAttributeDescriptionCount && !vi.pVertexAttributeDescriptions)) return false;
        }
        if (ia.pNext || rs.pNext || ms.pNext || ds.pNext || cb.pNext ||
            vp.viewportCount != 1 || vp.scissorCount != 1 || rs.rasterizerDiscardEnable ||
            ms.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT || ms.sampleShadingEnable ||
            ms.alphaToOneEnable || ms.pSampleMask ||
            cb.attachmentCount != rendering.colorAttachmentCount ||
            (cb.attachmentCount && !cb.pAttachments)) return false;
        VkBool32 negative_one = VK_FALSE;
        if (vp.pNext) {
            auto clip = static_cast<const VkPipelineViewportDepthClipControlCreateInfoEXT*>(vp.pNext);
            if (clip->sType != VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT || clip->pNext)
                return false;
            negative_one = clip->negativeOneToOne;
        }
        for (uint32_t n = 0; n < full.stageCount; ++n) {
            const auto& s = full.pStages[n];
            if (s.pNext || s.pSpecializationInfo || !s.module || !s.pName || std::strcmp(s.pName, "main")) return false;
            if (s.stage == VK_SHADER_STAGE_VERTEX_BIT && !vertex.module) vertex = s;
            else if (s.stage == VK_SHADER_STAGE_FRAGMENT_BIT && !fragment.module) fragment = s;
            else return false;
        }
        if (!vertex.module) return false;
        auto shader_id = [identity](VkShaderModule module) {
            uint64_t id = 0;
            if (identity) return module ? identity(module) : id;
            static_assert(sizeof module <= sizeof id);
            std::memcpy(&id, &module, sizeof module);
            return id;
        };
        const uint64_t vertex_id = shader_id(vertex.module), fragment_id = shader_id(fragment.module);
        // An unregistered native handle must not collide with absent/old shaders.
        if (!vertex_id || (fragment.module && !fragment_id)) return false;

        constexpr VkGraphicsPipelineLibraryFlagsEXT flags[] = {
            VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT,
            VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
            VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
            VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT};
        shader_rendering.viewMask = rendering.viewMask; // formats belong ONLY to fragment output
        for (size_t n = 0; n < 4; ++n) {
            subset[n] = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT};
            subset[n].flags = flags[n];
            info[n] = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info[n].flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
            info[n].pNext = &subset[n];
        }
        // [FAST6-EDS3] When VK_DYNAMIC_STATE_VERTEX_INPUT_EXT is active, omit
        // pVertexInputState and attach pDynamicState to the VI interface library.
        info[0].pVertexInputState = dyn_vi ? nullptr : full.pVertexInputState;
        info[0].pInputAssemblyState = &ia;
        if (dyn_vi) info[0].pDynamicState = &dy;
        info[1].stageCount = 1;
        info[1].pStages = &vertex;
        info[1].layout = full.layout;
        info[1].pViewportState = &vp;
        info[1].pRasterizationState = &rs;
        info[1].pDynamicState = &dy;
        subset[1].pNext = &shader_rendering;
        info[2].stageCount = fragment.module ? 1 : 0;
        info[2].pStages = fragment.module ? &fragment : nullptr;
        info[2].layout = full.layout;
        info[2].pDepthStencilState = &ds;
        // Dynamic rendering with sample shading disabled does not consume
        // multisample state in the fragment shader library. Omit it rather than
        // binding coverage variants together under VUID-pLibraries-06635.
        info[2].pDynamicState = &dy;
        subset[2].pNext = &shader_rendering;
        info[3].pColorBlendState = &cb;
        info[3].pMultisampleState = &ms;
        info[3].pDynamicState = &dy;
        subset[3].pNext = &rendering;

        auto& v = key[0];
        if (!dyn_vi) {
            const auto& vi = *full.pVertexInputState;
            v.values(vi.flags, vi.vertexBindingDescriptionCount, vi.vertexAttributeDescriptionCount);
            for (uint32_t n = 0; n < vi.vertexBindingDescriptionCount; ++n) {
                const auto& b = vi.pVertexBindingDescriptions[n]; v.values(b.binding, b.stride, b.inputRate);
            }
            for (uint32_t n = 0; n < vi.vertexAttributeDescriptionCount; ++n) {
                const auto& a = vi.pVertexAttributeDescriptions[n]; v.values(a.location, a.binding, a.format, a.offset);
            }
        }
        v.values(ia.flags, ia.topology, ia.primitiveRestartEnable);
        auto& p = key[1];
        p.values(vertex.flags, vertex_id, full.layout, shader_rendering.viewMask, vp.flags,
            vp.viewportCount, vp.scissorCount, negative_one, rs.flags,
            dyn_dclamp ? VK_FALSE : rs.depthClampEnable,
            rs.rasterizerDiscardEnable,
            dyn_poly ? VK_POLYGON_MODE_FILL : rs.polygonMode,
            rs.cullMode, rs.frontFace, rs.depthBiasEnable,
            rs.lineWidth); // depth-bias values are dynamic in every accepted pipeline
        auto& f = key[2];
        f.values(fragment.flags, fragment_id, full.layout, shader_rendering.viewMask, ds.flags,
            ds.depthTestEnable, ds.depthTestEnable?ds.depthWriteEnable:VK_FALSE,
            ds.depthTestEnable?ds.depthCompareOp:VK_COMPARE_OP_ALWAYS,ds.depthBoundsTestEnable,
            ds.stencilTestEnable, ds.depthBoundsTestEnable?ds.minDepthBounds:0.0f,
            ds.depthBoundsTestEnable?ds.maxDepthBounds:1.0f);
        stencil(f, ds.front,ds.stencilTestEnable); stencil(f, ds.back,ds.stencilTestEnable);
        auto& o = key[3];
        o.values(rendering.colorAttachmentCount, rendering.depthAttachmentFormat, rendering.stencilAttachmentFormat,
            cb.flags, cb.logicOpEnable, cb.logicOp, cb.attachmentCount);
        for (uint32_t n = 0; n < rendering.colorAttachmentCount; ++n) o.add(rendering.pColorAttachmentFormats[n]);
        for (uint32_t n = 0; n < cb.attachmentCount; ++n) {
            const auto& b = cb.pAttachments[n];
            const VkBool32 ben = dyn_blend_en ? VK_FALSE : b.blendEnable;
            const bool key_eq = !dyn_blend_eq && (dyn_blend_en || b.blendEnable);
            o.values(ben,
                key_eq ? b.srcColorBlendFactor : VK_BLEND_FACTOR_ZERO,
                key_eq ? b.dstColorBlendFactor : VK_BLEND_FACTOR_ZERO,
                key_eq ? b.colorBlendOp : VK_BLEND_OP_ADD,
                key_eq ? b.srcAlphaBlendFactor : VK_BLEND_FACTOR_ZERO,
                key_eq ? b.dstAlphaBlendFactor : VK_BLEND_FACTOR_ZERO,
                key_eq ? b.alphaBlendOp : VK_BLEND_OP_ADD,
                dyn_write_mask ? VkColorComponentFlags(0) : b.colorWriteMask);
        }
        // Blend constants are dynamic in the exact seven-state scheme checked above.
        auto ms_key = ms;
        if (dyn_a2c) ms_key.alphaToCoverageEnable = VK_FALSE;
        multisample(o, ms_key);
        if(dynamic){
            // The create infos retain valid placeholder state, but dynamic values
            // must not split reusable libraries or depend on the first draw.
            auto raster=rs;auto depth=ds;
            raster.cullMode=VK_CULL_MODE_NONE;raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;raster.depthBiasEnable=VK_FALSE;
            if (dyn_dclamp) raster.depthClampEnable = VK_FALSE;
            if (dyn_poly) raster.polygonMode = VK_POLYGON_MODE_FILL;
            depth.depthTestEnable=depth.depthWriteEnable=depth.depthBoundsTestEnable=depth.stencilTestEnable=VK_FALSE;
            depth.depthCompareOp=VK_COMPARE_OP_ALWAYS;depth.front={};depth.back={};
            auto& pre=key[1];pre.bytes.clear();
            pre.values(vertex.flags,vertex_id,full.layout,shader_rendering.viewMask,vp.flags,vp.viewportCount,vp.scissorCount,
                negative_one,raster.flags,raster.depthClampEnable,raster.rasterizerDiscardEnable,raster.polygonMode,raster.cullMode,raster.frontFace,raster.depthBiasEnable,raster.lineWidth);
            auto& frag=key[2];frag.bytes.clear();
            frag.values(fragment.flags,fragment_id,full.layout,shader_rendering.viewMask,ds.flags,
                depth.depthTestEnable,depth.depthWriteEnable,depth.depthCompareOp,depth.depthBoundsTestEnable,depth.stencilTestEnable,ds.minDepthBounds,ds.maxDepthBounds);
            stencil(frag,depth.front,false);stencil(frag,depth.back,false);
        }
        for(auto& k:key){k.add(dynamic);k.add(eds3_bits);} // static/dynamic/EDS3 libraries never alias
        return true;
    }
};
} // namespace

void GplPrewarmSpec::fixup_pointers() {
    rendering.pNext = nullptr;
    lib_info.pNext = &rendering;
    stage.pName = "main";
    ci.pNext = &lib_info;
    ci.pStages = &stage;
    ci.stageCount = 1;
    ci.pDynamicState = &dy;
    if (subset == 1) {
        vp.pNext = has_clip ? &clip : nullptr;
        ci.pViewportState = &vp;
        ci.pRasterizationState = &rs;
        ci.pDepthStencilState = nullptr;
    } else {
        ci.pViewportState = nullptr;
        ci.pRasterizationState = nullptr;
        ci.pDepthStencilState = &ds;
    }
}

bool GraphicsPipelineLibraries::prepare_shader_prewarm(const VkGraphicsPipelineCreateInfo& full,
                                                       std::vector<GplPrewarmSpec>& out) {
    out.clear();
    if (!enabled_) return false;
    Parts parts;
    if (!parts.prepare(full, identity_)) return false;
    auto already_present = [&](size_t n) -> bool {
        if (cache_[n].find(parts.key[n].bytes)) return true;
        const auto it = live_[n].find(parts.key[n].bytes);
        return it != live_[n].end() && !it->second.expired();
    };
    for (size_t n : {size_t(2), size_t(1)}) { // Fragment first (biggest stutter win), then pre-raster
        if (n == 2 && !parts.fragment.module) continue;
        if (already_present(n)) continue;
        GplPrewarmSpec spec{};
        spec.subset = n;
        spec.key = parts.key[n].bytes;
        spec.rendering = parts.shader_rendering;
        spec.lib_info = parts.subset[n];
        spec.stage = (n == 1) ? parts.vertex : parts.fragment;
        spec.dy = *full.pDynamicState;
        spec.ci = parts.info[n];
        if (n == 1) {
            spec.vp = *full.pViewportState;
            if (spec.vp.pNext) {
                spec.clip = *static_cast<const VkPipelineViewportDepthClipControlCreateInfoEXT*>(spec.vp.pNext);
                spec.clip.pNext = nullptr;
                spec.has_clip = true;
            }
            spec.rs = *full.pRasterizationState;
        } else {
            spec.ds = *full.pDepthStencilState;
        }
        spec.fixup_pointers();
        out.push_back(std::move(spec));
    }
    return !out.empty();
}

bool GraphicsPipelineLibraries::publish_prewarmed(size_t subset, const std::string& key, VkPipeline handle) {
    if (!handle) return false;
    if (subset != 1 && subset != 2) {
        p_vkDestroyPipeline(device_, handle, nullptr);
        return false;
    }
    if (cache_[subset].find(key)) {
        p_vkDestroyPipeline(device_, handle, nullptr);
        return false;
    }
    const auto retained = live_[subset].find(key);
    if (retained != live_[subset].end()) {
        if (auto existing = retained->second.lock()) {
            cache_[subset].insert(key, existing, [](const auto&) {});
            p_vkDestroyPipeline(device_, handle, nullptr);
            return false;
        }
    }
    ++stats_.built;
    auto lib = std::make_shared<Library>(device_, handle, live_[subset], key);
    live_[subset][key] = lib;
    cache_[subset].insert(key, lib, [](const auto&) {});
    return true;
}

GraphicsPipelineLibraries::Library::~Library() {
    p_vkDestroyPipeline(device, handle, nullptr);
    const auto found = live.find(key);
    if (found != live.end() && found->second.expired()) live.erase(found);
}
void GraphicsPipelineLibraries::clear() {
    for (auto& cache : cache_) cache.clear([](const auto&) {});
}
void GraphicsPipelineLibraries::destroy(VkPipeline pipeline) {
    if (!pipeline) return;
    auto found = executables_.find(pipeline);
    if (found == executables_.end()) return;
    p_vkDestroyPipeline(device_, pipeline, nullptr);
    executables_.erase(found); // release dependencies ONLY after destroying the executable
}
GraphicsPipelineLibraries::~GraphicsPipelineLibraries() {
    while (!executables_.empty()) destroy(executables_.begin()->first);
    clear();
}

VkResult GraphicsPipelineLibraries::create(VkPipelineCache cache, const VkGraphicsPipelineCreateInfo& full,
                                           VkPipeline* pipeline, const std::array<VkPipelineCache, 4>* library_caches) {
    *pipeline = VK_NULL_HANDLE;
    const auto create = [&](size_t phase, const VkGraphicsPipelineCreateInfo& info, VkPipeline* out) {
        VkPipelineCreationFeedback value{};
        VkPipelineCreationFeedbackCreateInfo feedback{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
        auto measured = info;
        // Library calls do not inherit the executable's feedback chain. Each
        // concurrent call owns its result; zero stage entries requests pipeline-only feedback.
        const bool collect = feedback_ && phase < 4;
        if (collect) {
            feedback.pPipelineCreationFeedback = &value;
            feedback.pNext = measured.pNext;
            measured.pNext = &feedback;
        }
        const auto begin = std::chrono::steady_clock::now();
        const auto selected = phase < 4 && library_caches ? (*library_caches)[phase] : cache;
        const auto result = p_vkCreateGraphicsPipelines(device_, selected, 1, &measured, nullptr, out);
        stats_.create_ns[phase] += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - begin).count());
        ++stats_.create_calls[phase];
        if (collect && result == VK_SUCCESS && (value.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT)) {
            ++stats_.feedback_valid[phase];
            stats_.feedback_hits[phase] += bool(value.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT);
            stats_.feedback_ns[phase] += value.duration;
        }
        return result;
    };
    Parts parts;
    if (enabled_ && parts.prepare(full, identity_)) {
        Libraries dependencies;
        VkPipeline libraries[4]{};
        bool published[4]{};
        struct Unpublished {
            VkDevice device; VkPipeline* handles; bool* published;
            ~Unpublished() { for (size_t n=0;n<4;++n) if (handles[n]&&!published[n]) p_vkDestroyPipeline(device,handles[n],nullptr); }
        } unpublished{device_,libraries,published};
        VkResult result = VK_SUCCESS;
        const auto find = [&](size_t n) {
            if (const auto* found = cache_[n].find(parts.key[n].bytes)) {
                dependencies[n] = *found;
                published[n] = true;
                ++stats_.reused;
            } else {
                const auto retained = live_[n].find(parts.key[n].bytes);
                if (retained != live_[n].end()) dependencies[n] = retained->second.lock();
                if (dependencies[n]) { published[n] = true; ++stats_.reused; ++stats_.retained_reused; }
            }
        };
        const auto publish = [&](size_t n) {
            ++stats_.built;
            dependencies[n] = std::make_shared<Library>(device_, libraries[n], live_[n], parts.key[n].bytes);
            published[n] = true; // shared ownership survives later map allocation failures or moves
            live_[n][parts.key[n].bytes] = dependencies[n];
            cache_[n].insert(parts.key[n].bytes, dependencies[n], [](const auto&) {});
        };
        for (size_t n = 0; n < 4; ++n) {
            if (!dependencies[n]) find(n);
            if (!dependencies[n]) {
                if (parallel_ && n == 1 && parts.fragment.module) {
                    find(2);
                    if (!dependencies[2]) {
                        // Only native calls run concurrently. Parts, shader modules,
                        // layouts and the internally synchronized driver cache remain
                        // alive; no renderer map/LRU is touched by the worker.
                        std::future<VkResult> pre;
                        try { pre = std::async(std::launch::async, [&] { return create(1, parts.info[1], &libraries[1]); }); }
                        catch (const std::system_error&) {} // worker unavailable: original serial path
                        catch (const std::bad_alloc&) {}
                        if (pre.valid()) {
                            ++stats_.parallel_pairs;
                            const auto fragment = create(2, parts.info[2], &libraries[2]);
                            const auto vertex = pre.get(); // join BOTH before cleanup, publication or fallback
                            result = vertex == VK_ERROR_DEVICE_LOST || fragment == VK_ERROR_DEVICE_LOST ? VK_ERROR_DEVICE_LOST :
                                vertex != VK_SUCCESS ? vertex : fragment;
                            if (result != VK_SUCCESS || !libraries[1] || !libraries[2]) {
                                for (size_t i : {size_t(1), size_t(2)}) {
                                    if (libraries[i]) p_vkDestroyPipeline(device_, libraries[i], nullptr);
                                    libraries[i] = VK_NULL_HANDLE;
                                }
                                if (result == VK_SUCCESS) result = VK_ERROR_INITIALIZATION_FAILED;
                                break;
                            }
                            publish(1); publish(2);
                        }
                    }
                }
                if (!dependencies[n]) {
                    result = create(n, parts.info[n], &libraries[n]);
                    if (result != VK_SUCCESS || !libraries[n]) {
                        if (libraries[n]) p_vkDestroyPipeline(device_, libraries[n], nullptr);
                        libraries[n] = VK_NULL_HANDLE;
                        break;
                    }
                    publish(n);
                }
            } else {
                cache_[n].insert(parts.key[n].bytes, dependencies[n], [](const auto&) {});
            }
            libraries[n] = dependencies[n]->handle;
        }
        if (result == VK_SUCCESS && libraries[0] && libraries[1] && libraries[2] && libraries[3]) {
            VkPipelineLibraryCreateInfoKHR link{VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR};
            link.pNext = &parts.rendering;
            VkPipelineCreationFeedbackCreateInfo feedback{VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
            if (parts.feedback) {
                // Linked shaders come from libraries: stageCount is zero. Keep
                // pipeline feedback, but do not claim two inline stage results.
                feedback = *parts.feedback;
                feedback.pipelineStageCreationFeedbackCount = 0;
                feedback.pPipelineStageCreationFeedbacks = nullptr;
                feedback.pNext = link.pNext;
                link.pNext = &feedback;
            }
            link.libraryCount = 4;
            link.pLibraries = libraries;
            VkGraphicsPipelineCreateInfo final{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            final.pNext = &link;
            final.layout = full.layout;
            result = create(4, final, pipeline);
            if (result == VK_SUCCESS && *pipeline) {
                executables_.emplace(*pipeline, std::move(dependencies));
                ++stats_.linked;
                return result;
            }
            if (*pipeline) p_vkDestroyPipeline(device_, *pipeline, nullptr);
            *pipeline = VK_NULL_HANDLE;
        }
        ++stats_.failed;
        enabled_ = false; // one failure, not a retry/compile storm on every draw
        clear();
        if (result == VK_ERROR_DEVICE_LOST) return result;
    }
    ++stats_.fallback;
    auto result = create(5, full, pipeline);
    if (result == VK_SUCCESS && *pipeline) executables_.emplace(*pipeline, Libraries{});
    else if (*pipeline) {
        p_vkDestroyPipeline(device_, *pipeline, nullptr);
        *pipeline = VK_NULL_HANDLE;
    }
    return result;
}
} // namespace nx::nvn
