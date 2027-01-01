"""Actual disk-cache owner with mock Vulkan and real Windows file replacement; no GPU."""
from pathlib import Path
import os
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
production = (root / 'runtime/src/nvn/nvn_pipeline_cache.cpp').read_text()
body = production[production.index('namespace nx::nvn {'):production.index('void note_pipeline_created(')]
source = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <map>
#include "vk_gen.h"
std::string directory;
namespace nx::plat {
std::string cache_root(){return directory;}
FILE* fopen_utf8(const std::string& p,const char* m){return std::fopen(p.c_str(),m);}
int fseek64(FILE* f,int64_t n,int w){return _fseeki64(f,n,w);}
int64_t ftell64(FILE* f){return _ftelli64(f);}
}
namespace nx::nvn {
template<class... A>void log(const char*,A...){}
VkDevice vk_device(){return nullptr;}VkPhysicalDevice vk_physical(){return nullptr;}
unsigned stamps=0;
void pipeline_recipe_cache_saved(const std::string&,const std::string&){++stamps;}
}
std::map<VkPipelineCache,std::vector<uint8_t>> contents;
VkPhysicalDeviceProperties properties{};
unsigned creates=0,initial_attempts=0,queries=0;
bool reject_initial=false,fail_creation=false;
VkResult query_result=VK_SUCCESS,data_result=VK_SUCCESS;
size_t reported_size=0;
void VKAPI_PTR props(VkPhysicalDevice,VkPhysicalDeviceProperties* p){*p=properties;}
std::vector<uint8_t> bytes(unsigned payload=1){
 VkPipelineCacheHeaderVersionOne h{};h.headerSize=sizeof h;h.headerVersion=VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
 h.vendorID=properties.vendorID;h.deviceID=properties.deviceID;std::memcpy(h.pipelineCacheUUID,properties.pipelineCacheUUID,VK_UUID_SIZE);
 std::vector<uint8_t> b(sizeof h+4,uint8_t(payload));std::memcpy(b.data(),&h,sizeof h);return b;
}
VkResult VKAPI_PTR create_cache(VkDevice,const VkPipelineCacheCreateInfo* info,const VkAllocationCallbacks*,VkPipelineCache* p){
 ++creates;assert(!info->flags);if(info->initialDataSize)++initial_attempts;
 if(fail_creation||(reject_initial&&info->initialDataSize)){*p=nullptr;return VK_ERROR_INITIALIZATION_FAILED;}
 *p=reinterpret_cast<VkPipelineCache>(uintptr_t(creates));
 contents[*p]=info->initialDataSize?std::vector<uint8_t>(static_cast<const uint8_t*>(info->pInitialData),static_cast<const uint8_t*>(info->pInitialData)+info->initialDataSize):bytes();return VK_SUCCESS;
}
VkResult VKAPI_PTR get_cache(VkDevice,VkPipelineCache p,size_t* size,void* data){
 ++queries;if(!data){*size=reported_size?reported_size:contents.at(p).size();return query_result;}
 if(data_result!=VK_SUCCESS)return data_result;
 auto& b=contents.at(p);assert(*size>=b.size());std::memcpy(data,b.data(),b.size());*size=b.size();return VK_SUCCESS;
}
namespace nx::vk {
PFN_vkGetPhysicalDeviceProperties p_vkGetPhysicalDeviceProperties=props;
PFN_vkCreatePipelineCache p_vkCreatePipelineCache=create_cache;
PFN_vkGetPipelineCacheData p_vkGetPipelineCacheData=get_cache;
}
'''+body+r'''
} // namespace nx::nvn
using namespace nx::nvn;
void write(const std::string& path,const std::vector<uint8_t>& b){std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(b.data()),b.size());assert(f.good());}
std::vector<uint8_t> read(const std::string& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
void reset(){g_shared={};g_libraries={};contents.clear();creates=initial_attempts=queries=stamps=0;reject_initial=fail_creation=false;query_result=data_result=VK_SUCCESS;reported_size=0;}
int main(int argc,char** argv){
 assert(argc==2);directory=argv[1];std::filesystem::create_directories(directory);
 properties.vendorID=0x10de;properties.deviceID=0x2520;properties.pipelineCacheUUID[0]=7;
 const bool disabled=std::getenv("NX_PIPELINE_CACHE")&&std::strcmp(std::getenv("NX_PIPELINE_CACHE"),"0")==0;
 auto shared=pipeline_cache();auto stages=pipeline_library_caches(shared);
 const bool separate=std::getenv("NX_PIPELINE_LIBRARY_CACHES")&&std::strcmp(std::getenv("NX_PIPELINE_LIBRARY_CACHES"),"1")==0;
 assert(creates==(disabled?0:separate?5:1));
 for(unsigned n=0;n<4;++n){assert(stages[n]==(disabled?nullptr:separate?g_libraries[n].handle:shared));if(separate&&!disabled){assert(stages[n]!=shared);for(unsigned k=0;k<n;++k)assert(stages[n]!=stages[k]);}}
 if(disabled){pipeline_cache_save();assert(!queries&&!stamps);std::puts("PASS: disabled caches stay disabled");return 0;}
 pipeline_cache_save();assert(stamps==1&&pipeline_cache_persisted());
 assert(queries==(separate?10:2));
 auto saved=read(g_shared.path);assert(saved==contents.at(shared));
 for(unsigned n=0;n<4&&separate;++n)assert(read(g_libraries[n].path)==contents.at(stages[n]));
 auto q=queries;pipeline_cache_save();assert(queries==q);
 // Same-size data mutation must persist, and failed queries must not replace the old file.
 contents[shared]=bytes(2);pipeline_cache();assert(!pipeline_cache_persisted());
 data_result=VK_INCOMPLETE;pipeline_cache_save();assert(!pipeline_cache_persisted()&&read(g_shared.path)==saved&&stamps==1);
 data_result=VK_SUCCESS;query_result=VK_ERROR_UNKNOWN;pipeline_cache_save();assert(read(g_shared.path)==saved&&!pipeline_cache_persisted());
 query_result=VK_SUCCESS;reported_size=shared_cache_limit+1;pipeline_cache_save();assert(read(g_shared.path)==saved&&!pipeline_cache_persisted());reported_size=0;
 pipeline_cache_save();assert(pipeline_cache_persisted()&&stamps==2&&read(g_shared.path)==bytes(2));
 reset();auto loaded=pipeline_cache();assert(loaded&&pipeline_cache_loaded()&&initial_attempts==1&&contents[loaded]==bytes(2));
 if(separate){auto loaded_stages=pipeline_library_caches(loaded);for(unsigned n=0;n<4;++n)assert(g_libraries[n].loaded&&contents[loaded_stages[n]]==bytes());}
 reset();reject_initial=true;assert(pipeline_cache()&&!pipeline_cache_loaded()&&creates==2&&initial_attempts==1);
 reset();fail_creation=true;assert(!pipeline_cache());auto fallback=pipeline_library_caches(nullptr);for(auto p:fallback)assert(!p);
 reset();auto incompatible=bytes();incompatible[8]^=1;write(directory+"/pipelines_10de_2520.bin",incompatible);assert(pipeline_cache()&&!pipeline_cache_loaded()&&!initial_attempts);
 reset();std::filesystem::remove(directory+"/pipelines_10de_2520.bin");
 {std::ofstream f(directory+"/pipelines_10de_2520.bin",std::ios::binary);f.seekp(shared_cache_limit);f.put('x');}
 assert(pipeline_cache()&&!pipeline_cache_loaded()&&!initial_attempts);std::filesystem::remove(g_shared.path);
 // Real rename/open failure paths preserve the previous destination and never mark readiness.
 reset();shared=pipeline_cache();std::filesystem::create_directory(g_shared.path);write(g_shared.path+"/keep",bytes());pipeline_cache_save();assert(!pipeline_cache_persisted()&&read(g_shared.path+"/keep")==bytes()&&!std::filesystem::exists(g_shared.path+".tmp"));
 std::filesystem::remove(g_shared.path+"/keep");std::filesystem::remove(g_shared.path);
 reset();shared=pipeline_cache();g_shared.path=directory+"/missing/sub/cache.bin";pipeline_cache_save();assert(!pipeline_cache_persisted());
 if(separate){
  reset();shared=pipeline_cache();stages=pipeline_library_caches(shared);contents[stages[2]]=bytes(5);
  std::filesystem::remove(g_libraries[2].path);std::filesystem::create_directory(g_libraries[2].path);write(g_libraries[2].path+"/keep",bytes());
  pipeline_cache_save();assert(pipeline_cache_persisted()&&g_libraries[2].revision!=g_libraries[2].saved&&read(g_libraries[2].path+"/keep")==bytes());
  std::filesystem::remove(g_libraries[2].path+"/keep");std::filesystem::remove(g_libraries[2].path);
 }
 std::puts("PASS: production cache load/header/retry, separate stage files, same-size atomic persistence, bounds and failure preservation");
}
'''
out = root / 'build/ai-hooks' / ('pipeline-cache-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)
(out / 'test.cpp').write_text(source)


def wsl(path):
    value = path.resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O1', '-static',
                '-I/home/hexa/vkheaders/include', '-I' + wsl(root / 'runtime/src'), '-I' + wsl(root / 'runtime/include'),
                wsl(out / 'test.cpp'), '-o', wsl(out / 'test.exe')], check=True)
for name, separate, disabled in [('shared', '0', False), ('separate', '1', False), ('disabled', '1', True)]:
    env = os.environ.copy()
    env['NX_PIPELINE_LIBRARY_CACHES'] = separate
    env['NX_PIPELINE_CACHE'] = '0' if disabled else '1'
    subprocess.run([str(out / 'test.exe'), str(out / name)], env=env, check=True)
print(out)
