"""Test extracted production support-cache code without Vulkan or gameplay."""
from pathlib import Path
import argparse
import os
import re
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
source = (root / "runtime/src/nvn/nvn_sets.cpp").read_text(encoding="utf-8")
shader_header = (root / "runtime/src/nvn/nvn_shaders.h").read_text(encoding="utf-8")
shader_source = (root / "runtime/src/nvn/nvn_shaders.cpp").read_text(encoding="utf-8")
state_header = (root / "runtime/src/nvn/nvn_draw_state.h").read_text(encoding="utf-8")


def declaration(text, anchor):
    """Retain the actual balanced definition; reject missing/ambiguous anchors."""
    assert text.count(anchor) == 1, anchor
    start = text.index(anchor)
    opening = text.index("{", start)
    depth = 1
    end = opening + 1
    while depth:
        assert end < len(text), anchor
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    if text[end:end + 1] == ";":
        end += 1
    return text[start:end]


cache = source[source.index("struct SupportBlock {"):
               source.index("const uint8_t* constants_block(")]
assert "kSupportBlocks" in cache, "Production support-only capacity change is not installed"
assert "g_support_last" in cache, "Production support last-hit change is not installed"
capacity = int(re.search(r"\bkSupportBlocks\s*=\s*(\d+)\s*;", cache).group(1))
assert capacity > 32, "Production support capacity must exceed the observed old limit"
constants_function = declaration(source, "const uint8_t* constants_block(")
assert re.search(r"\bg_constants_used\s*==\s*kBlocks\b", constants_function), \
    "Driver constants must retain their independent 32-block fallback"
