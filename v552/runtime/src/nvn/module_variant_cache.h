#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace nx::nvn {
struct ShaderInfo;
bool module_variants_on();
bool module_variants_verify();
bool module_variants_replay(); // Offline, read-only replay; bypasses the completion receipt.
struct ModuleBuildTiming {
    uint64_t start=0,native_start=0;
    ModuleBuildTiming();
    void native();
    void finish(size_t bytes);
};
bool module_variants_begin();
void module_variant_prime(const ShaderInfo*);
void module_variant_forget(const ShaderInfo*);
bool module_variants_save();
void module_variants_log();
bool module_variant_read(const ShaderInfo*,const std::string&,uint32_t,const std::string&,std::vector<uint32_t>&,bool&);
void module_variant_record(const ShaderInfo*,const std::string&,uint32_t,const std::string&,const std::vector<uint32_t>&,bool);
std::string pipeline_module_compatibility();
std::string module_variant_cache_stamp();
}
