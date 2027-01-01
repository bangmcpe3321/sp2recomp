"""Actual module cache owner, real Windows pack I/O, no Vulkan or gameplay."""
from pathlib import Path
import os
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
production = (root / 'runtime/src/nvn/nvn_module_variants.cpp').read_text()
body = production[production.index('namespace nx::nvn {'):]
shaders = (root / 'runtime/src/nvn/nvn_shaders.cpp').read_text()
hashing = shaders[shaders.index('namespace nx::nvn {'):shaders.index('// ---- control section')]
source = r'''
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include "nvn_shaders.h"
#include "module_variant_cache.h"
#include "prepared_module_store.h"
namespace nx {template<class... A>void log(const char*,A...){} }
#include "shader_cache_pack.h"
std::string directory, compatibility="mode-one";
namespace nx {
bool host_sha1_digest(const void*,size_t,uint8_t*){return false;}
namespace plat {
std::string cache_root(){return directory;}
uint64_t monotonic_ns(){static uint64_t n=0;return ++n;}
FILE* fopen_utf8(const std::string& p,const char* m){return std::fopen(p.c_str(),m);}
}}
namespace nx::nvn {
template<class... A>void log(const char*,A...){}
std::vector<uint32_t> shader_words(const ShaderInfo* s){return s->spirv;}
std::string pipeline_module_compatibility(){return compatibility;}
}
''' + hashing + '\n}\n' + body + r'''
using namespace nx::nvn;
std::vector<uint8_t> bytes(const std::string& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
void write(const std::string& p,const std::vector<uint8_t>& b){std::ofstream f(p,std::ios::binary);f.write(reinterpret_cast<const char*>(b.data()),b.size());assert(f.good());}
ShaderInfo shader(){ShaderInfo s;s.stage=ShaderStage::Vertex;s.spirv={0x07230203,0x10000,0,8,0};return s;}
void reset_learned(){learned=PreparedModuleStore(learned_budget,learned_limit);learned_opened=false;learned_dirty=false;learned_writable=true;}
int main(int argc,char** argv){
 assert(argc==3);directory=argv[1];std::filesystem::create_directories(directory);
 auto s=shader();std::string kinds(16,0),outputs(16,0);auto transformed=s.spirv;transformed.push_back(0x12345678);
 std::vector<uint32_t> got;bool patched=false;const std::string mode=argv[2];
 if(mode=="off"){
  module_variant_record(&s,kinds,3,outputs,transformed,true);
  assert(!module_variant_read(&s,kinds,3,outputs,got,patched));assert(learned.count()==0);
  assert(module_variants_save());assert(!std::filesystem::exists(learned_path()));return 0;
 }
 if(mode=="load"){
  assert(module_variant_read(&s,kinds,3,outputs,got,patched));assert(got==transformed&&patched);
  assert(learned_hits==1);assert(!learned_dirty);return 0;
 }
 if(mode=="corrupt"){
  write(learned_path(),{1,2,3,4});auto before=bytes(learned_path());
  module_variant_record(&s,kinds,3,outputs,transformed,true);
  assert(!learned_writable&&learned.count()==0);assert(!module_variant_read(&s,kinds,3,outputs,got,patched));
  assert(module_variants_save());assert(bytes(learned_path())==before);return 0;
 }
 assert(!module_variant_read(&s,kinds,3,outputs,got,patched));
 module_variant_record(&s,kinds,3,outputs,transformed,true);
 assert(module_variant_read(&s,kinds,3,outputs,got,patched));assert(got==transformed&&patched);
 assert(learned.count()==1);module_variant_record(&s,kinds,3,outputs,transformed,true);assert(learned.count()==1);
 // Every transformation input and compatibility identity remains significant.
 auto changed=kinds;changed[0]=1;assert(!module_variant_read(&s,changed,3,outputs,got,patched));
 changed=outputs;changed[0]=1;assert(!module_variant_read(&s,kinds,3,changed,got,patched));
 assert(!module_variant_read(&s,kinds,4,outputs,got,patched));
 s.stage=ShaderStage::Fragment;assert(!module_variant_read(&s,kinds,3,outputs,got,patched));
 s.stage=ShaderStage::Compute;s.control.shared_size=8;assert(!module_variant_read(&s,kinds,3,outputs,got,patched));
 s.stage=ShaderStage::Vertex;compatibility="mode-two";assert(!module_variant_read(&s,kinds,3,outputs,got,patched));compatibility="mode-one";
 s.spirv.back()=1;module_variant_forget(&s);assert(!module_variant_read(&s,kinds,3,outputs,got,patched));s=shader();module_variant_forget(&s);
 assert(module_variants_save());auto saved=bytes(learned_path());assert(!saved.empty());
 assert(!std::filesystem::exists(path())); // Original prepared pack never rewritten.
 reset_learned();assert(module_variant_read(&s,kinds,3,outputs,got,patched));assert(got==transformed&&patched);
 // Capacity refuses new entries, retaining old exact hits and valid partial pack.
 learned=PreparedModuleStore(1024,1);learned_opened=true;learned_dirty=false;
 module_variant_record(&s,kinds,3,outputs,transformed,true);
 module_variant_record(&s,kinds,4,outputs,transformed,true);assert(learned.count()==1&&learned_limited==1);
 assert(module_variant_read(&s,kinds,3,outputs,got,patched));
 // Failed replacement preserves prior bytes and remains dirty for retry.
 const auto destination=learned_path();std::filesystem::remove(destination);std::filesystem::create_directory(destination);
 write(destination+"/occupied",{1});assert(!module_variants_save());assert(learned_dirty);
 std::filesystem::remove(destination+"/occupied");std::filesystem::remove(destination);
 assert(module_variants_save());assert(!learned_dirty);
 // Conflicting bytes for an exact key poison writes, never replace a prior pack.
 const auto prior=bytes(destination);auto bad=transformed;bad.back()^=1;
 module_variant_record(&s,kinds,3,outputs,bad,true);assert(!learned_writable);assert(bytes(destination)==prior);
 // Existing preparation mode remains independent and writes only its own pack.
 assert(module_variants_begin());assert(writing);module_variant_record(&s,kinds,7,outputs,transformed,true);
 assert(module_variants_save());assert(std::filesystem::exists(path()));assert(bytes(destination)==prior);
 puts("PASS: exact learned hits, compatibility misses, persistence, corruption preservation, bounded capacity and atomic failure");
}
'''
out = root / 'build/ai-hooks' / ('module-learning-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)
(out / 'test.cpp').write_text(source)


def wsl(path):
    value = path.resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O1', '-static',
                '-I' + wsl(root / 'runtime/src/nvn'), '-I' + wsl(root / 'runtime/include'),
                wsl(out / 'test.cpp'), '-o', wsl(out / 'test.exe')], check=True)