code = r'''
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>
#include <vector>
unsigned checks=0;
#define CHECK(x) do { ++checks; if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);} } while(false)
bool diagnostic_tracking=true;
bool descriptor_input_validation_on(){return diagnostic_tracking;}
''' + declaration(shader_header, "struct SupportBuffer {") + "\n" + \
    declaration(state_header, "struct Range {") + "\n" + \
    re.search(r"void support_buffer_set_viewport\([^;]+;", shader_header).group(0) + "\n" + \
    declaration(shader_source, "SupportBuffer support_buffer_defaults()") + "\n" + \
    declaration(shader_source, "void support_buffer_set_viewport(") + "\n" + cache + r'''
// These submit hooks are unrelated to host support-block ownership. The actual
// production reset body below must reset the real cache declarations above.
void handles_reset(){}
void immutable_upload_hints_reset(){}
struct UnusedUniformHint{uint64_t epoch=0;};
UnusedUniformHint g_uniform_upload_hints[6][18];
uint64_t g_set_generation=0,g_set_used=0;
std::vector<int> g_set_arena;
struct UnusedMemo {void invalidate(){}};
UnusedMemo& descriptor_input_memo(){static UnusedMemo memo;return memo;}
struct UnusedPrepared {void invalidate(){}} g_prepared_buffers;
''' + declaration(source, "void sets_begin_submit()") + r'''

SupportBuffer direct(float w,float h){
    auto sb=support_buffer_defaults();support_buffer_set_viewport(sb,w,h,false);return sb;
}
bool same(const SupportBuffer& a,const SupportBuffer& b){return std::memcmp(&a,&b,sizeof a)==0;}

void bit_keys(){
    sets_begin_submit();
    const std::array<std::array<float,2>,8> keys{{
        {{0.0f,0.0f}},{{-0.0f,0.0f}},{{0.0f,-0.0f}},{{-0.0f,-0.0f}},
        {{1.0f,-2.0f}},{{std::nextafter(1.0f,2.0f),-2.0f}},
        {{std::bit_cast<float>(0x7fc00001u),1.0f}},
        {{std::bit_cast<float>(0x7fc00002u),1.0f}}
    }};
    std::vector<const SupportBuffer*> pointers;
    for(const auto& key:keys){
        const auto* block=support_block(key[0],key[1]);CHECK(block);
        CHECK(same(*block,direct(key[0],key[1])));
        for(const auto* previous:pointers)CHECK(previous!=block);
        pointers.push_back(block);
        // Exercise the exact-bit fast path, including negative zero/NaN keys.
        CHECK(support_block(key[0],key[1])==block);
    }
    CHECK(g_support_used==keys.size());
    for(size_t i=keys.size();i-->0;){
        CHECK(support_block(keys[i][0],keys[i][1])==pointers[i]);
        CHECK(same(*pointers[i],direct(keys[i][0],keys[i][1])));
    }
}

void capacity_growth_and_reset(){
    sets_begin_submit();
    CHECK(kBlocks==32 && kSupportBlocks==EXPECTED_CAPACITY);
    CHECK(g_support_used==0 && g_constants_used==0 && g_support_last==kSupportBlocks);
    CHECK(g_constants_last[0]==kBlocks && g_constants_last[1]==kBlocks);
    std::vector<const SupportBuffer*> pointers;
    std::vector<SupportBuffer> expected;
    for(size_t i=0;i<kSupportBlocks;++i){
        const float w=float(100+i),h=float(1000+i);
        const auto* block=support_block(w,h);CHECK(block);
        CHECK(same(*block,direct(w,h)));
        pointers.push_back(block);expected.push_back(*block);
        CHECK(g_support_used==i+1 && g_support.size()>=g_support_used);
        CHECK(support_block(w,h)==block);
        // Growing vector<unique_ptr<...>> must leave every borrowed payload live.
        for(size_t j=0;j<=i;++j)CHECK(same(*pointers[j],expected[j]));
    }
    CHECK(pointers[32]!=nullptr); // The observed 33rd distinct viewport now fits.
    const auto retained=g_support.size();
    CHECK(retained==kSupportBlocks);
    const auto requests=g_support_requests, fallbacks=g_support_fallbacks;
    CHECK(support_block(98765.0f,54321.0f)==nullptr);
    CHECK(support_block(98765.0f,54321.0f)==nullptr);
    CHECK(g_support_requests==requests+2 && g_support_fallbacks==fallbacks+2);
    CHECK(g_support_used==kSupportBlocks && g_support.size()==retained);
    // Building the original fresh fallback is byte-equivalent and cannot modify
    // any retained block. This stays outside the full cache by design.
    const auto fallback_payload=direct(98765.0f,54321.0f);
    CHECK(same(fallback_payload,direct(98765.0f,54321.0f)));
    // Saturation forbids new keys, while cached keys still work in any order.
    for(size_t i=kSupportBlocks;i-->0;){
        CHECK(support_block(float(100+i),float(1000+i))==pointers[i]);
        CHECK(same(*pointers[i],expected[i]));
        CHECK(support_block(float(100+i),float(1000+i))==pointers[i]);
    }
    CHECK(g_support_high_water==kSupportBlocks);
    const auto hot_hits=g_support_hot_hits;
    CHECK(support_block(100.0f,1000.0f)==pointers[0]);
    CHECK(g_support_hot_hits==hot_hits+1);
    diagnostic_tracking=false;
    const auto off_requests=g_support_requests,off_fallbacks=g_support_fallbacks,off_hot_hits=g_support_hot_hits;
    CHECK(support_block(100.0f,1000.0f)==pointers[0]);
    CHECK(support_block(98765.0f,54321.0f)==nullptr);
    CHECK(g_support_requests==off_requests && g_support_fallbacks==off_fallbacks && g_support_hot_hits==off_hot_hits);
    diagnostic_tracking=true;
    const auto old_copy=*pointers[0];
    const auto old_expected=direct(100.0f,1000.0f);
    CHECK(same(old_copy,old_expected));
    sets_begin_submit();
    CHECK(g_support_used==0 && g_support_last==kSupportBlocks);
    CHECK(g_constants_used==0 && g_constants_last[0]==32 && g_constants_last[1]==32);
    CHECK(g_support.size()==retained); // Reuse bounded allocations next submit.
    const auto* new_block=support_block(17.0f,-29.0f);CHECK(new_block);
    CHECK(same(*new_block,direct(17.0f,-29.0f)));
    CHECK(g_support_used==1 && g_support_last<g_support_used);
    // Prior uploads own copies; old borrowed pointers are not used after reset.
    CHECK(same(old_copy,old_expected));
    CHECK(support_block(17.0f,-29.0f)==new_block);
    const size_t backing=g_support.size()*sizeof(SupportBlock)
                         +g_support.capacity()*sizeof(std::unique_ptr<SupportBlock>);
    CHECK(sizeof(SupportBuffer)==1392);
    CHECK(backing<kSupportBlocks*(sizeof(SupportBlock)+2*sizeof(std::unique_ptr<SupportBlock>)));
    CHECK(backing<400*1024); // Fixed support metadata stays below 0.4 MiB.
    CHECK(g_support.size()<=EXPECTED_CAPACITY);
    std::printf("support backing %zu bytes (%zu blocks)\n",backing,g_support.size());
}

int main(int argc,char** argv){
    if(argc==2 && std::string_view(argv[1])=="legacy"){
        CHECK(kSupportBlocks==32 && kBlocks==32);
        for(size_t i=0;i<32;++i)CHECK(support_block(float(i+1),720.0f));
        CHECK(support_block(33.0f,720.0f)==nullptr);
        CHECK(g_support_used==32);
        CHECK(support_block(1.0f,720.0f)!=nullptr);
        std::printf("PASS observed old-cap fallback (%u checks)\n",checks);return 0;
    }
    bit_keys();capacity_growth_and_reset();
    std::printf("PASS actual support block cache (%u checks)\n",checks);
}
'''
code = code.replace("EXPECTED_CAPACITY", str(capacity))
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument("--emit",type=Path,help="Emit the actual-source fixture for a separate platform compiler")
options=parser.parse_args()
if options.emit:
    options.emit.write_text(code,encoding="utf-8")
    print("Emitted actual support-cache fixture: "+str(options.emit))
    raise SystemExit(0)

compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
assert compiler, "A C++20 compiler is required"
with tempfile.TemporaryDirectory(prefix="sp2-support-block-cache-") as temporary:
    work = Path(temporary)
    for name, fixture, args in [("current", code, []), ("old-cap", None, ["legacy"])]:
        if fixture is None:
            fixture, count = re.subn(r"(\bkSupportBlocks\s*=\s*)\d+\b", r"\g<1>32", code, count=1)
            assert count == 1, "Cannot isolate the old support capacity"
        cpp = work / f"{name}.cpp"
        exe = work / name
        cpp.write_text(fixture)
        subprocess.run([compiler, "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(cpp),
                        "-o", str(exe)], check=True)
        subprocess.run([str(exe), *args], check=True)
print("PASS production source extraction; no Vulkan device or game launched")
