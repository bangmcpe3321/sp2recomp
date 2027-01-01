"""Check actual native admission against a captured VS; CPU only, no game or Vulkan device."""
from pathlib import Path
import argparse
import json
import subprocess
import uuid

root = Path(__file__).resolve().parents[3]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('capture', type=Path)
args = parser.parse_args()
scene = json.loads((args.capture / 'scene.json').read_text())
draw = next(d for d in scene['draws'] if d['fs'] == '9fd52ea5b73a5bcd')
folder = root / 'runtime/src/nvn'
native = (folder / 'reflection_native_vertex.cpp').read_text()
start = native.index('bool native_vertex_uniform_binding(')
end = native.index('\n}', start) + 2
predicate = native[start:end]
out = root / 'build/ray-query' / ('native-uniforms-' + uuid.uuid4().hex[:8])
out.mkdir()
(out / 'original.spv').write_bytes((args.capture / draw['vs_file']).read_bytes())
cpp = out / 'test.cpp'
cpp.write_text(r'''
#include "nvn_shaders.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstring>
using namespace nx::nvn;
''' + predicate + r'''
int main(int argc,char** argv){
 assert(argc==2);std::ifstream f(argv[1],std::ios::binary);
 std::vector<char> bytes((std::istreambuf_iterator<char>(f)),{});
 assert(!bytes.empty()&&bytes.size()%4==0);std::vector<uint32_t> code(bytes.size()/4);
 std::memcpy(code.data(),bytes.data(),bytes.size());ShaderReflection r;std::string error;
 assert(reflect_spirv(code.data(),code.size(),r,&error));assert(r.stage==ShaderStage::Vertex);
 unsigned support=0,guest=0;DescriptorBinding canonical;
 for(const auto& b:r.bindings){
  assert(native_vertex_uniform_binding(b));
  if(b.nvn.source==NvnSource::SupportBuffer){++support;canonical=b;
   assert(b.set==0&&b.binding==0&&b.name=="support_buffer"&&b.nvn.bank==-1&&b.nvn.index==-1);
   // Regression: the former unconditional guest-UBO guard rejects this actual declaration.
   assert(b.nvn.source!=NvnSource::UniformBlock);
  }else{++guest;assert(b.nvn.source==NvnSource::UniformBlock&&b.nvn.bank>=3&&b.nvn.bank<=6);}
 }
 assert(support==1&&guest==4);
 auto rejected=[&](DescriptorBinding b){assert(!native_vertex_uniform_binding(b));};
 auto b=canonical;b.set=1;rejected(b);b=canonical;b.binding=1;rejected(b);
 b=canonical;b.name="unknown";rejected(b);b=canonical;b.nvn.bank=3;rejected(b);
 b=canonical;b.nvn.index=0;rejected(b);b=canonical;b.count=2;rejected(b);
 b=canonical;b.type=DescriptorType::StorageBuffer;rejected(b);
 for(auto source:{NvnSource::Unknown,NvnSource::DriverConstants,NvnSource::ConstantData,NvnSource::UniformAsStorage}){
  b=canonical;b.nvn.source=source;rejected(b);
 }
 b=canonical;b.nvn.source=NvnSource::UniformBlock;b.nvn.bank=3;b.nvn.index=0;
 assert(native_vertex_uniform_binding(b));b.nvn.bank=4;rejected(b);
 b.nvn.index=-1;rejected(b);b.nvn.index=18;b.nvn.bank=21;rejected(b);
 std::puts("PASS: actual selected VS support declaration admitted; four guest banks and unsupported/malformed sources checked; CPU only");
}
''')
def posix(p):
    p = p.resolve()
    return '/mnt/' + p.drive[0].lower() + '/' + p.as_posix()[3:]
exe = out / 'test.exe'
subprocess.run(['wsl.exe', '-d', 'Ubuntu', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                '-std=c++20', '-O1', '-static', '-DNX_SHADERS_STANDALONE', '-I' + posix(folder),
                posix(cpp), posix(folder / 'nvn_spirv_reflect.cpp'), '-o', posix(exe)], check=True)
subprocess.run([str(exe), str(out / 'original.spv')], check=True)
print('Evidence:', out)
