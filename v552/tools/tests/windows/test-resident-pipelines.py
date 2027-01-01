"""Execute production resident preparation and shader aliasing; no GPU or guest."""
from pathlib import Path
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
folder = root / 'runtime/src/nvn'
text = (folder / 'nvn_pipeline_preparation.cpp').read_text()


def block(source, signature):
    begin = source.index(signature)
    end = source.index('{', begin) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[begin:end]


source = r'''
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "nvn_shaders.h"
#include "pipeline_recipe_store.h"
using namespace nx::nvn;
struct PipelineKey {const ShaderInfo *vs=nullptr,*fs=nullptr;uint32_t tag=0;};
using Store=PipelineRecipeStore<sizeof(PipelineKey)>;
struct PipelinePreparationProgress {uint32_t total=0,done=0,built=0,skipped=0,failed=0;};
struct VkPhysicalDeviceProperties {};
namespace nx {std::atomic<uint64_t> g_frame=0;namespace vk {void p_vkGetPhysicalDeviceProperties(int,VkPhysicalDeviceProperties*){}}}
bool preparing=false,resident_on=false;
std::unordered_map<const ShaderInfo*,std::string> shader_digests;
std::unordered_map<std::string,const ShaderInfo*> resident_shaders;
std::unordered_map<const ShaderInfo*,const ShaderInfo*> resident_aliases;
std::recursive_mutex mutex;
std::recursive_mutex& gpu_lock(){return mutex;}
void log(const char*,...){}
namespace plat {uint64_t monotonic_ns(){return 0;}std::string cache_root(){return "unused";}}
int vk_physical(){return 0;}
size_t capacity=2048,receipt_reads=0,completed_reads=0,native_builds=0,boundaries=0;
bool fail_shader=false,fail_pipeline=false;
std::vector<uint8_t> disk;
std::vector<uint8_t> route_disk;
std::string path(){return "recipes";}std::string settings(){return std::string(40,'a');}
bool read_file(const std::string& name,std::vector<uint8_t>& bytes,size_t){
 if(name==path()){bytes=disk;return !disk.empty();}
 if(name=="route"){bytes=route_disk;return !route_disk.empty();}
 if(name.find("ready")!=std::string::npos){++receipt_reads;bytes={'r'};return true;}
 return false;
}
bool decode_recipes(std::vector<uint8_t>& bytes,Store& s){return s.decode(bytes,settings());}
bool pipeline_preparation_device_init(){return true;}
std::string receipt_identity(const std::vector<uint8_t>&,const VkPhysicalDeviceProperties&){return "r";}
void pipeline_cache(){}bool pipeline_cache_loaded(){return true;}
bool read_completed(Store& s,const VkPhysicalDeviceProperties&,const std::string&){++completed_reads;return s.decode(disk,settings());}
bool save_completed(const Store&,const VkPhysicalDeviceProperties&){return true;}
std::string pipeline_cache_file_stamp(){return "stamp";}
bool module_variants_replay(){return false;}bool module_variants_verify(){return false;}
void module_variants_begin(){}void module_variants_log(){}
bool module_variants_save(){return true;}void pipeline_cache_save(){}
bool pipeline_cache_persisted(){return true;}
bool atomic_write(const std::string&,const std::vector<uint8_t>&){return true;}
bool read_packed_shader(const std::string& hash,std::string& raw,std::string&){
 if(fail_shader)return false;
 uint32_t word=hash[0]=='b'?2:1;raw.assign(reinterpret_cast<char*>(&word),4);return true;
}
bool read_compiled_shader(const std::string&,std::string&,std::string&){return false;}
namespace nx::nvn {
std::string sha1_hex(const void* data,size_t size){assert(size==4);return std::string(40,*static_cast<const uint32_t*>(data)==2?'d':'c');}
std::vector<uint32_t> shader_words(const ShaderInfo* s){return s->spirv;}
bool reflect_spirv(const uint32_t* data,size_t count,ShaderReflection& r,std::string*){
 assert(count==1);r.stage=*data==2?ShaderStage::Fragment:ShaderStage::Vertex;return true;
}
void retain_shader_code(ShaderInfo&){}uint64_t retained_shader_bytes(const ShaderInfo*){return 4;}
void release_retained_shader_code(const ShaderInfo*){}
}
size_t pipeline_capacity(){return capacity;}
bool valid_key(const PipelineKey& key){return !key.vs&&!key.fs;}
struct ProgramLayout {uint64_t layout=1;};
ProgramLayout layout;
const ProgramLayout& program_layout(const std::vector<const ShaderInfo*>&){return layout;}
std::map<std::pair<const ShaderInfo*,uint32_t>,uint64_t> cache;
uint64_t graphics_pipeline(const PipelineKey& key,const ProgramLayout&){
 auto [at,added]=cache.emplace(std::make_pair(key.vs,key.tag),cache.size()+1);
 if(added)++native_builds;return fail_pipeline?0:at->second;
}
void pipeline_begin_submit(){++boundaries;}
''' + block(text, 'const std::string& shader_digest(') + '\n' + block(text, 'const ShaderInfo* resident_pipeline_shader(') + '\n' + block(text, 'int prepare_known_pipelines(') + r'''
int main(int argc,char** argv){
 assert(argc==2);std::string mode=argv[1];
 if(mode=="disabled"){
  ShaderInfo s;assert(resident_pipeline_shader(&s)==&s);assert(shader_digests.empty());return 0;
 }
  if(mode=="small"||mode=="route-small")capacity=2;
 if(mode=="unlimited")capacity=0;
 if(mode=="shader-failure")fail_shader=true;
 if(mode=="pipeline-failure")fail_pipeline=true;
 Store recipes;for(uint32_t i=0;i<600;++i){Store::Record r;PipelineKey key;key.tag=i;
  std::memcpy(r.state.data(),&key,sizeof key);r.vertex.fill('a');r.vertex_digest.fill('c');
  assert(recipes.add(r));}
  disk=recipes.encode(settings());
  if(mode.rfind("route",0)==0){
   Store route;
   for(unsigned i:{599u,598u})assert(route.add(recipes.records()[i]));
   if(mode=="route-unknown"){auto r=recipes.records()[0];PipelineKey k;k.tag=999;std::memcpy(r.state.data(),&k,sizeof k);assert(route.add(r));}
   route_disk=route.encode(mode=="route-incompatible"?std::string(40,'b'):settings());
   if(mode=="route-corrupt")route_disk.back()^=1;
   if(mode=="route-empty"){Store empty;route_disk=empty.encode(settings());}
  }
 std::atomic<bool> cancel=mode=="cancel-before";
 PipelinePreparationProgress progress;
 int result=prepare_known_pipelines(cancel,[&](auto p){progress=p;if(mode=="cancel-after"&&p.done==1)cancel=true;},mode!="disk-only");
 if(mode=="disk-only"){assert(result==0&&native_builds==0&&progress.done==600&&receipt_reads==1);return 0;}
 assert(!preparing);
 if(mode=="no-sharing"){assert(result==3&&native_builds==0);return 0;}
 if(mode=="cancel-before"){assert(result==2&&native_builds==0);return 0;}
 if(mode=="cancel-after"){assert(result==2&&native_builds==1);return 0;}
  assert(receipt_reads==0&&completed_reads==0&&nx::g_frame==0);
  if(mode=="route-unknown"||mode=="route-incompatible"||mode=="route-corrupt"||mode=="route-empty"||mode=="route-missing"){
   assert(result==3&&native_builds==0);return 0;
  }
  unsigned expected=mode=="small"||mode=="route-small"?2:512;
 assert(progress.total==expected&&progress.done==expected&&boundaries==(fail_shader?0:expected));
 if(fail_shader||fail_pipeline){assert(result==3);return 0;}
  assert(result==0&&native_builds==expected&&resident_shaders.size()==1);
  if(mode=="route"||mode=="route-small"){
   auto* s=resident_shaders.begin()->second;
   assert(cache.at({s,599})==1&&cache.at({s,598})==2);
   assert(cache.count({s,0})==(mode=="route"?1:0));
   assert(!cache.count({s,510}));
  }
 ShaderInfo guest;guest.hash=std::string(16,'a');guest.stage=ShaderStage::Vertex;guest.spirv={1};guest.constants={9,8,7};
 auto* original=&guest;auto* alias=resident_pipeline_shader(original);
 assert(alias!=original&&alias==resident_shaders.at(guest.hash));
  auto before=native_builds;PipelineKey key;key.vs=alias;key.tag=mode.rfind("route",0)==0?599:0;assert(graphics_pipeline(key,layout));
 assert(native_builds==before&&guest.constants==std::vector<uint8_t>({9,8,7}));
 ShaderInfo changed;changed.hash=guest.hash;changed.stage=guest.stage;changed.spirv={2};
 assert(resident_pipeline_shader(&changed)==&changed);
 ShaderInfo wrong_stage;wrong_stage.hash=guest.hash;wrong_stage.stage=ShaderStage::Fragment;wrong_stage.spirv={1};
 assert(resident_pipeline_shader(&wrong_stage)==&wrong_stage);
 assert(resident_pipeline_shader(nullptr)==nullptr);
 puts("resident warmup bounds, receipt bypass, exact shader alias and cache reuse passed");
}
'''

