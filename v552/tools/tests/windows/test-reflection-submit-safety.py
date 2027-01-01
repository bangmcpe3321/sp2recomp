"""Execute production submission retirement with injected queue failures; no GPU/game."""
from pathlib import Path
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
folder = root / 'runtime/src/nvn'
frames = (folder / 'nvn_frames.cpp').read_text()
vk = (folder / 'nvn_vk.cpp').read_text()

def block(text, signature):
    start = text.index(signature)
    at = text.index('{', start) + 1
    depth = 1
    end = at
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end]

source = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <vector>
using VkCommandBuffer=uint64_t;using VkSemaphore=uint64_t;using VkFence=uint64_t;
using VkDescriptorPool=uint64_t;using VkCommandPool=uint64_t;
constexpr uint64_t VK_NULL_HANDLE=0;constexpr int VK_SUCCESS=0;
constexpr unsigned kMaxParts=8;
struct WriteBack {bool wait_for_submit=false;};
'''+block(frames, 'struct Slot {')+r''';
Slot g_slots[1];Slot* g_current=nullptr;unsigned g_slot_count=1,g_max_replays=2;
std::atomic<uint64_t> g_submitted{0},g_completed{0},g_barrier{0};
uint64_t g_head=0,g_tail=0,g_chunk_from=0;
bool g_slot_pools=false,full_wait=false,pipeline=false,sync_chunks=true;
int failed_cb=-1,reset_result=0;unsigned writebacks=0,retirements=0;
std::vector<uint64_t> queued,waited,collected,discarded,reset_cbs;
unsigned reset_pools=0,reset_descriptors=0;
struct {uint64_t submits=0,replay_ns=0,throttled=0,waited_first=0,waited_whole=0,chunks=0;} g_stats;
struct {uint64_t submits=0,chunked=0,chunks=0,first_ns=0;} g_sync_chunk_stats;
struct {void reset(){}} g_frame_chunk_gate;
namespace plat {uint64_t monotonic_ns(){return 100;}}
namespace replay {uint64_t written_bind_count(){return 0;}}
bool pipelined(){return pipeline;}bool synchronous_chunks(){return sync_chunks;}
void log(const char*,...){}
[[noreturn]] void gpu_hung(const char*){throw std::runtime_error("fail-stop");}
int vk_device(){return 1;}
void pass_end_only(VkCommandBuffer,uint64_t){}
void gpu_busy_part_begin(unsigned,unsigned,VkCommandBuffer){}
void gpu_busy_part_end(unsigned,unsigned,VkCommandBuffer){}
void gpu_busy_retired(unsigned,unsigned){}
bool janitor_on(){return false;}void janitor_run(std::function<void()> f){f();}
void free_retired_images(uint64_t){}
int p_vkResetCommandPool(int,VkCommandPool,unsigned){assert(full_wait);++reset_pools;return reset_result;}
int p_vkResetDescriptorPool(int,VkDescriptorPool,unsigned){assert(full_wait);++reset_descriptors;return reset_result;}
int p_vkResetCommandBuffer(VkCommandBuffer cb,unsigned){assert(full_wait);reset_cbs.push_back(cb);return reset_result;}
void counter_queries_collect(VkCommandBuffer cb,const std::vector<WriteBack>*){assert(full_wait);collected.push_back(cb);}
void counter_queries_discard(VkCommandBuffer cb){discarded.push_back(cb);}
bool counter_queries_pending(VkCommandBuffer){return false;}
void apply_write_backs(Slot& s){assert(full_wait);writebacks+=s.write_backs.size();s.write_backs.clear();}
void wait_fences(const VkFence* fences,uint32_t n){waited.assign(fences,fences+n);assert(n==queued.size());full_wait=true;}
bool submit_part(VkCommandBuffer cb,VkFence,VkSemaphore,VkSemaphore){if(int(cb)==failed_cb)return false;queued.push_back(cb);full_wait=false;return true;}
bool begin_part(VkCommandBuffer){return true;}
'''+block(frames, 'uint32_t queued_fences(')+'\n'+block(frames, 'bool retire_oldest()')+'\n'+block(frames, 'void retire_through(')+'\n'+block(frames, 'uint32_t replays_in_flight()')+'\n'+block(frames, 'VkCommandBuffer next_part(')+'\n'+block(frames, 'bool frame_submit(')+r'''
void prepare(){
 queued.clear();waited.clear();collected.clear();discarded.clear();reset_cbs.clear();reset_pools=reset_descriptors=0;
 full_wait=false;failed_cb=-1;reset_result=0;
 auto& s=g_slots[0];g_current=&s;s.part=s.queued=s.waited=0;s.ok=true;s.serial=0;s.replay=true;s.split_part=-1;
 s.descriptors_used=true;s.pool_used=true;s.pool=9;s.descriptors=10;s.write_backs.clear();
 for(unsigned i=0;i<kMaxParts;i++){s.cbs[i]=100+i;s.fences[i]=200+i;}
}
int main(){
 for(bool pools:{false,true})for(bool pipe:{false,true}){
  g_slot_pools=pools;pipeline=pipe;sync_chunks=!pipe;
  prepare();auto& s=g_slots[0];next_part(s);next_part(s);
  auto before=writebacks;assert(frame_submit(0,0,{{false}},true));
  assert(full_wait&&waited.size()==3&&collected.size()==3&&writebacks==before+1);
  // A queued prefix cannot publish counters/writebacks for an unqueued suffix.
  prepare();next_part(s);failed_cb=101;before=writebacks;
  assert(!frame_submit(0,0,{{false}},true));
  assert(full_wait&&waited.size()==1&&collected.empty()&&writebacks==before&&!g_current);
  assert(discarded.size()==2&&reset_descriptors==1);
  assert(pools?(reset_pools==1&&reset_cbs.empty()):(reset_pools==0&&reset_cbs.size()==2));
  // A failed intermediate part poisons the entire sequence, even if the next CB begins.
  prepare();failed_cb=100;next_part(s);assert(!s.ok);failed_cb=-1;
  assert(!frame_submit(0,0,{{false}},true));assert(queued.empty()&&collected.empty());
  // The reset itself must succeed before resource owners may be discarded.
  prepare();failed_cb=100;reset_result=-1;bool stopped=false;
  try{frame_submit(0,0,{},true);}catch(const std::runtime_error&){stopped=true;}assert(stopped);
 }
 std::puts("PASS: full-fence publication, queue-prefix drain, missing-part rejection, pool/CB reset ownership, failed-reset fail-stop");
}
'''

legacy = 'static bool g_legacy_recording=false;\n' + '\n'.join(block(frames,s) for s in [
    'uint64_t frame_pending_serial()', 'void frame_legacy_begin()', 'void frame_legacy_retire('])
source = source.replace('int main(){',legacy+r'''
int main(){
 assert(!frame_pending_serial());frame_legacy_begin();assert(frame_pending_serial()==1);
 assert(g_completed==0);frame_legacy_retire(false);assert(g_completed==0&&g_submitted==0&&!frame_pending_serial());
 bool stopped=false;try{frame_legacy_retire(false);}catch(const std::runtime_error&){stopped=true;}assert(stopped);
 frame_legacy_begin();assert(frame_pending_serial()==1);stopped=false;
 try{frame_legacy_begin();}catch(const std::runtime_error&){stopped=true;}assert(stopped&&frame_pending_serial()==1);
 frame_legacy_retire(true);
 assert(g_completed==1&&g_submitted==1&&!frame_pending_serial());
 // Abandonment after a completed submit never advances either serial.
 frame_legacy_begin();assert(frame_pending_serial()==2);frame_legacy_retire(false);
 assert(g_completed==1&&g_submitted==1&&!frame_pending_serial());
 frame_legacy_begin();assert(frame_pending_serial()==2);frame_legacy_retire(true);
 assert(g_completed==2&&g_submitted==2&&!frame_pending_serial());
''')
legacy_wait = block(vk, 'bool end_and_wait(')
assert legacy_wait.index('if(w!=VK_SUCCESS)gpu_hung(') < legacy_wait.index('frame_legacy_retire(true)')
assert legacy_wait.count('frame_legacy_retire(false)') == 3
assert 'frame_legacy_begin()' in block(vk, 'bool begin(')

# Check all production consumers reject failure before publishing/readback/present.
submit = block(vk, 'void gpu_submit(')
assert submit.index('rdoc_capture_end(') < submit.index('if (!submitted)') < submit.index('draw_end_submit();')
assert submit.index('gpu_hung("incomplete submission') < submit.index('gpu_profile_collect()')
for signature, publication in [('void present_headless(', 'if (dump) frame_dump_write'), ('void gpu_present(', 'VkPresentInfoKHR pi')]:
    body = block(vk, signature)
    assert body.index('if (!submitted)') < body.index(publication)
assert 'dump || dump_swap' in block(vk, 'void gpu_present(')

out = root / 'build/ray-query' / ('submit-safety-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)
cpp = out / 'test.cpp'
cpp.write_text(source)
exe = out / 'test.exe'
def posix(path):
    path = path.resolve()
    return '/mnt/' + path.drive[0].lower() + '/' + path.as_posix()[3:]
subprocess.run(['wsl.exe', '-d', 'Ubuntu', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O1', '-static', posix(cpp), '-o', posix(exe)], check=True)
subprocess.run([str(exe)], check=True)
print('PASS: actual production frame_submit/next_part/retirement bodies and caller publication guards; no GPU or gameplay')
