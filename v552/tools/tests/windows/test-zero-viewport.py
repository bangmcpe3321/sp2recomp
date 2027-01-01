"""Actual viewport legalization and state memoization, mocked Vulkan; no GPU."""
from pathlib import Path
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
draw = (root / 'runtime/src/nvn/nvn_draw.cpp').read_text()


def block(signature):
    start = draw.index(signature)
    at = draw.index('{', start) + 1
    depth = 1
    while depth:
        depth += (draw[at] == '{') - (draw[at] == '}')
        at += 1
    return draw[start:at]


source = r'''
#include "nvn_pipeline_dynamic.h"
using nx::nvn::PipelineDynamicState;
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
struct Upload {VkBuffer buffer{};VkDeviceSize offset{};};
struct State {
 uint32_t stencil_ref[2]{},stencil_compare_mask[2]{},stencil_write_mask[2]{};
 float bias_factor{},bias_units{},bias_clamp{},blend_color[4]{};
 struct {bool depth_test{};} depth;
} g_state;
bool equal_slack_pass(const decltype(State::depth)&){return false;}
unsigned viewport_calls=0,scissor_calls=0,blend_calls=0,raster_calls=0;
VkViewport last_viewport{};VkRect2D last_scissor{};
void p_vkCmdSetViewport(VkCommandBuffer,uint32_t,uint32_t,const VkViewport* vp){
 assert(vp->width>0);last_viewport=*vp;++viewport_calls;
}
void p_vkCmdSetScissor(VkCommandBuffer,uint32_t,uint32_t,const VkRect2D* sc){last_scissor=*sc;++scissor_calls;}
void p_vkCmdSetBlendConstants(VkCommandBuffer,const float*){++blend_calls;}
void raster_dynamic(VkCommandBuffer,bool){++raster_calls;}
'''
start = draw.index('struct Bound {')
end = draw.index('} g_bound;', start) + len('} g_bound;')
source += draw[start:end]
source += '\nuint64_t g_state_set=0,g_state_kept=0;\n'
source += 'template <typename T>\n' + block('bool same_bytes(') + '\n'
source += block('void legalize_zero_width_viewport(') + '\n'
source += block('void set_dynamic(') + '\n'
source += r'''
int main(){
 const VkViewport original{25,90,0,-64,0.25f,0.75f};
 const VkRect2D scissor{{3,4},{80,70}};
 for(auto topology:{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN}){
  auto vp=original;auto sc=scissor;legalize_zero_width_viewport(vp,sc,topology,2);
  assert(vp.width==1&&vp.x==0&&vp.y==0&&vp.height==1&&vp.minDepth==0&&vp.maxDepth==1);
  assert(sc.offset.x==0&&sc.offset.y==0&&!sc.extent.width&&!sc.extent.height);
  set_dynamic(nullptr,vp,sc);
 }
 assert(viewport_calls==1&&scissor_calls==1&&blend_calls==1&&raster_calls==1);
 // The first real draw after empty coverage MUST restore its scissor/viewport;
 // no guest viewport/scissor fields are overwritten by legalization.
 auto vp=original;vp.width=128;auto sc=scissor;legalize_zero_width_viewport(vp,sc,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,2);
 set_dynamic(nullptr,vp,sc);assert(viewport_calls==2&&scissor_calls==2&&last_scissor.extent.width==80);
 set_dynamic(nullptr,vp,sc);assert(viewport_calls==2&&scissor_calls==2);
 g_bound=Bound{};set_dynamic(nullptr,vp,sc);assert(viewport_calls==3&&scissor_calls==3);
 // Nonzero widths, including fractional widths, are byte-identical for ALL modes.
 for(auto width:{0.125f,1.0f,1280.0f})for(unsigned mode=0;mode<3;++mode){
  auto a=original;a.width=width;auto before=a;auto b=scissor;
  legalize_zero_width_viewport(a,b,VK_PRIMITIVE_TOPOLOGY_POINT_LIST,mode);
  assert(same_bytes(a,before)&&same_bytes(b,scissor));
 }
 // Lines/points and polygon point/line modes may produce fragments even with
 // zero width: fail explicitly, never silently clamp or discard their work.
 for(auto topology:{VK_PRIMITIVE_TOPOLOGY_POINT_LIST,VK_PRIMITIVE_TOPOLOGY_LINE_LIST,VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST})
 for(unsigned mode=0;mode<3;++mode){
  if(topology==VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST&&mode==2)continue;
  auto a=original;auto b=scissor;bool threw=false;
  try{legalize_zero_width_viewport(a,b,topology,mode);}catch(const std::runtime_error&){threw=true;}
  assert(threw&&same_bytes(a,original)&&same_bytes(b,scissor));
  for(unsigned dimension=0;dimension<2;++dimension){
   a=original;b=scissor;(dimension?b.extent.height:b.extent.width)=0;
   legalize_zero_width_viewport(a,b,topology,mode);assert(a.width==1&&!b.extent.width&&!b.extent.height);
  }
 }
 // Signed zero follows the same legal empty-coverage path.
 vp=original;vp.width=-0.0f;sc=scissor;legalize_zero_width_viewport(vp,sc,VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,2);assert(vp.width==1&&!sc.extent.width);
 std::puts("PASS: production zero-width viewport coverage, preserved draw/state, memoized scissor restoration, unsupported point/line rejection");
}
'''
call = draw.index('    legalize_zero_width_viewport(vp, sc,')
assert call < draw.index('    set_dynamic(cb, vp, sc);', call) < draw.index('p_vkCmdDrawIndexed(cb,', call)
assert 'return' not in draw[call:draw.index('    set_dynamic(cb, vp, sc);', call)]
out = root / 'build/ai-hooks' / ('viewport-test-' + uuid.uuid4().hex[:8])
out.mkdir(parents=True)
(out / 'test.cpp').write_text(source)


def wsl(path):
    value = path.resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', '-I/home/hexa/vkheaders/include',
                '-I' + wsl(root / 'runtime/include'),
                '-I' + wsl(root / 'runtime/src'), '-I' + wsl(root / 'runtime/src/nvn'),
                wsl(out / 'test.cpp'), '-o', wsl(out / 'test.exe')], check=True)
subprocess.run([str(out / 'test.exe')], check=True)
print(out)
