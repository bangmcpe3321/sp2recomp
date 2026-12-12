#include "temporal_input_inventory.h"
#include <cassert>
#include <string>
#include <algorithm>
int main(){
    using namespace nx::nvn;
    assert(!temporal_audit_path());
    assert(!temporal_audit_sample_frame(0));assert(temporal_audit_sample_frame(4));
    assert(!temporal_audit_sample_frame(120));assert(temporal_audit_sample_frame(124));
    for(uint64_t frame=0;frame<10000;++frame)if(temporal_audit_sample_frame(frame))assert(frame%8!=0);
    assert(temporal_shader_hash("0123456789abcdef")==0x0123456789abcdefull);
    assert(!temporal_shader_hash("not a shader"));assert(!temporal_shader_hash("ABCDEF0123456789"));
    TemporalInputInventory audit;TemporalInputKey key{};audit.observe(key,0,0);assert(audit.size()==0);
    key.texture=1;key.role=1;key.hint=1;key.width=1280;key.height=720;
    audit.observe(key,10,11);audit.observe(key,20,21);assert(audit.size()==1);
    // The same image seen through many passes must update one row, not evict
    // the whole inventory each frame. The newest native metadata must win.
    for(uint64_t i=0;i<10000;++i){auto use=key;use.fs=i;use.vs=i+1;use.color=i+2;use.slot=uint32_t(i);use.viewport_w=uint32_t(i);use.native=1;use.native_w=1280;use.native_h=720;audit.observe(use,20,21);}
    assert(audit.size()==1&&audit.evicted()==0);
    FILE* file=std::tmpfile();assert(file&&audit.write(file));std::rewind(file);
    char row[1024];assert(std::fgets(row,sizeof row,file));assert(std::string(row).find("motion_verified")!=std::string::npos);
    const auto columns=std::count(row,row+std::strlen(row),',');assert(columns==27);
    assert(std::fgets(row,sizeof row,file));assert(std::string(row).find("10,20,11,21,10002,depth_attachment")!=std::string::npos);
    assert(std::string(row).find(",1,1280,720,depth_encoding_unverified,0")!=std::string::npos);
    assert(std::count(row,row+std::strlen(row),',')==columns);
    assert(std::string(row).find("depth_encoding_unverified,0")!=std::string::npos);std::fclose(file);
    for(size_t i=2;i<=audit.limit+99;++i){key.texture=i;key.role=0;key.hint=2;audit.observe(key,i,i);}
    assert(audit.size()==audit.limit&&audit.evicted()==99);
    file=std::tmpfile();assert(file&&audit.write(file));assert(std::ftell(file)<(1<<20));std::rewind(file);
    size_t lines=0;while(std::fgets(row,sizeof row,file)){++lines;if(lines>1)assert(std::string(row).find(",0\n")!=std::string::npos);}
    assert(lines==audit.limit+1);std::fclose(file);
}
