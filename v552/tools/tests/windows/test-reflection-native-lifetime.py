"""Exercise production upload allocation, writable regions and native lifetime validation; no GPU."""
from pathlib import Path
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
folder = root / 'runtime/src/nvn'
written = (folder / 'nvn_written.cpp').read_text()
native = (folder / 'reflection_native_vertex.cpp').read_text()
vk = (folder / 'nvn_vk.cpp').read_text()

def body(text, signature):
    start = text.index(signature)
    opening = text.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]

out = root / 'build/ray-query' / ('native-lifetime-' + uuid.uuid4().hex[:8])
out.mkdir()
cpp = out / 'test.cpp'
feature_begin = vk.index('    const uint64_t robust_alignment=')
feature_end = vk.index('    if(compact_requested)log(', feature_begin)
cpp.write_text(r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>
#include <cstdio>
constexpr unsigned VK_FALSE=0,VK_TRUE=1;
constexpr uint64_t VK_WHOLE_SIZE=UINT64_MAX;
void log(const char*,...){ }
struct Robust {unsigned robustBufferAccess2=1,robustImageAccess2=0,nullDescriptor=0;} robust2;
struct Properties {uint64_t robustUniformBufferAccessSizeAlignment=16,robustStorageBufferAccessSizeAlignment=16;} robust2_props;
struct Features {struct {unsigned robustBufferAccess=1;} features;} features;
uint64_t g_compact_uniform_alignment=0;bool g_native_vertex_robustness=false;
void negotiate(bool compact_requested,bool native_capture_requested){
''' + vk[feature_begin:feature_end] + r'''
}
using VkBuffer=uint64_t; using VkCommandBuffer=uint64_t;
struct Upload { VkBuffer buffer{}; uint64_t offset{}; uint8_t* ptr{}; };
struct VkDescriptorBufferInfo { VkBuffer buffer; uint64_t offset,range; };
std::vector<uint8_t> storage(1<<20),guest(4096);
uint64_t g_upload_used=0,g_upload_size=storage.size(),g_upload=1,overwrites=0;
uint8_t* g_upload_ptr=storage.data();
bool async_gpu(){return false;}
Upload frame_upload_alloc(uint64_t,uint64_t){throw std::runtime_error("async");}
void upload_note_overwrite(){++overwrites;}
uint64_t upload_overwrite_generation(){return overwrites;}
namespace replay {void dedup_reset(){} }
''' + body(vk, 'Upload upload_alloc(') + r'''
constexpr uint64_t kAlign=256,kTail=0x10000+16;
struct Region {uint64_t size=0,cap=0; Upload up; std::shared_ptr<std::vector<uint8_t>> before;};
using Regions=std::map<const uint8_t*,Region>; using It=Regions::iterator;
Regions g_regions; uint64_t g_binds=0,g_shared=0,g_merged=0;
std::vector<VkDescriptorBufferInfo> g_native_written_uploads;
bool g_native_written_overflow=false,tracking=true;
bool native_written_tracking(){return tracking;}
struct Filter {void add(uintptr_t,uint64_t){} } g_written_filter;
bool buffer_range_fastpath_on(){return false;}
uint64_t bind_align(){return 256;}
void write_after_read(VkCommandBuffer){}
void dedup_invalidate(const uint8_t*,uint64_t){}
''' + body(written, 'void native_storage_track(')
    + body(written, 'void native_written_track(')
    + body(written, 'std::vector<It> overlapping(')
    + body(written, 'Upload alloc_anchored(')
    + body(written, 'Upload at(')
    + body(written, 'It containing(') + r'''
void copy_regions(VkCommandBuffer,const std::vector<It>& regions,const uint8_t* p,uint64_t size,const Upload& to){
 for(auto it:regions){auto lo=std::max(it->first,p),hi=std::min(it->first+it->second.size,p+size);
  if(lo<hi)std::memcpy(to.ptr+(lo-p),it->second.up.ptr+(lo-it->first),hi-lo);}
}
''' + body(written, 'Upload written_bind(') + r'''
namespace replay {
uint64_t untracked=0;uint64_t written_untracked_count(){return untracked;}
''' + body(written, 'void written_track_storage(')
    + body(written, 'bool written_upload_overlaps(') + r'''
}
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
const uint8_t* mapped_upload_bytes(VkBuffer b,uint64_t off,uint64_t n){
 return b==g_upload&&off<=g_upload_size&&n<=g_upload_size-off?g_upload_ptr+off:nullptr;
}
struct Capture {
 uint64_t generation=upload_overwrite_generation();
 uint64_t untracked_generation=replay::written_untracked_count();
 std::vector<VkDescriptorBufferInfo> readonly_inputs;
''' + body(native, 'void validate_readonly_inputs(') + r'''
};
int main(){
 for(bool compact:{false,true})for(bool capture:{false,true})for(unsigned available:{0u,1u})for(uint64_t alignment:{0ull,16ull,128ull,256ull,512ull}){
  robust2.robustBufferAccess2=available;robust2_props={alignment,alignment};negotiate(compact,capture);
  bool bounded=available&&alignment&&alignment<=256;
  assert(bool(g_compact_uniform_alignment)==(compact&&bounded));
  assert(g_native_vertex_robustness==(capture&&bounded));
  assert(bool(robust2.robustBufferAccess2)==((compact||capture)&&bounded));
 }
 robust2.robustBufferAccess2=1;robust2_props={16,16};features.features.robustBufferAccess=0;
 negotiate(true,true);assert(!g_compact_uniform_alignment&&!g_native_vertex_robustness&&!robust2.robustBufferAccess2);
 std::fill(guest.begin(),guest.end(),0x55);
 auto original=upload_alloc(128,256);std::memset(original.ptr,0xa5,128);
 Capture c;c.readonly_inputs.push_back({original.buffer,original.offset,128});c.validate_readonly_inputs();
 // Later storage for the SAME guest bytes uses a fresh native allocation.
 auto first=written_bind(1,guest.data()+256,128,0x10000);
 assert(g_binds==1&&first.offset>=128);first.ptr[0]=0x77;c.validate_readonly_inputs();
 auto shared=written_bind(1,guest.data()+256,128,0x10000);
 assert(shared.offset==first.offset&&g_binds==2);c.validate_readonly_inputs();
 // A meeting range copies old GPU bytes into a NEW writable destination.
 auto merged=written_bind(1,guest.data()+192,256,0x10000);
 assert(merged.offset!=first.offset&&merged.ptr[64]==0x77&&g_merged==1);c.validate_readonly_inputs();
 assert(g_native_written_uploads.size()==2);
 assert(replay::written_upload_overlaps(first.buffer,first.offset,1)); // erased map entry still writable
 for(unsigned n=0;n<128;++n)assert(original.ptr[n]==0xa5);
  auto rejects=[&](Capture x){try{x.validate_readonly_inputs();assert(false);}catch(const std::runtime_error&){};};
  // Graphics storage is conservatively writable, but unrelated native slices do not poison the whole submit.
  auto graphics=upload_alloc(512,256);
  replay::written_track_storage({graphics.buffer,graphics.offset,256});c.validate_readonly_inputs();
  auto count=g_native_written_uploads.size();
  for(unsigned n=0;n<5000;++n)replay::written_track_storage({graphics.buffer,graphics.offset,256});
  assert(g_native_written_uploads.size()==count&&!g_native_written_overflow);
  Capture graphics_alias;graphics_alias.readonly_inputs={{graphics.buffer,graphics.offset+128,16}};rejects(graphics_alias);
  Capture graphics_tail;graphics_tail.readonly_inputs={{graphics.buffer,graphics.offset+256,1}};rejects(graphics_tail);
  Capture boundary;boundary.readonly_inputs={{graphics.buffer,graphics.offset+256+255,1}};boundary.validate_readonly_inputs();
  // Tracking an alias to the captured slice must reject even if the shader would only read it.
  replay::written_track_storage(c.readonly_inputs.front());rejects(c);
  g_native_written_uploads.pop_back();c.validate_readonly_inputs();
  for(auto invalid_info:{VkDescriptorBufferInfo{0,0,16},{1,0,0},{1,0,VK_WHOLE_SIZE},{1,UINT64_MAX-1,4}}){
   replay::written_track_storage(invalid_info);assert(g_native_written_overflow);rejects(c);g_native_written_overflow=false;
  }
 Capture alias;alias.readonly_inputs={{merged.buffer,merged.offset+256,1}};rejects(alias); // padding is writable
 assert(replay::written_upload_overlaps(merged.buffer,merged.offset-1,2));
 const auto padded_end=merged.offset+g_regions.begin()->second.cap;
 assert(replay::written_upload_overlaps(merged.buffer,padded_end,1)); // robustness2 rounding tail
 assert(!replay::written_upload_overlaps(merged.buffer,padded_end+255,1));
 assert(!replay::written_upload_overlaps(2,merged.offset,1));
 assert(replay::written_upload_overlaps(1,UINT64_MAX-1,4));
 assert(replay::written_upload_overlaps(0,0,1));
 Capture invalid;invalid.readonly_inputs={{2,0,16}};rejects(invalid);
 ++replay::untracked;rejects(c);--replay::untracked;
 // A real production wrap invalidates even disjoint/byte-identical contents.
 g_upload_used=g_upload_size-1;upload_alloc(16,16);assert(overwrites==1);rejects(c);
 auto& region=g_native_written_uploads.front();region.offset=UINT64_MAX-1;region.range=8;
 assert(replay::written_upload_overlaps(1,128,1));
 g_native_written_uploads.clear();g_native_written_overflow=false;
  Region extra;extra.up.buffer=1;extra.cap=16;
  for(unsigned n=0;n<4096;++n){extra.up.offset=n*512;native_written_track(extra);}
  assert(!g_native_written_overflow&&g_native_written_uploads.size()==4096);
  extra.up.offset=4096*512;
 native_written_track(extra);assert(g_native_written_overflow&&g_native_written_uploads.size()==4096);
 assert(replay::written_upload_overlaps(2,128,1)); // incomplete history rejects even disjoint handles
 tracking=false;assert(replay::written_upload_overlaps(2,128,1));
 std::puts("PASS: production monotonic upload/writable merge and padded-range validation; unrelated later writers admitted; overlap, overflow, unknown mapping and wraps rejected; CPU only");
}
''')
record = body(native, 'void record(')
save = body(native, 'void save(')
assert record.index('validate_readonly_inputs()') < record.index('replay::rebind_draw_sets')
assert save.index('validate_readonly_inputs()') < save.index('create_directory')
assert 'require(!replay::written_separate()' in native
assert 'require(vk_native_vertex_robustness()' in native
assert 'require(!replay::written_untracked_present()' in native
assert 'gpu_writer_generation' not in native
assert 'if((compact_requested||native_capture_requested)&&has_extension(dext,VK_EXT_ROBUSTNESS_2_EXTENSION_NAME))' in vk
assert 'g_compact_uniform_alignment=compact_requested?bounded_alignment:0' in vk
assert 'g_native_vertex_robustness=native_capture_requested&&bounded_alignment' in vk
assert 'robust2.robustImageAccess2=VK_FALSE;robust2.nullDescriptor=VK_FALSE' in vk
sets = (folder / 'nvn_sets.cpp').read_text()
storage_start = sets.index('case NvnSource::StorageBuffer:', sets.index('void build_sets('))
storage_case = sets[storage_start:sets.index('case NvnSource::DriverConstants:', storage_start)]
assert storage_case.index('info = storage_buffer_of(') < storage_case.index('written_track_storage(info)')
assert 'if (s->stage != ShaderStage::Compute) written_track_storage(info);' in storage_case
assert '(b.set > 1 || b.count != 1 || b.type != DescriptorType::StorageBuffer)' in sets
assert '!layout.bindings.storage_buffers.empty()' in body(sets, 'bool begin_prepared_buffers(')

def posix(p):
    p = p.resolve()
    return '/mnt/' + p.drive[0].lower() + '/' + p.as_posix()[3:]

exe = out / 'test.exe'
subprocess.run(['wsl.exe', '-d', 'Ubuntu', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', posix(cpp), '-o', posix(exe)], check=True)
subprocess.run([str(exe)], check=True)
print('Evidence:', out)
