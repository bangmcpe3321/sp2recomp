"""Emit production immutable-upload and dedup lifetime/padding checks, without GPU use."""
from pathlib import Path
import argparse,subprocess,sys,tempfile
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--emit',type=Path,required=True)
args=parser.parse_args()
root=Path(__file__).resolve().parents[3]
source=(root/'runtime/src/nvn/nvn_sets.cpp').read_text()
with tempfile.TemporaryDirectory() as temp:
    uniform=Path(temp)/'uniform.cpp'
    subprocess.run([sys.executable,str(Path(__file__).with_name('test-uniform-upload-hints.py')),'--emit',str(uniform)],check=True,capture_output=True)
    prefix=uniform.read_text().split('unsigned checks=0;')[0]
helper=source[source.index('constexpr size_t kImmutableUploadSlots='):source.index('// The sets being built:')]
code=prefix+'\nconstexpr size_t kSupportBlocks=128,kBlocks=32;\n'+helper+r'''
unsigned checks=0;
void check(bool value){++checks;if(!value){std::fprintf(stderr,"FAIL check %u\n",checks);std::abort();}}
std::vector<uint8_t> data(1<<20);
uint64_t fingerprint=0xcbf29ce484222325ull;
void reset(){dedup_reset();cursor=0;immutable_upload_hints_reset();}
void request(const uint8_t* p,uint64_t bytes,uint64_t padded,size_t slot,bool guest){
    auto info=immutable_upload_of(0,p,bytes,padded,slot,guest);
    uint64_t n=guest?std::max<uint64_t>((bytes+15)&~15ull,padded):padded;
    check(info.range==n&&info.offset%256==0);
    if(guest&&pending){check(info.buffer==2);return;}
    check(info.buffer==1&&info.offset+n<=ring.size());
    check(!p||!bytes||std::memcmp(ring.data()+info.offset,p,bytes)==0);
    for(uint64_t i=p?bytes:0;i<n;++i)if(ring[info.offset+i]!=0)check(false);
    for(uint64_t i=0;i<n;++i)fingerprint=(fingerprint^ring[info.offset+i])*0x100000001b3ull;
}
uint64_t random_state=0x7287891;
uint64_t random_value(){random_state^=random_state<<13;random_state^=random_state>>7;random_state^=random_state<<17;return random_state;}
int main(int argc,char** argv){
    for(auto& b:data)b=uint8_t(random_value());reset();
    if(argc>1){
        // Force the outer prepared-set snapshot to be absent: isolate immutable
        // slice lookup versus the original production dedup path.
        const auto start=std::chrono::steady_clock::now();uint64_t sum=0;
        for(unsigned i=0;i<1000000;++i){
            auto a=immutable_upload_of(0,data.data(),1392,1392,0,false);
            auto b=immutable_upload_of(0,data.data()+4096,4096,4096,128,false);
            sum+=a.offset+b.offset;
        }
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        std::printf("bench %.3f ms hits=%llu original=%llu sum=%llu\n",ms,(unsigned long long)g_immutable_upload_hits,(unsigned long long)g_immutable_upload_misses,(unsigned long long)sum);return 0;
    }
    for(unsigned slot=0;slot<kImmutableUploadSlots;++slot){
        request(data.data()+slot*256,96,256,slot,false);
        request(data.data()+slot*256,96,256,slot,false);
    }
    // Same address/slot, changed payload size and zero padding.
    for(unsigned i=0;i<100;++i){request(data.data(),(i%2)?128:64,(i%3)?256:4096,0,true);}
    for(unsigned i=0;i<1800;++i){
        const auto slot=random_value()%(kImmutableUploadSlots+5);
        const auto at=random_value()%4000*16;
        const uint64_t n=16+random_value()%512;
        const uint64_t padded=(n+255)&~255ull;
        const bool guest=(i%3)==0;
        if(i%19==0){data[at]^=uint8_t(i);dedup_invalidate(data.data()+at,n);}
        if(i%37==0)reset();
        if(i%43==0){pending=true;request(data.data()+at,n,padded,slot,true);pending=false;descriptor_input_barrier();}
        if(i%59==0){slow=true;request(data.data()+at,n,padded,slot,guest);slow=false;}
        request(data.data()+at,n,padded,slot,guest);
        request(data.data()+at,n,padded,slot,guest);
    }
    request(nullptr,0,4096,0,true);request(nullptr,0,4096,0,false);
    // A submit reset alone must prevent stale host-block reuse when the same
    // stable host allocation is rewritten for a later submit.
    reset();request(data.data(),128,256,1,false);
    immutable_upload_hints_reset();data[0]^=0xff;dedup_reset();
    request(data.data(),128,256,1,false);
    // Ring rotation in a miss changes the epoch: do not publish that miss under
    // the old epoch, and still return a correctly copied/padded range.
    cursor=ring.size()-16;request(data.data()+128,128,256,2,false);
    request(data.data()+128,128,256,2,false);
    std::printf("PASS checks=%u digest=%llx hits=%llu original=%llu metadata=%zu\n",checks,(unsigned long long)fingerprint,
        (unsigned long long)g_immutable_upload_hits,(unsigned long long)g_immutable_upload_misses,sizeof g_immutable_upload_hints);
}
'''
args.emit.write_text(code)
print(args.emit)
