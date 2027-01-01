"""Exact differential check of the production unwritten-input pointer scan."""
from pathlib import Path
import argparse
import subprocess
import uuid

root = Path(__file__).resolve().parents[4]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--corpus', type=Path, help='Bounded audit stream: 16-byte name, little-endian size, SPIR-V bytes.')
a = p.parse_args()
source = (root / 'v552/runtime/src/nvn/nvn_spirv_patch.cpp').read_text()
start = source.index('bool default_unwritten_inputs(')
end = source.index('\nuint32_t unwritten_inputs(', start)
actual = source[start:end]
guard = '''        } else if (n.op == 62 || n.op == 63 || n.op == 57 || n.op == 12 || n.op == 83 || n.op == 67) {
            // Only these opcodes can make other_pointer_use(..., false) true.
            // Arithmetic instructions cannot escape a patched pointer.
'''
assert actual.count(guard) == 1
baseline = actual.replace(guard, '        } else {\n', 1)
helper_start = source.index('bool other_pointer_use(')
helper_end = source.index('\n}  // namespace', helper_start)
helper = source[helper_start:helper_end]
out = root / 'v552/build/ai-hooks' / ('pointer-scan-test-' + uuid.uuid4().hex[:8])
out.mkdir()
cpp = r'''
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <vector>
struct Inst {size_t at;uint32_t op,len;};
enum:uint32_t {OpTypeInt=21,OpTypeFloat=22,OpTypeVector=23,OpTypePointer=32,OpFunction=54,
 OpVariable=59,OpLoad=61,OpAccessChain=65,OpInBoundsAccessChain=66,OpDecorate=71,StorageInput=1,DecorationLocation=30};
''' + helper + '\nnamespace original {\n' + baseline + '\n}\nnamespace optimized {\n' + actual + r'''
}
uint64_t checks=0;double before_ms=0,after_ms=0;
void compare(const std::vector<uint32_t>& in,uint32_t mask){
 std::vector<uint32_t> left{0xdeadbeef},right{0xdeadbeef};bool l=false,r=false;
 for(unsigned order=0;order<2;order++){
  const bool fast=((checks&1)!=0)^(order!=0);
  auto begin=std::chrono::steady_clock::now();
  if(fast)r=optimized::default_unwritten_inputs(in,mask,right);
  else l=original::default_unwritten_inputs(in,mask,left);
  double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
  (fast?after_ms:before_ms)+=ms;
 }
 assert(l==r&&left==right);checks++;
}
std::vector<uint32_t> authored(uint32_t escape,unsigned padding=0){
 std::vector<uint32_t> v{0x07230203,0x10000,0,100000,0};
 auto op=[&](uint32_t code,std::initializer_list<uint32_t> args){v.push_back(uint32_t(args.size()+1)<<16|code);v.insert(v.end(),args);};
 op(15,{4,30,0x6e69616d,0,10,11});op(71,{10,30,0});op(71,{11,30,1});
 op(22,{1,32});op(23,{2,1,4});op(32,{3,1,2});op(32,{4,1,1});
 op(59,{3,10,1});op(59,{3,11,1});op(54,{1,30,0,1});op(248,{31});
 op(61,{2,40,10});op(65,{4,41,10,50});op(61,{1,42,41});
 for(unsigned i=0;i<padding;i++)op(129,{1,100+i,42,42});
 switch(escape){
  case 0:break;
  case 62:op(62,{10,40});break;
  case 63:op(63,{10,11});break;
  case 57:op(57,{1,43,100,10});break;
  case 12:op(12,{1,43,100,13,10});break;
  case 83:op(83,{3,43,10});break;
  case 67:op(67,{4,43,10,50});break;
 }
 op(253,{});op(56,{});return v;
}
int main(int argc,char** argv){
 // A future helper change must not silently introduce a skipped escape opcode.
 for(uint32_t opcode=0;opcode<=0xffff;opcode++){
  uint32_t words[12];for(unsigned i=0;i<12;i++)words[i]=100+i;
  words[0]=12u<<16|opcode;
  for(uint32_t len=1;len<=12;len++)for(uint32_t id=101;id<112;id++)
   if(other_pointer_use(words,opcode,len,id,false))
    assert(opcode==62||opcode==63||opcode==57||opcode==12||opcode==83||opcode==67);
 }
 for(uint32_t escape:{0u,62u,63u,57u,12u,83u,67u}){
  auto in=authored(escape,2000);std::vector<uint32_t> result;
  assert(optimized::default_unwritten_inputs(in,3,result)==(escape==0));
  for(uint32_t mask:{0u,1u,2u,3u,0xffffu,0xffffffffu})compare(in,mask);
 }
 auto valid=authored(0);
 for(size_t cut=0;cut<valid.size();cut++){
  auto in=valid;in.resize(cut);compare(in,3);
 }
 for(size_t at=5;at<valid.size();at+=valid[at]>>16){
  auto in=valid;in[at]=0;compare(in,3);in[at]=0xffff0000;compare(in,3);
 }
 // SPIR-V 1.4 keeps private variables in the entry-point interface.
 auto newer=valid;newer[1]=0x10400;compare(newer,3);
 // Loads do not escape pointers when the helper's load argument is false.
 uint32_t load[]={4u<<16|61,1,2,10};assert(!other_pointer_use(load,61,4,10,false));
 uint64_t modules=0,bytes=0;
 if(argc==2){std::ifstream f(argv[1],std::ios::binary);assert(f);
  for(;;){char key[16];f.read(key,16);if(!f.gcount())break;assert(f.gcount()==16);
   uint32_t n=0;f.read((char*)&n,4);assert(f&&n>=20&&n<=4*1024*1024&&n%4==0);
   bytes+=n;assert(bytes<=256*1024*1024);std::vector<uint32_t> words(n/4);
   f.read((char*)words.data(),n);assert(f);
   for(uint32_t mask:{0u,1u,0x5555u,0xffffu,0xffffffffu})compare(words,mask);
   modules++;assert(modules<=8192);
  }
 }
 printf("PASS pointer escape scan: %llu exact result/output checks, %llu corpus modules; measured CPU %.3f -> %.3f ms (not game performance)\n",
  (unsigned long long)checks,(unsigned long long)modules,before_ms,after_ms);
}
'''
(out / 'test.cpp').write_text(cpp)
def posix(path):
    path = path.resolve()
    return '/mnt/' + path.drive[0].lower() + '/' + path.as_posix()[3:]
exe = out / 'test.exe'
subprocess.run(['wsl.exe', '-d', 'Ubuntu', '--', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++', '-std=c++20', '-O2', '-static', posix(out / 'test.cpp'), '-o', posix(exe)], check=True)
command = [str(exe)] + ([str(a.corpus.resolve())] if a.corpus else [])
result = subprocess.check_output(command, text=True)
(out / 'result.txt').write_text(result)
print(result, end='')
print(out)
