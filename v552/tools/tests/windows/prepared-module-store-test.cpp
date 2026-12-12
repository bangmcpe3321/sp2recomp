#include "prepared_module_store.h"
#include <cstdlib>
#include <cstdio>
using namespace nx::nvn;
static void check(bool value){if(!value)std::abort();}
int main(){
    const std::string a(40,'a');std::string collision=a;collision[39]='b';std::string b=a;b[0]='b';
    const std::vector<uint32_t> code{0x07230203,0x00010000,0,1,0};
    PreparedModuleStore store(200,2);check(store.add(a,code,true));check(store.add(a,code,true));check(store.count()==1);
    check(!store.add(collision,code,true));check(!store.add(a,code,false));auto changed=code;changed[3]++;check(!store.add(a,changed,true));
    check(store.add(b,code,false));check(store.count()==2&&store.bytes()==140);
    auto c=b;c[0]='c';check(!store.add(c,code,false));
    check(store.insert(c,code,false)==PreparedModuleStore::Admission::Capacity);
    check(store.insert(a,code,true)==PreparedModuleStore::Admission::Existing);
    check(store.insert(collision,code,true)==PreparedModuleStore::Admission::Invalid);
    PreparedModuleStore bytes(139,100);check(bytes.add(a,code,true));check(!bytes.add(b,code,false));
    const auto index=store.index();const auto header=store.header(index);check(index.size()==64&&header[12]==2&&header[16]==128);
    uint64_t size=0;std::memcpy(&size,header.data()+24,8);check(size==268);
    for(auto& [key,e]:store.entries()){
        const std::string full=key==a.substr(0,16)?a:b;
        std::string raw(reinterpret_cast<const char*>(e.words.data()),e.words.size()*4);std::vector<uint32_t> out{999};bool patched=false;
        check(PreparedModuleStore::decode(full,raw,e.metadata,out,patched)&&out==code&&patched==(full==a));
        for(size_t n=0;n<e.metadata.size();++n){auto bad=e.metadata;bad[n]^=0x20;check(!PreparedModuleStore::decode(full,raw,bad,out,patched));}
        for(size_t n=0;n<raw.size();++n)check(!PreparedModuleStore::decode(full,raw.substr(0,n),e.metadata,out,patched));
        check(!PreparedModuleStore::decode(c,raw,e.metadata,out,patched));raw[0]=0;check(!PreparedModuleStore::decode(full,raw,e.metadata,out,patched));
    }
    PreparedModuleStore empty;check(!empty.add("../bad",code,false));changed=code;changed[0]=0;check(!empty.add(a,changed,false));
    check(!empty.add(a,std::vector<uint32_t>(4),false));
    std::puts("PASS prepared module store: exact metadata, duplicate/collision refusal, entry/byte bounds, pack offsets/checksum layout, transactional invalid input rejection");
}
