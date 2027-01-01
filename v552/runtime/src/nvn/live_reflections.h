#pragma once
#include "vk_bridge.h"
#include <cstdlib>
namespace nx::nvn {
struct Targets;struct Cmd;struct ShaderInfo;struct GpuImage;
namespace replay {struct State;struct DrawInputs;}
inline bool live_reflections_requested(){static const bool on=[](){const char* p=std::getenv("NX_RT_REFLECTIONS");return p&&p[0]=='1';}();return on;}
bool live_reflection_position_contract(const ShaderInfo*); // cached semantic SPIR-V proof, GPU lock held
// GPU lock held. Default-off experimental static-floor reflections.
void live_reflections_observe(const replay::State&,const Targets&,uint32_t,bool,const Cmd&,const ShaderInfo*,const ShaderInfo*,const replay::DrawInputs&,GpuImage* actual_depth);
void live_reflections_before(VkCommandBuffer,const replay::State&,const Targets&,const ShaderInfo*,const ShaderInfo*);
void live_reflections_presented(uint64_t now_ns); // fixed-size stage-present/memory metrics, no waits
void live_reflections_shutdown();
}
