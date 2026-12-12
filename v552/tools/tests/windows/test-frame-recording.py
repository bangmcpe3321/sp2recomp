"""Exercise the actual Vulkan recorder code without creating a GPU or running gameplay."""
from pathlib import Path
import os,re,subprocess,tempfile
root=Path(__file__).resolve().parents[3]
source=(root/'runtime/src/nvn/nvn_vk.cpp').read_text()
recorder=source[source.index('const char* frame_csv_path()'):source.index('\nbool g_ready = false')]
code=r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
namespace nx {inline std::atomic<uint64_t> g_frame{0};template<class...T>void log(const char*,T...){};namespace plat{uint64_t monotonic_ns(){return 0;}}}
namespace plat {FILE* fopen_utf8(const char* p,const char* m){return std::fopen(p,m);}}
template<class...T>void log(const char*,T...){}
uint64_t pipelines=0;
void pipeline_compile_totals(uint64_t& count,uint64_t& ns){count=pipelines;ns=pipelines*1000;}
'''+ '#include "'+str(root/'runtime/src/slow_load_scope.h').replace('\\','/')+'"\n'+recorder+r'''
int main(int argc,char** argv){
 const size_t expected=std::stoul(argv[1]);assert(frame_sample_limit()==expected);
 sample_present(10000000);
 if(!frame_csv_path()){
  note_submit_cost(1,2,3,4,5);sample_present(11000000);
  assert(g_present_samples.empty()&&g_submit_cost.total_ns==0);flush_present_samples();
  std::cout<<"PASS disabled recorder retains nothing\n";return 0;
 }
 assert(g_present_samples.empty());
 for(size_t i=1;i<=expected+5;++i){
  nx::g_frame=i;pipelines=i;g_present_interval=(i%2)+1;
  note_submit_cost(100,200,300,600,7);
  sample_present(10000000+i*1000000);
 }
 assert(g_present_samples.size()==expected&&g_present_samples.capacity()==expected);
 assert(g_present_next==5&&g_submit_cost.total_ns==0);
 flush_present_samples();
 std::ifstream stream(frame_csv_path());std::string line;std::getline(stream,line);
 assert(line.find("requested_interval")!=std::string::npos);
 for(size_t i=6;i<=expected+5;++i){
  assert(bool(std::getline(stream,line)));
  assert(line.rfind(std::to_string(i)+",1.000000,"+std::to_string((i%2)+1)+",1,0.001000,0.000100,0.000200,0.000300,0.000600,7",0)==0);
 }
 assert(!std::getline(stream,line));
 std::cout<<"PASS bounded allocation, chronological wrap, pipeline deltas, wait/replay costs and CSV output\n";
}
'''
with tempfile.TemporaryDirectory(prefix='sp2-frame-recorder-') as temporary:
    work=Path(temporary);p=work/'test.cpp';p.write_text(code)
    exe=work/'test'
    subprocess.run(['g++','-std=c++20','-O1','-fsanitize=address,undefined',str(p),'-o',str(exe)],check=True)
    for value,expected in [('64',64),('1',64),('16384',16384),('120001',120000),('invalid',16384),('-1',16384),('0',16384)]:
        env=os.environ.copy();env['NX_FRAME_SAMPLE_LIMIT']=value;env['NX_FRAME_CSV']=str(work/'frames.csv')
        subprocess.run([str(exe),str(expected)],env=env,check=True)
    env=os.environ.copy();env.pop('NX_FRAME_CSV',None);env.pop('NX_FRAME_SAMPLE_LIMIT',None)
    subprocess.run([str(exe),'16384'],env=env,check=True)
print('PASS 8 actual recorder scenarios; no Vulkan device or game launched')
