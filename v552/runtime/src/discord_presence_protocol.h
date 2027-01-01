#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nx::discord_presence {
inline constexpr char default_client_id[] = "1581938934848421910"; // Public project application ID.
inline constexpr uint32_t max_payload = 65536;
inline bool valid_client_id(std::string_view value) {
    if (value.size()<17 || value.size()>20 || value.front()=='0') return false;
    uint64_t n=0;
    for(char c:value) {
        if(c<'0'||c>'9'||n>(UINT64_MAX-uint64_t(c-'0'))/10) return false;
        n=n*10+uint64_t(c-'0');
    }
    return n!=0;
}
inline std::vector<uint8_t> frame(uint32_t op,std::string_view data) {
    if(data.size()>max_payload)return {};
    std::vector<uint8_t> bytes(8+data.size());
    for(unsigned i=0;i<4;++i) {
        bytes[i]=uint8_t(op>>(8*i));
        bytes[i+4]=uint8_t(uint32_t(data.size())>>(8*i));
    }
    std::copy(data.begin(),data.end(),bytes.begin()+8);
    return bytes;
}
inline uint32_t word(const uint8_t* p) {
    return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;
}
// Read only a top-level JSON string field. Nested user data cannot spoof READY.
// Malformed input is rejected. Unicode escapes in unrelated strings are skipped.
inline std::string field(std::string_view s,std::string_view wanted) {
    size_t at=0;
    auto ws=[&]{while(at<s.size()&&(s[at]==' '||s[at]=='\n'||s[at]=='\r'||s[at]=='\t'))++at;};
    auto text=[&](std::string& out) {
        if(at>=s.size()||s[at++]!='"')return false;
        while(at<s.size()){
            char c=s[at++];
            if(c=='"')return true;
            if(uint8_t(c)<32)return false;
            if(c=='\\') {
                if(at==s.size())return false;
                c=s[at++];
                if(c=='u'){
                    for(int n=0;n<4;++n){
                        if(at==s.size())return false;
                        char h=s[at++];
                        if(!((h>='0'&&h<='9')||(h>='a'&&h<='f')||(h>='A'&&h<='F')))return false;
                    }
                    out+='?';continue;
                }
                if(std::string_view("\"\\/bfnrt").find(c)==std::string_view::npos)return false;
                out+='?';
            } else out+=c;
        }
        return false;
    };
    ws();if(at==s.size()||s[at++]!='{')return {};
    std::string found;
    while(true){
        ws();if(at==s.size())return {};
        if(s[at]=='}'){++at;ws();return at==s.size()?found:std::string{};}
        std::string key,value;
        if(!text(key))return {};
        ws();if(at==s.size()||s[at++]!=':')return {};
        ws();if(at==s.size())return {};
        if(s[at]=='"'){
            if(!text(value))return {};
            if(key==wanted)found=value;
        }else{
            // Skip balanced nested objects/arrays and JSON primitives.
            unsigned depth=0;
            while(at<s.size()){
                char c=s[at];
                if(c=='"'){std::string ignored;if(!text(ignored))return {};continue;}
                if((c==','||c=='}')&&!depth)break;
                if(c=='{'||c=='[')++depth;
                if(c=='}'||c==']'){if(!depth)return {};--depth;}
                ++at;
            }
            if(depth)return {};
        }
        ws();if(at==s.size())return {};
        if(s[at]==','){++at;continue;}
        if(s[at]!='}')return {};
    }
}
inline std::string activity(uint32_t pid,uint64_t since,uint64_t nonce,bool running,bool clear=false) {
    return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":"+std::to_string(pid)+",\"activity\":"+
        (clear?std::string("null"):std::string("{\"type\":0,\"details\":\"Playing Splatoon 2\",\"state\":\"")+
        (running?"Game running":"Starting game")+"\",\"timestamps\":{\"start\":"+std::to_string(since)+"}}")+
        "},\"nonce\":\""+std::to_string(nonce)+"\"}";
}
}