out = root / 'build/ai-hooks' / ('resident-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)
(out / 'test.cpp').write_text(source)


def wsl(path):
    return '/mnt/' + path.drive[0].lower() + path.as_posix()[2:]


subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', '-I' + wsl(folder),
                wsl(out / 'test.cpp'), '-o', wsl(out / 'test.exe')], check=True)
import os
for mode in ['disabled', 'normal', 'small', 'unlimited', 'disk-only', 'cancel-before',
             'cancel-after', 'shader-failure', 'pipeline-failure', 'no-sharing',
             'route','route-small','route-unknown','route-incompatible','route-corrupt',
             'route-empty','route-missing']:
    env = os.environ.copy()
    env.pop('NX_PIPELINE_PREPARATION_CANCEL', None)
    env.pop('NX_PIPELINE_RESIDENT_ROUTE', None)
    if mode.startswith('route'):
        env['NX_PIPELINE_RESIDENT_ROUTE'] = 'missing' if mode == 'route-missing' else 'route'
    env['NX_SHARE_PIPELINE_LAYOUTS'] = '0' if mode == 'no-sharing' else '1'
    subprocess.run([str(out / 'test.exe'), mode], env=env, check=True)

pipeline = (folder / 'nvn_pipeline.cpp').read_text()
graphics = block(pipeline, 'VkPipeline graphics_pipeline(')
assert graphics.index('resident_pipeline_shader(incoming.vs)') < graphics.index('pipeline_key_memo().get(')
assert 'static const size_t cap = pipeline_capacity();' in graphics
ui = (folder / 'nvn_pipeline_preparation_ui.cpp').read_text()
assert '},resident)' in ui
main = (root / 'runtime/src/platform_win.cpp').read_text()
assert main.index('prepare_known_pipelines_ui(true)') < main.index('nx::boot();')
assert 'if(result)return result;' in main
print('PASS resident preparation: bounds, cancellation, failures, disk-only compatibility, alias mismatch rejection and guest startup guards')
print(out)