env = os.environ.copy()
env.update(NX_MODULE_VARIANTS='1', NX_MODULE_VARIANTS_LEARN='1')
for name in ('NX_MODULE_VARIANTS_VERIFY', 'NX_MODULE_VARIANTS_REPLAY', 'NX_MODULE_VARIANT_FIXTURE_BYTES'):
    env.pop(name, None)
subprocess.run([str(out / 'test.exe'), str(out / 'learned'), 'learn'], env=env, check=True)
subprocess.run([str(out / 'test.exe'), str(out / 'learned'), 'load'], env=env, check=True)
subprocess.run([str(out / 'test.exe'), str(out / 'corrupt'), 'corrupt'], env=env, check=True)
for enabled in ('0', 'true', ''):
    subprocess.run([str(out / 'test.exe'), str(out / ('off-' + enabled)), 'off'], env={**env, 'NX_MODULE_VARIANTS_LEARN': enabled}, check=True)
subprocess.run([str(out / 'test.exe'), str(out / 'replay'), 'off'], env={**env, 'NX_MODULE_VARIANTS_REPLAY': '1'}, check=True)
subprocess.run([str(out / 'test.exe'), str(out / 'disabled'), 'off'], env={**env, 'NX_MODULE_VARIANTS': '0'}, check=True)
vk = (root / 'runtime/src/nvn/nvn_vk.cpp').read_text()
close = vk[vk.index('void save_pipeline_cache_on_exit()'):vk.index('VkDevice vk_device()')]
assert close.index('std::lock_guard lk(g_gpu)') < close.index('module_variants_save()') < close.index('module_variants_log()')
print(out)
