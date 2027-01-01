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
#include <mutex>
#include "host_sha1.h"
namespace nx::nvn {
namespace {
PreparedModuleStore pending;
ShaderCachePack mapped;
bool writing=false,opened=false,ready=false,overflow=false;
bool pending_dirty=false;
// ponytail: bounded learned words, not a native-module cache; increase coverage
// only after measuring memory. Never overwrite the preparation tool's pack.
constexpr uint64_t learned_budget=64ull<<20;
constexpr size_t learned_limit=1024;
PreparedModuleStore learned(learned_budget,learned_limit);
bool learned_opened=false,learned_dirty=false,learned_writable=true;
uint64_t learned_hits=0,learned_limited=0;
bool learning_on(){static const bool on=[](){const char* e=std::getenv("NX_MODULE_VARIANTS_LEARN");return e&&!std::strcmp(e,"1");}();return on&&!module_variants_replay();}
uint64_t hits=0,misses=0,record_failures=0;
uint64_t limited_requests=0;
uint64_t build_ns=0,native_ns=0,key_ns=0,read_ns=0,build_count=0,build_bytes=0;
bool timing_on(){static const bool on=[](){const char* e=std::getenv("NX_MODULE_TIMING");return e&&e[0]=='1';}();return on;}
std::unordered_map<const ShaderInfo*,std::string> digests;
std::mutex digest_lock;
std::string digest_hex(const void* data,size_t bytes){
    static const bool software=[](){const char* e=std::getenv("NX_MODULE_SHA1_SOFTWARE");return e&&e[0]=='1';}();
    uint8_t digest[20];
    if(software||!nx::host_sha1_digest(data,bytes,digest))return sha1_hex(data,bytes);
    static const char hex[]="0123456789abcdef";std::string result(40,'0');
    for(unsigned i=0;i<20;++i){result[i*2]=hex[digest[i]>>4];result[i*2+1]=hex[digest[i]&15];}return result;
}
std::string path(){return plat::graphics_cache_root()+"/module-variants-v1.pack";}
std::string learned_path(){return plat::graphics_cache_root()+"/module-variants-learned-v1.pack";}
void open_learned(){
    if(learned_opened)return;
    learned_opened=true;
    const auto file=std::filesystem::absolute(std::filesystem::u8path(learned_path()));
    std::error_code error;if(!std::filesystem::exists(file,error)&&!error)return;
    ShaderCachePack previous;
    PreparedModuleStore imported(learned_budget,learned_limit);
    const auto size=std::filesystem::file_size(file,error);
    bool valid=!error&&size<=learned_budget+64+learned_limit*32&&previous.open(file)&&previous.count()<=learned_limit;
    if(valid)for(const auto& short_key:previous.keys()){
        std::vector<uint32_t> words;std::string metadata;
        if(!previous.read_words(short_key,words,metadata)||metadata.size()!=50||metadata.substr(0,8)!="SP2MOD1:") {valid=false;break;}
        const auto key=metadata.substr(8,40);
        if(key.substr(0,16)!=short_key||!PreparedModuleStore::metadata_matches(key,words.size()*4,metadata)||
           imported.insert(key,words,metadata.back()=='1')!=PreparedModuleStore::Admission::Added){valid=false;break;}
    }
    if(!valid){learned=PreparedModuleStore(learned_budget,learned_limit);learned_writable=false;log("module variants: learned pack invalid or unavailable; preserved, original transformations retained");}
    else {learned=std::move(imported);log("module variants: loaded %zu learned variants (64 MiB / 1024 caps)",learned.count());}
}
bool save_store(const PreparedModuleStore& store,const std::string& destination){
    const auto index=store.index();const auto header=store.header(index);const auto temp=destination+".tmp";
    FILE* file=plat::fopen_utf8(temp,"wb");if(!file)return false;
    auto write=[&](const void* data,size_t size){return std::fwrite(data,1,size,file)==size;};
    bool ok=write(header.data(),header.size())&&write(index.data(),index.size());
    for(const auto& [key,e]:store.entries())if(ok)ok=write(e.words.data(),e.words.size()*4)&&write(e.metadata.data(),e.metadata.size());
    ok=std::fclose(file)==0&&ok;
    if(ok){std::error_code error;std::filesystem::rename(std::filesystem::u8path(temp),std::filesystem::u8path(destination),error);ok=!error;}
    return ok;
}
std::string key_for(const ShaderInfo* shader,const std::string& kinds,uint32_t unwritten,const std::string& outputs){
    std::string digest;
    {std::lock_guard guard(digest_lock);auto found=digests.find(shader);if(found!=digests.end())digest=found->second;}
    if(digest.empty()){
        const auto words=shader_words(shader);digest=digest_hex(words.data(),words.size()*4);
        std::lock_guard guard(digest_lock);if(digests.size()<16384)digests.emplace(shader,digest);
    }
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
void module_variant_prime(const ShaderInfo* shader){
    if(!module_variants_on()||!shader||shader->spirv.empty())return;
    const auto digest=digest_hex(shader->spirv.data(),shader->spirv.size()*4);
    std::lock_guard guard(digest_lock);
    if(digests.size()<16384)digests.emplace(shader,digest);
}
void module_variant_forget(const ShaderInfo* shader){std::lock_guard guard(digest_lock);digests.erase(shader);}
ModuleBuildTiming::ModuleBuildTiming(){if(timing_on())start=plat::monotonic_ns();}
void ModuleBuildTiming::native(){if(start)native_start=plat::monotonic_ns();}
void ModuleBuildTiming::finish(size_t bytes){if(start){const auto end=plat::monotonic_ns();build_ns+=native_start-start;native_ns+=end-native_start;++build_count;build_bytes+=bytes;}}
bool module_variants_begin(){
    if(!module_variants_on())return true;
    mapped.close();opened=false;ready=false;writing=true;pending=PreparedModuleStore{};overflow=false;limited_requests=0;pending_dirty=false;
#ifdef NX_PIPELINE_PREPARATION_FIXTURE
    if(const char* e=std::getenv("NX_MODULE_VARIANT_FIXTURE_BYTES")){
        char* end=nullptr;const auto budget=std::strtoull(e,&end,10);
        if(end&&!*end&&budget>0&&budget<=PreparedModuleStore::byte_limit)pending=PreparedModuleStore(budget);
    }
#endif
    // Incremental native preparation must preserve earlier transformed modules.
    // Every imported entry still passes the full pack checksum and metadata key.
    std::error_code error;const auto file=std::filesystem::absolute(std::filesystem::u8path(path()));
    const auto size=std::filesystem::file_size(file,error);ShaderCachePack previous;
    if(!error&&size<=PreparedModuleStore::byte_limit+2'000'000&&previous.open(file)&&previous.count()<=PreparedModuleStore::record_limit){
        for(const auto& short_key:previous.keys()){
            std::vector<uint32_t> words;std::string metadata;
            if(!previous.read_words(short_key,words,metadata)||metadata.size()!=50||metadata.substr(0,8)!="SP2MOD1:")continue;
            const auto full_key=metadata.substr(8,40);
            if(full_key.substr(0,16)!=short_key||!PreparedModuleStore::metadata_matches(full_key,words.size()*4,metadata))continue;
            pending.insert(full_key,words,metadata.back()=='1');
        }
    }
    log("module variants: retained %zu validated entries for incremental preparation",pending.count());
    return true;
}
bool module_variant_read(const ShaderInfo* shader,const std::string& kinds,uint32_t unwritten,const std::string& outputs,std::vector<uint32_t>& words,bool& patched){
    if(!module_variants_on()||writing)return false;
    try{
        if(learning_on()){
            open_learned();
            const auto key=key_for(shader,kinds,unwritten,outputs);
            const auto found=learned.entries().find(key.substr(0,16));
            if(learned_writable&&found!=learned.entries().end()&&PreparedModuleStore::metadata_matches(key,found->second.words.size()*4,found->second.metadata)){
                words=found->second.words;patched=found->second.metadata.back()=='1';++learned_hits;return true;
            }
        }
        if(!opened){opened=true;std::error_code error;const auto file=std::filesystem::absolute(std::filesystem::u8path(path()));const auto size=std::filesystem::file_size(file,error);ready=!error&&size<=PreparedModuleStore::byte_limit+2'000'000&&mapped.open(file)&&mapped.count()<=PreparedModuleStore::record_limit;log("module variants: prepared pack %s (%u variants)",ready?"mapped":"unavailable",mapped.count());}
        const auto t0=timing_on()?plat::monotonic_ns():0;
        const auto key=key_for(shader,kinds,unwritten,outputs);std::string metadata;
        const auto t1=t0?plat::monotonic_ns():0;
        const bool found=ready&&mapped.read_words(key.substr(0,16),words,metadata)&&PreparedModuleStore::metadata_matches(key,words.size()*4,metadata);
        if(t0){key_ns+=t1-t0;read_ns+=plat::monotonic_ns()-t1;}
        if(found){patched=metadata.back()=='1';++hits;return true;}
    }catch(const std::exception& e){if(learning_on())learned_writable=false;log("module variants: read fallback: %s",e.what());}
    ++misses;return false;
}
void module_variant_record(const ShaderInfo* shader,const std::string& kinds,uint32_t unwritten,const std::string& outputs,const std::vector<uint32_t>& words,bool patched){
    if(!module_variants_on()||(!writing&&!learning_on()))return;
    try{
        if(!writing){
            open_learned();if(!learned_writable)return;
            const auto result=learned.insert(key_for(shader,kinds,unwritten,outputs),words,patched);
            if(result==PreparedModuleStore::Admission::Added)learned_dirty=true;
            else if(result==PreparedModuleStore::Admission::Capacity)++learned_limited;
            else if(result==PreparedModuleStore::Admission::Invalid)learned_writable=false;
            return;
        }
        const auto result=pending.insert(key_for(shader,kinds,unwritten,outputs),words,patched);
        if(result==PreparedModuleStore::Admission::Added)pending_dirty=true;
        if(result==PreparedModuleStore::Admission::Capacity)++limited_requests;
        else if(result==PreparedModuleStore::Admission::Invalid){overflow=true;++record_failures;}
    }
    catch(const std::exception&){if(!writing)learned_writable=false;else overflow=true;++record_failures;}
}
bool module_variants_save(){
    if(!module_variants_on())return true;
    if(!writing){
        if(!learning_on()||!learned_dirty)return true;
        if(!learned_writable)return false;
        try{
            const bool ok=save_store(learned,learned_path());
            log("module variants: %s %zu learned variants, %.2f MiB; %llu learned hits, %llu capacity fallbacks",ok?"saved":"FAILED to save",learned.count(),double(learned.bytes())/(1<<20),(unsigned long long)learned_hits,(unsigned long long)learned_limited);
            if(ok)learned_dirty=false;
            return ok;
        }catch(const std::exception& e){log("module variants: learned save fallback: %s",e.what());return false;}
    }
    if(overflow){log("module variants: preparation incomplete (%llu entries refused); prior pack preserved",(unsigned long long)record_failures);return false;}
    if(!pending.count()){log("module variants: no transformed entries; native cache remains usable with normal transformations");return true;}
    if(!pending_dirty){log("module variants: prior validated entries unchanged; pack rewrite skipped");return true;}
    const bool ok=save_store(pending,path());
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
    if(module_variants_on()&&learning_on())log("module variants: %llu learned hits, %zu retained learned variants, %llu capacity fallbacks",(unsigned long long)learned_hits,learned.count(),(unsigned long long)learned_limited);
    if(timing_on())log("module timing: %llu builds, %.2f MiB; words %.3f ms (key %.3f, pack %.3f), native %.3f ms",(unsigned long long)build_count,double(build_bytes)/(1<<20),double(build_ns)/1e6,double(key_ns)/1e6,double(read_ns)/1e6,double(native_ns)/1e6);
    if(module_variants_on())log("module variants: %llu prepared hits, %llu runtime fallbacks; exact-byte verification %s; native VkShaderModule creation still occurs in this process",(unsigned long long)hits,(unsigned long long)misses,module_variants_verify()?"on":"off");
}
}
