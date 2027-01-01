#pragma once
#include <cstdint>
#include "vk_bridge.h"
namespace nx::nvn {
struct Targets;struct Cmd;struct ShaderInfo;
struct ReflectionTextureSource {
    uint64_t address=0,bytes=0;
    uint32_t format=0,width=0,height=0,depth=0,levels=0,target=0,flags=0,stride=0,block_height_gobs=0,pool_swizzle=0;
    uint8_t swizzle[4]{};
};
// Metadata-only, no upload/restore. Reject GPU-rendered and texel-write-only data.
bool reflection_texture_source(uint64_t texture,ReflectionTextureSource&);
namespace replay {struct State;struct DrawInputs;}
struct ProgramLayout;struct Upload;
// Explicit diagnostic only. Captures bounded CPU inputs, not verified world-space geometry.
void reflection_scene_capture(const replay::State&,const Targets&,uint32_t,bool,const Cmd&,const ShaderInfo*,const ShaderInfo*);
// One requested frame only: capture two candidate color surfaces before the
// observed UI shader pair. Diagnostic recognition is not a general HUD policy.
void reflection_scene_capture_before(VkCommandBuffer,const replay::State&,const Targets&,const ShaderInfo*,const ShaderInfo*);
// Explicit material shader selector; one requested draw, bounded fenced readback.
void reflection_scene_capture_material(VkCommandBuffer,const Targets&,const ShaderInfo*);
bool reflection_scene_capture_material_wanted(const ShaderInfo*);
void reflection_scene_capture_material_uniforms(const ShaderInfo*,const ShaderInfo*); // before bind_sets compaction
void reflection_scene_capture_native_vertex(VkCommandBuffer,const replay::State&,uint32_t,bool,const Cmd&,const ShaderInfo*,const ShaderInfo*,const ProgramLayout&,const replay::DrawInputs&,Upload);
void reflection_scene_capture_pass_ended(VkCommandBuffer); // natural pass end, original query already closed
bool reflection_scene_capture_images_pending();
void reflection_scene_capture_images_write(); // after full submission fence, like debug snapshots
void reflection_scene_capture_images_discard(); // commands retired/abandoned; never publishes readback
void reflection_scene_capture_save(); // GPU lock held, normal close only.
// A single matching presented color image may be saved through the renderer's
// existing fenced readback. No ongoing frame recording is enabled.
const char* reflection_scene_capture_present_due();
void reflection_scene_capture_present_saved();
}
