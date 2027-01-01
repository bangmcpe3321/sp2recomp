#pragma once
#include "nvn_draw_state.h"
#include <memory>
#include <span>
#include <string>
#include <vector>
namespace nx::nvn {
struct ReflectionNativeUniform {
    uint32_t set=0,binding=0;
    int32_t bank=-1,index=-1;
    VkDescriptorBufferInfo native{};
    std::vector<uint8_t> bytes;
    NvnSource source=NvnSource::Unknown;
};
// A one-shot diagnostic, not an offscreen material renderer. Construct/prepare
// before recording, own before record(), destroy only after full fence/abandon.
class ReflectionNativeVertex {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    ReflectionNativeVertex();
    ~ReflectionNativeVertex();
    void prepare(VkCommandBuffer,const replay::State&,uint32_t,bool,const Cmd&,
                 const ShaderInfo*,const ProgramLayout&,const replay::DrawInputs&,Upload,
                 std::span<const ReflectionNativeUniform>,uint64_t frame,uint64_t draw);
    void record(); // outside the original pass, never submits or waits
    VkCommandBuffer command_buffer()const; // command buffer captured by prepare()
    void save(const std::string& directory); // confirmed full submission fence only
    uint64_t allocated_bytes()const;
};
}
