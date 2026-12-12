#include "module_variant_cache.h"
#include "prepared_module_store.h"
#include <nx/runtime.h>
#include "shader_cache_pack.h"
#include "nvn_pipeline.h"
#include "platform.h"
#include "recomp_paths.h"
#include <nx/runtime.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>
#include "host_sha1.h"
namespace nx::nvn {
namespace {
PreparedModuleStore pending;
ShaderCachePack mapped;
bool writing=false,opened=false,ready=false,overflow=false;
uint64_t hits=0,misses=0,record_failures=0;
uint64_t limited_requests=0;
uint64_t build_ns=0,native_ns=0,key_ns=0,read_ns=0,build_count=0,build_bytes=0;
bool timing_on(){static const bool on=[](){const char* e=std::getenv("NX_MODULE_TIMING");return e&&e[0]=='1';}();return on;}
std::unordered_map<const ShaderInfo*,std::string> digests;
std::string digest_hex(const void* data,size_t bytes){
    static const bool software=[](){const char* e=std::getenv("NX_MODULE_SHA1_SOFTWARE");return e&&e[0]=='1';}();
    uint8_t digest[20];
    if(software||!nx::host_sha1_digest(data,bytes,digest))return sha1_hex(data,bytes);
    static const char hex[]="0123456789abcdef";std::string result(40,'0');
    for(unsigned i=0;i<20;++i){result[i*2]=hex[digest[i]>>4];result[i*2+1]=hex[digest[i]&15];}return result;
}
std::string path(){return plat::cache_root()+"/module-variants-v1.pack";}
std::string key_for(const ShaderInfo* shader,const std::string& kinds,uint32_t unwritten,const std::string& outputs){
    std::string digest;auto found=digests.find(shader);
    if(found!=digests.end())digest=found->second;
    else{const auto words=shader_words(shader);digest=digest_hex(words.data(),words.size()*4);if(digests.size()<4096)digests.emplace(shader,digest);}
    std::string key="sp2-module-v1:"+pipeline_module_compatibility()+digest;
    key.append(kinds);key.append(outputs);key.append(reinterpret_cast<const char*>(&unwritten),sizeof unwritten);
    const uint32_t stage=uint32_t(shader->stage),shared=shader->stage==ShaderStage::Compute?shader->control.shared_size:0;
    key.append(reinterpret_cast<const char*>(&stage),sizeof stage);key.append(reinterpret_cast<const char*>(&shared),sizeof shared);
    return digest_hex(key.data(),key.size());
}
}
bool module_variants_on(){static const bool on=[](){const char* e=std::getenv("NX_MODULE_VARIANTS");return e&&e[0]=='1';}();return on;}
bool module_variants_verify(){static const bool on=[](){const char* e=std::getenv("NX_MODULE_VARIANTS_VERIFY");return e&&e[0]=='1';}();return module_variants_on()&&on;}
bool module_variants_replay(){const char* e=std::getenv("NX_MODULE_VARIANTS_REPLAY");return e&&e[0]=='1';}
ModuleBuildTiming::ModuleBuildTiming(){if(timing_on())start=plat::monotonic_ns();}
void ModuleBuildTiming::native(){if(start)native_start=plat::monotonic_ns();}
void ModuleBuildTiming::finish(size_t bytes){if(start){const auto end=plat::monotonic_ns();build_ns+=native_start-start;native_ns+=end-native_start;++build_count;build_bytes+=bytes;}}
bool module_variants_begin(){
    if(!module_variants_on())return true;
    mapped.close();opened=false;ready=false;writing=true;pending=PreparedModuleStore{};overflow=false;limited_requests=0;
#ifdef NX_PIPELINE_PREPARATION_FIXTURE
    if(const char* e=std::getenv("NX_MODULE_VARIANT_FIXTURE_BYTES")){
        char* end=nullptr;const auto budget=std::strtoull(e,&end,10);
        if(end&&!*end&&budget>0&&budget<=PreparedModuleStore::byte_limit)pending=PreparedModuleStore(budget);
    }
#endif
    return true;
}
bool module_variant_read(const ShaderInfo* shader,const std::string& kinds,uint32_t unwritten,const std::string& outputs,std::vector<uint32_t>& words,bool& patched){
    if(!module_variants_on()||writing)return false;
    try{
        if(!opened){opened=true;std::error_code error;const auto file=std::filesystem::absolute(std::filesystem::u8path(path()));const auto size=std::filesystem::file_size(file,error);ready=!error&&size<=PreparedModuleStore::byte_limit+2'000'000&&mapped.open(file)&&mapped.count()<=PreparedModuleStore::record_limit;log("module variants: prepared pack %s (%u variants)",ready?"mapped":"unavailable",mapped.count());}
        const auto t0=timing_on()?plat::monotonic_ns():0;
        const auto key=key_for(shader,kinds,unwritten,outputs);std::string metadata;
        const auto t1=t0?plat::monotonic_ns():0;
        const bool found=ready&&mapped.read_words(key.substr(0,16),words,metadata)&&PreparedModuleStore::metadata_matches(key,words.size()*4,metadata);
        if(t0){key_ns+=t1-t0;read_ns+=plat::monotonic_ns()-t1;}
        if(found){patched=metadata.back()=='1';++hits;return true;}
    }catch(const std::exception& e){log("module variants: read fallback: %s",e.what());}
    ++misses;return false;
}
void module_variant_record(const ShaderInfo* shader,const std::string& kinds,uint32_t unwritten,const std::string& outputs,const std::vector<uint32_t>& words,bool patched){
    if(!module_variants_on()||!writing)return;
    try{
        const auto result=pending.insert(key_for(shader,kinds,unwritten,outputs),words,patched);
        if(result==PreparedModuleStore::Admission::Capacity)++limited_requests;
        else if(result==PreparedModuleStore::Admission::Invalid){overflow=true;++record_failures;}
    }
    catch(const std::exception&){overflow=true;++record_failures;}
}
bool module_variants_save(){
    if(!module_variants_on()||!writing)return true;
    if(overflow||!pending.count()){log("module variants: preparation incomplete (%llu entries refused); prior pack preserved",(unsigned long long)record_failures);return false;}
    const auto index=pending.index();const auto header=pending.header(index);const auto temp=path()+".tmp";
    FILE* file=plat::fopen_utf8(temp,"wb");if(!file)return false;
    auto write=[&](const void* data,size_t size){return std::fwrite(data,1,size,file)==size;};
    bool ok=write(header.data(),header.size())&&write(index.data(),index.size());
    for(const auto& [key,e]:pending.entries())if(ok)ok=write(e.words.data(),e.words.size()*4)&&write(e.metadata.data(),e.metadata.size());
    ok=std::fclose(file)==0&&ok;
    if(ok){std::error_code error;std::filesystem::rename(std::filesystem::u8path(temp),std::filesystem::u8path(path()),error);ok=!error;}
    log("module variants: %s %zu variants, %.2f MiB transformed SPIR-V (128 MiB / 4096 caps)",ok?"saved":"FAILED to save",pending.count(),double(pending.bytes())/(1<<20));
    if(ok&&limited_requests)log("module variants: %llu capacity-limited requests retain original transformations; bounded pack is usable, pipeline completion receipt may be saved",(unsigned long long)limited_requests);
    return ok;
}
std::string module_variant_cache_stamp(){
    if(!module_variants_on())return {};
    std::error_code error;const auto file=std::filesystem::u8path(path());const auto size=std::filesystem::file_size(file,error);if(error)return "missing";
    const auto time=std::filesystem::last_write_time(file,error);if(error)return "missing";
    return ":module-variants-v1:"+std::to_string(size)+":"+std::to_string(static_cast<long long>(time.time_since_epoch().count()));
}
void module_variants_log(){
    if(timing_on())log("module timing: %llu builds, %.2f MiB; words %.3f ms (key %.3f, pack %.3f), native %.3f ms",(unsigned long long)build_count,double(build_bytes)/(1<<20),double(build_ns)/1e6,double(key_ns)/1e6,double(read_ns)/1e6,double(native_ns)/1e6);
    if(module_variants_on())log("module variants: %llu prepared hits, %llu runtime fallbacks; exact-byte verification %s; native VkShaderModule creation still occurs in this process",(unsigned long long)hits,(unsigned long long)misses,module_variants_verify()?"on":"off");
}
}
