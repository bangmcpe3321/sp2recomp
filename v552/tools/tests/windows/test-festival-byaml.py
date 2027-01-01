"""Execute current game BYAML readers against the unchanged US Chaos vs Order file.

No parser replacement, guest boot, save writes or event activation.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import struct
import tempfile

ROOT = Path(__file__).resolve().parents[4]
COMPILER = '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++'
READERS = ['019E3E88', '019E3F14', '019E3F24', '019E44DC', '019E4714',
           '019E45AC', '019E4320', '019E4000', '019E3F44', '019E4A54', '019E3E80']
BODY_DIGEST = 'c7ea98e6feda4e696cb683430fc12410e5569f7fb399b917a45716094caeb7ec'
SETTINGS = {
    '0032860C': ('code_055.cpp', 'b2fb244f4814b4314dc159aa8b37c6ca5da0bcc52f9e5fe625f5c9728294b68d'),
    '00326C58': ('code_055.cpp', 'cc56fe11aa4c282bb778b5b68f0cc36c85d9cc6e33ba24962e28ca025bf3401b'),
    '00333C9C': ('code_056.cpp', '26623c919cba0289e1a60239a48e68d22c56a70d6eb9c2445ec11ed9c7daa005'),
}
EVENT_DIGEST = 'cefa7d4b1ac1f141704e2536f14622881dd008cf21ceba85c5097995eef2a7ec'
IMAGE_DIGEST = '69ee4ec44cc92698ffa5c3dc2a6e84aa7d62b59b5f298f050708afa82f0d8212'
DATE_DIGEST = '53be01c268861b7b227665094d65b8469cc75b09fc47eded5246556423c1ba13'
DATE_FILES = {
    'code_000.cpp': ['00003054'], 'code_003.cpp': ['000251A8'],
    'code_055.cpp': ['00328808'],
    'code_479.cpp': ['017237A0', '017237B8', '01723AD0', '01724C80', '01724C84'],
    'code_481.cpp': ['0173A39C', '0173A448', '0173A450', '0173A458', '0173A460',
                     '0173A468', '0173A470', '0173A4B8', '0173A4D4', '0173A548',
                     '0173A868', '0173AD68', '0173ADB0', '0173AE70', '0173B5E4'],
}
PARSER_FILES = {
    '00324E88': ('code_055.cpp', 'f0c658fbdcb61bb2e375d77da2408407d5838ecbf7d2671e2afcb62c92be7964'),
    '00326ADC': ('code_055.cpp', 'b18a87107365c77bc41f1a11248f45e26b75b38fa79311912385e4bd82098e50'),
    '00328914': ('code_055.cpp', '7f905cdc3f311f8de81e3eb71c4e43ad2a61371ad7dba666de485dcb82890bee'),
}
FLOAT_DIGEST = 'a3da544277b0e0d3645fc4d0de089082cc3269c3290cc32a9665c981e577d49a'
NEWS_FILES = {
    '00002C3C': ('code_000.cpp', '29e880fd3fb1b23ce3958a864242b4dff7b1588bfa943a29134edcb8311d7604'),
    '0016E0EC': ('code_029.cpp', '4da75580025c6a99aa90cbe4da3f838df03ab360d46c57340b476ea8326cc932'),
    '0016E0FC': ('code_029.cpp', 'd67eacab54a9500d4ab572166a7fbcc380aca26eafe7ab9eed62620059d74ddf'),
    '0016E178': ('code_029.cpp', 'b18e0bb58120346203d5a6260ebdd04ead55f85b15546e1fa86f04e6c135c773'),
    '0016E228': ('code_029.cpp', '07102dfc6d51a51fec02cb358035a2fa010a4ef317148eb32fb5d99318718975'),
    '0016E8C8': ('code_029.cpp', '38a59615b78037180cd100050bbd8e52849d5ee0786a2a72b55aa33cd53009b9'),
    '0016EB2C': ('code_029.cpp', '1985da444a15ad525a7ad4e0734351fa4a79a9946a4d8897504da98649d5aea6'),
    '0016EBB0': ('code_029.cpp', '079481e26e514be7810e2a4f2a78966100007345821465a57efec75b2a1065f6'),
    '0016EC44': ('code_029.cpp', '086591baaa5d4a580cd698eb6d1222147f61b8ba7df29bb9de628c0f18229f94'),
    '0016EF3C': ('code_029.cpp', 'fe9e80646f35c9a671b6f7e53369110d22bf2ea22b3e1b34290b05a87233dc8a'),
    '0016F094': ('code_029.cpp', '1d273d5139839ceb8ce8ea789bc10fae30d0722dd19afdd0c6f45a2b7fe87da0'),
    '01706898': ('code_476.cpp', '36dbf5dd22c2c4df90a8e9551949bdb3b98b18e74b82f80a211025415b32ac1e'),
}
NEWS_TESTS = r'''
// Opaque command factory and bounded heap are explicit boundaries. No dialogue
// command semantics, real allocator/destructor or UI initialization is claimed.
static constexpr uint64_t factory_target=0x2ef0000, heap_target=0x2ef0010;
static uint64_t heap_address;
static unsigned heap_calls, allocated_lists, factory_calls, fail_factory;
static std::vector<std::array<unsigned char,64>> arena;
static std::vector<Reader> expected_commands;
static std::vector<uint64_t> commands;
static const char* news_language="USen";
static uint64_t allocate_opaque() {
    assert(arena.size()<arena.capacity());
    arena.emplace_back(); return reinterpret_cast<uint64_t>(arena.back().data());
}
void main_017064B4(nx::CPU& c) {
    assert(c.x[0]==24 && c.x[1]==heap_address && c.x[2]==8);
    ++allocated_lists; c.x[0]=allocate_opaque();
}
void main_01721474(nx::CPU& c) { c.x[0]=0; }
void main_000AB05C(nx::CPU& c) { assert(c.x[0]==0); c.x[0]=key(news_language); }
static void news_virtual(nx::CPU& c,uint64_t target) {
    if (target==heap_target) {
        assert(c.x[0]==heap_address); ++heap_calls; return;
    }
    assert(target==factory_target && c.x[1]==heap_address);
    assert(factory_calls<expected_commands.size());
    const auto expected=expected_commands[factory_calls++];
    assert(nx::ld<uint64_t>(c.x[0])==expected[0] && nx::ld<uint64_t>(c.x[0]+8)==expected[1]);
    if (factory_calls==fail_factory) { c.x[0]=0; return; }
    c.x[0]=allocate_opaque(); commands.push_back(c.x[0]);
}
static void news_contract(Reader& root) {
    auto news=child(root,"News");
    const char* types[]={"Announce","Start","ResultA","ResultB"};
    const unsigned counts[]={44,2,34,28};
    for (unsigned i=0;i<4;++i) {
        Reader item{}; uint64_t ok=0;
        run(main_019E4320,address(news),address(item),i,&ok); assert(ok==1);
        auto entries=child(item,"USen"); assert(get(main_019E4000,entries)==counts[i]);
        for (unsigned j=0;j<counts[i];++j) {
            Reader command{}; run(main_019E4320,address(entries),address(command),j,&ok); assert(ok==1);
            uint64_t text=0;
            run(main_019E45AC,address(command),reinterpret_cast<uint64_t>(&text),key("Command"),&ok);
            assert(ok==1 && std::strcmp(reinterpret_cast<const char*>(text),"Speak")==0);
            expected_commands.push_back(command);
        }
    }
    assert(expected_commands.size()==108);
    arena.reserve(128); // ponytail: bounded fixture only; real guest heap is not emulated.
    std::array<unsigned char,0x6840+32> owner{};
    std::fill(owner.end()-32,owner.end(),0xa5);
    const auto base=reinterpret_cast<uint64_t>(owner.data());
    std::array<std::array<unsigned char,0x60>,4> names{};
    std::array<uint64_t,4> name_entries{},lists{};
    std::array<uint64_t,12> heap_vtable{};
    std::array<uint64_t,1> heap{reinterpret_cast<uint64_t>(heap_vtable.data())};
    heap_vtable[11]=NXB+heap_target; heap_address=reinterpret_cast<uint64_t>(heap.data());
    std::array<uint64_t,2> descriptor{};
    nx::st<uint32_t>(NXB+0x2d69378,0);
    run(main_0016E8C8,reinterpret_cast<uint64_t>(descriptor.data()),key("Speak"),NXB+factory_target);
    assert(nx::ld<uint32_t>(NXB+0x2d69378)==1);
    assert(nx::ld<uint64_t>(NXB+0x2d69380)==reinterpret_cast<uint64_t>(descriptor.data()));
    auto configure=[&] {
        owner.fill(0); std::fill(owner.end()-32,owner.end(),0xa5);
        names={}; name_entries={}; lists={}; arena.clear(); commands.clear();
        heap_calls=allocated_lists=factory_calls=0;
        for (unsigned i=0;i<4;++i)
            nx::st<uint64_t>(reinterpret_cast<uint64_t>(names[i].data()),i<3?reinterpret_cast<uint64_t>(names[i+1].data()):0);
        nx::st<uint32_t>(base+12,4); nx::st<uint64_t>(base+16,reinterpret_cast<uint64_t>(name_entries.data()));
        nx::st<uint64_t>(base+24,reinterpret_cast<uint64_t>(names[0].data()));
        nx::st<uint32_t>(base+0x602c,4); nx::st<uint64_t>(base+0x6030,reinterpret_cast<uint64_t>(lists.data()));
        nx::st<uint64_t>(base+0x6838,heap_address);
    };
    // Missing language checks the original "Commands" fallback, which this
    // archive does not contain. Also reject unknown commands and failed factories.
    for (unsigned scenario=0;scenario<4;++scenario) {
        configure(); news_language=scenario==1?"missing-language":"USen";
        descriptor[0]=key(scenario==2?"unknown-command":"Speak");
        fail_factory=scenario==3?1:0;
        uint64_t ok=9; run(main_0016EBB0,base,address(news),0,&ok);
        const bool success=scenario==0;
        assert(std::strcmp(reinterpret_cast<const char*>(NXB+0x2420e60),"Commands")==0);
        assert(ok==success && heap_calls==1);
        assert(factory_calls==(success?108:scenario==3?1:0));
        assert(allocated_lists==(success?4:scenario==1?0:1));
        assert(nx::ld<uint32_t>(base)==(success?4:0));
        assert(nx::ld<uint32_t>(base+8)==(success?4:0));
        assert(nx::ld<uint32_t>(base+0x6028)==(success?4:0));
        if (success) {
            unsigned first=0;
            for (unsigned i=0;i<4;++i) {
                assert(name_entries[i]==reinterpret_cast<uint64_t>(names[i].data()));
                assert(std::strcmp(reinterpret_cast<const char*>(names[i].data()+0x14),types[i])==0);
                assert(nx::ld<uint32_t>(lists[i]+16)==counts[i]);
                auto previous=lists[i], current=nx::ld<uint64_t>(lists[i]);
                for (unsigned j=counts[i];j>0;--j) {
                    assert(current==commands[first+j-1]+8 && nx::ld<uint64_t>(current+8)==previous);
                    previous=current; current=nx::ld<uint64_t>(current);
                }
                assert(current==lists[i] && nx::ld<uint64_t>(lists[i]+8)==previous);
                std::array<uint64_t,2> name{NXB+0x29e73d8,key(types[i])};
                run(main_0016EF3C,base,reinterpret_cast<uint64_t>(name.data()),0,&ok); assert(ok==lists[i]);
                first+=counts[i];
            }
            std::array<uint64_t,2> missing{NXB+0x29e73d8,key("missing-type")};
            run(main_0016EF3C,base,reinterpret_cast<uint64_t>(missing.data()),0,&ok); assert(ok==0);
            // Actual reset returns all four name nodes to the free list.
            run(main_0016EB2C,base); assert(heap_calls==2);
            assert(nx::ld<uint32_t>(base)==0 && nx::ld<uint32_t>(base+8)==0 && nx::ld<uint32_t>(base+0x6028)==0);
            uint64_t head=nx::ld<uint64_t>(base+24);
            for (unsigned j=4;j>0;--j) {
                assert(head==reinterpret_cast<uint64_t>(names[j-1].data())); head=nx::ld<uint64_t>(head);
            }
            assert(head==0);
            const auto after=owner; run(main_0016EB2C,base); assert(owner==after && heap_calls==3);
        }
        assert(std::all_of(owner.end()-32,owner.end(),[](unsigned char v){return v==0xa5;}));
    }
    configure(); Reader empty{}; uint64_t ok=9;
    run(main_0016EBB0,base,address(empty),0,&ok);
    assert(ok==0 && factory_calls==0 && allocated_lists==0 && heap_calls==1);
    std::puts("PASS unchanged news list/registry/parser/lookup/reset: 108 ordered Speak commands, missing-locale/unknown-command/factory failures; opaque factory/heap, not dialogue execution");
}
'''
PARSER_BOUNDARIES = r'''
// Explicit boundaries: this proves parser control flow, not news, localization,
// allocation, random-number generation or resource/session initialization.
static uint64_t news_address, news_reader[2];
static bool news_ok, stage_exists;
static uint32_t random_value;
static unsigned news_resets, news_reads, random_calls, text_copies;
void main_0007E368(nx::CPU& c) { assert(c.x[1]==9999); c.x[0]=stage_exists?1:0; }
void main_000E23A0(nx::CPU& c) { c.x[0]=9; } // Explicit synthetic US product mode.
void main_0016EB2C(nx::CPU& c) { assert(c.x[0]==news_address); ++news_resets; }
void main_0016EBB0(nx::CPU& c) {
    assert(c.x[0]==news_address);
    assert(nx::ld<uint64_t>(c.x[1])==news_reader[0] && nx::ld<uint64_t>(c.x[1]+8)==news_reader[1]);
    ++news_reads; c.x[0]=news_ok;
}
void main_0016EF3C(nx::CPU& c) { assert(c.x[0]==news_address); c.x[0]=0; }
void main_017064B4(nx::CPU&) { assert(false); }
void main_01706880(nx::CPU&) { assert(false); }
void main_017213C0(nx::CPU&) { assert(false); }
void main_01721474(nx::CPU& c) { c.x[0]=0; }
void main_000AB05C(nx::CPU& c) {
    assert(c.x[0]==0); c.x[0]=reinterpret_cast<uint64_t>("USen");
}
void main_01727FF4(nx::CPU& c) {
    assert(uint32_t(c.x[3])==UINT32_MAX);
    const auto* text=reinterpret_cast<const char*>(c.x[2]);
    const auto length=std::strlen(text); assert(length<c.x[1]);
    auto* out=reinterpret_cast<char16_t*>(c.x[0]);
    for (size_t i=0;i<=length;++i) { assert(uint8_t(text[i])<128); out[i]=text[i]; }
    ++text_copies; c.x[0]=length;
}
void main_00327518(nx::CPU& c) {
    static const char* names[]={"Invalid","SquidOctopus","KAB","OME","KVW","HAR","SAI","SEL"};
    assert(c.x[0]<8); c.x[0]=reinterpret_cast<uint64_t>(names[c.x[0]]);
}
void main_01737940(nx::CPU& c) { assert(c.x[0]); }
void main_003289B0(nx::CPU& c) { assert(c.x[0] && c.x[1]==4058); }
void main_01737A2C(nx::CPU& c) { ++random_calls; c.x[0]=random_value; }
'''
PARSER_TESTS = r'''
static void parser_contract(std::vector<unsigned char>& bytes, Reader& root) {
    auto news=child(root,"News");
    news_reader[0]=news[0]; news_reader[1]=news[1];
    std::array<unsigned char,64> news_object{}, manager{};
    uint64_t manager_pointer=reinterpret_cast<uint64_t>(manager.data());
    nx::st<uint64_t>(NXB+0x2cfd4c0,reinterpret_cast<uint64_t>(&manager_pointer));
    news_address=reinterpret_cast<uint64_t>(news_object.data());
    // The archive stores alpha as integer 1; the float-only reader preserves the caller's alpha.
    const float colors[3][4]={{.41f,.36f,.23f,.75f},{.5f,.5f,.6f,.75f},{.6f,.06f,.17f,.75f}};
    const char16_t* texts[4]={u"CHAOS",u"Chaos",u"ORDER",u"Order"};
    for (const bool allow_news:{false,true}) for (const bool allow_stage:{false,true})
    for (const uint32_t sample:{0u,0x80000000u,UINT32_MAX}) {
        // Synthetic, bounded team string buffers; no claim about live object ownership.
        std::array<unsigned char,0x2df0+32> owner{};
        std::fill(owner.end()-32,owner.end(),0xa5);
        std::array<std::array<char16_t,64>,4> buffers{};
        const auto base=reinterpret_cast<uint64_t>(owner.data());
        for (unsigned team=0;team<3;++team) nx::st<float>(base+0x260+team*0x100+12,.75f);
        for (unsigned i=0;i<4;++i) {
            const auto field=base+0x260+(i/2)*0x100+(i%2?0xa8:0x10);
            nx::st<uint64_t>(field,NXB+0x29e73d8);
            nx::st<uint64_t>(field+8,reinterpret_cast<uint64_t>(buffers[i].data()));
            nx::st<uint32_t>(field+16,buffers[i].size());
        }
        nx::st<uint64_t>(base+0x2d90,news_address);
        news_ok=allow_news; stage_exists=allow_stage; random_value=sample;
        news_resets=news_reads=random_calls=text_copies=0;
        uint64_t ok=9;
        run(main_00324E88,base,reinterpret_cast<uint64_t>(bytes.data()),0,&ok);
        assert(ok==allow_news && news_resets==1 && news_reads==1 && text_copies==4);
        assert(nx::ld<int32_t>(base+0x230)==20 && nx::ld<int32_t>(base+0x234)==4058);
        assert(nx::ld<int32_t>(base+0x258)==(allow_stage?9999:-1));
        // Enum string table includes Invalid at index zero; SAI maps to value five.
        assert(nx::ld<int32_t>(base+0x25c)==0 && nx::ld<int32_t>(base+0x2de0)==5);
        const uint64_t times[]={1561536000,1563451200,1563710400,1563717600};
        for (unsigned i=0;i<4;++i) {
            assert(nx::ld<uint64_t>(base+0x238+i*8)==times[i]);
            const auto delay=(uint64_t(sample)*300)>>32;
            const auto expected=allow_news?times[i]-(i==1?delay:0):0;
            assert(nx::ld<uint64_t>(base+0x2d68+i*8)==expected);
        }
        assert(random_calls==unsigned(allow_news));
        assert(nx::ld<uint64_t>(base+0x2d88)==(allow_news?(uint64_t(sample)*300)>>32:0));
        assert(nx::ld<uint32_t>(base+0x570)==300);
        // Metadata success does not set the separate resource/phase validity flags.
        assert(nx::ld<uint32_t>(base+0x2d60)==0 && owner[0x2d64]==0);
        for (unsigned team=0;team<3;++team) for (unsigned i=0;i<4;++i) {
            assert(nx::ld<float>(base+0x260+team*0x100+i*4)==colors[team][i]);
        }
        for (unsigned i=0;i<4;++i) {
            const auto length=std::char_traits<char16_t>::length(texts[i]);
            assert(std::equal(buffers[i].begin(),buffers[i].begin()+length+1,texts[i]));
            assert(std::all_of(buffers[i].begin()+length+1,buffers[i].end(),[](char16_t v){return v==0;}));
        }
        assert(std::all_of(owner.end()-32,owner.end(),[](unsigned char v){return v==0xa5;}));
    }
    for (const bool null_input:{false,true}) {
        std::array<unsigned char,16> bad{};
        std::array<unsigned char,0x2df0> owner{};
        const auto expected=owner;
        news_resets=news_reads=random_calls=text_copies=0;
        uint64_t ok=9;
        run(main_00324E88,reinterpret_cast<uint64_t>(owner.data()),null_input?0:reinterpret_cast<uint64_t>(bad.data()),0,&ok);
        assert(ok==0 && owner==expected && news_resets==0 && news_reads==0 && random_calls==0 && text_copies==0);
    }
    std::puts("PASS unchanged festival metadata parser: 12 control-flow cases, real dates/colors/settings, explicit news/language/random boundaries; not activation");
}
'''
DATES = r'''
void main_01B06B90(nx::CPU& c) {
    c.x[0]=reinterpret_cast<uint64_t>(std::memcpy(reinterpret_cast<void*>(c.x[0]),reinterpret_cast<const void*>(c.x[1]),c.x[2]));
}
void main_01B07620(nx::CPU& c) { c.x[0]=uint32_t(std::tolower(int32_t(c.x[0]))); }
namespace nx {
void call(CPU& c,uint64_t target) {
    assert(target>=NXB);
    switch (target-NXB) {
    case 0x3054: main_00003054(c); return;
    case 0x17237a0: main_017237A0(c); return;
    case 0x1723ad0: main_01723AD0(c); return;
    case 0x17237b8: main_017237B8(c); return;
    case 0x251a8: main_000251A8(c); return;
    default: std::fprintf(stderr,"Unexpected date virtual call: %llx\n",target-NXB); assert(false);
    }
}
}
static void dates(Reader& time) {
    const char* names[]={"Announce","Start","End","Result","missing-key"};
    const uint64_t epochs[]={1561536000,1563451200,1563710400,1563717600};
    for (unsigned i=0;i<5;++i) {
        std::array<uint64_t,2> name{NXB+0x29e73d8,reinterpret_cast<uint64_t>(names[i])};
        uint64_t value=0x123456789abcdef,ok=9;
        run(main_00328808,reinterpret_cast<uint64_t>(&value),address(time),reinterpret_cast<uint64_t>(name.data()),&ok);
        assert(ok==(i<4));
        assert(value==(i<4?epochs[i]:0x123456789abcdef));
    }
    Reader empty{};
    std::array<uint64_t,2> name{NXB+0x29e73d8,reinterpret_cast<uint64_t>("Start")};
    uint64_t value=123,ok=9;
    run(main_00328808,reinterpret_cast<uint64_t>(&value),address(empty),reinterpret_cast<uint64_t>(name.data()),&ok);
    assert(ok==0 && value==123);
    // Independent epoch references include the leap-day boundary and timezone offsets.
    for (const auto& [text,epoch]:std::initializer_list<std::pair<const char*,uint64_t>>{
            {"1970-01-01T00:00:00+00:00",0}, {"2000-02-29T00:00:00+00:00",951782400},
            {"2019-07-18T14:00:00+02:00",1563451200},
            {"2019-07-18T07:00:00-05:00",1563451200}}) {
        std::array<uint64_t,2> input{NXB+0x29e73d8,reinterpret_cast<uint64_t>(text)};
        std::array<uint32_t,7> calendar{};
        std::array<uint64_t,2> zone{};
        run(main_0173AE70,reinterpret_cast<uint64_t>(calendar.data()),reinterpret_cast<uint64_t>(zone.data()),reinterpret_cast<uint64_t>(input.data()),&ok);
        assert(ok==1);
        run(main_0173A868,reinterpret_cast<uint64_t>(&value),reinterpret_cast<uint64_t>(calendar.data()));
        // Calendar conversion is local calendar seconds; the parser returns the zone separately.
        const auto hours=int32_t(zone[0]>>32),minutes=int32_t(zone[1]);
        assert(value-uint64_t(int64_t(hours)*3600+int64_t(minutes)*60)==epoch);
    }
    std::puts("PASS unchanged game ISO parser/calendar/epoch: real event dates, missing/invalid readers, leap day and timezone offsets");
}
'''
FIXTURE = r'''
#include <array>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
static std::array<unsigned char,0x2f00000> image{};
#define NX_BASE reinterpret_cast<uint64_t>(image.data())
#include <nx/cpu.h>
#define NXB NX_BASE
std::vector<unsigned char> read_delivery();
void main_01B074C0(nx::CPU& c) {
    // Verified current main GOT 2cfbaf0 import: strcmp.
    c.x[0]=uint32_t(std::strcmp(reinterpret_cast<const char*>(c.x[0]),reinterpret_cast<const char*>(c.x[1])));
}
FUNCTION_BODIES
using Reader=std::array<uint64_t,2>;
static unsigned calls;
static void run(void (*fn)(nx::CPU&), uint64_t a, uint64_t b=0, uint64_t d=0, uint64_t* result=nullptr) {
    std::array<unsigned char,0x1000> stack{};
    nx::CPU c{}; c.x[0]=a; c.x[1]=b; c.x[2]=d;
    for (unsigned r=19;r<=30;++r) c.x[r]=r;
    c.x[31]=reinterpret_cast<uint64_t>(stack.data())+stack.size(); const auto sp=c.x[31];
    fn(c);
    for (unsigned r=19;r<=30;++r) assert(c.x[r]==r);
    assert(c.x[31]==sp);
    if (result) *result=c.x[0];
    ++calls;
}
static uint64_t address(Reader& r) { return reinterpret_cast<uint64_t>(r.data()); }
static uint64_t key(const char* value) { return reinterpret_cast<uint64_t>(value); }
static uint64_t get(void (*fn)(nx::CPU&), Reader& r) {
    uint64_t result=0; run(fn,address(r),0,0,&result); return result;
}
static void integer(Reader& r,const char* name,int32_t expected) {
    int32_t value=-999; uint64_t ok=0;
    run(main_019E4714,address(r),reinterpret_cast<uint64_t>(&value),key(name),&ok);
    assert(ok==1 && value==expected);
}
static Reader child(Reader& r,const char* name) {
    Reader out{}; uint64_t ok=0;
    run(main_019E44DC,address(r),address(out),key(name),&ok); assert(ok==1); return out;
}
DATE_TESTS
PARSER_TESTS
static void settings(Reader& root) {
    // Current image string literals, independently checked at these offsets.
    const std::pair<unsigned,const char*> keys[]={
        {0x242414d,"Version"},{0x2423f15,"cPnt"},{0x2423f1a,"WeightMatchRequirements"},
        {0x2423f32,"WeightTenMatch"},{0x2423f41,"yellow"},{0x2423f48,"point"},
        {0x241cd13,"count"},{0x2423f4e,"WeightHundredMatch"},{0x2423f61,"StartDelayTimeMax"},
        {0x2423f73,"RequiredBattleTimes"},{0x2423f87,"FesSameTeamMatchWaitTime"},
        {0x2423fa0,"VoteAnimType"},{0x2423fad,"VoteTextType"},{0x2423fba,"WinBonusPoint"},
        {0x2423fc8,"WeightTenMatchRate"},{0x2423fdb,"WinnerCacheMinutes"},
        {0x2423fee,"WinnerMyselfCacheMinutes"},{0x2424007,"DayChangeRetryLimitSec"},
        {0x242401e,"DayChangeRetryWaitAddSec"},{0x2424676,"ShrinkRatio"},
        {0x2424682,"HighRate1"},{0x242468c,"HighRate2"},{0x2424696,"LowRate"}};
    for (const auto& [offset,text]:keys) std::memcpy(image.data()+offset,text,std::strlen(text)+1);
    int32_t version=-1; uint64_t ok=0;
    run(main_0032860C,reinterpret_cast<uint64_t>(&version),address(root),0,&ok);
    assert(ok==1 && version==20);
    std::array<unsigned char,0x5b8> owner; owner.fill(0xa5);
    auto expected=owner;
    const auto e=reinterpret_cast<uint64_t>(expected.data());
    for (const auto& [offset,value]:std::initializer_list<std::pair<unsigned,int32_t>>{
            {0x570,300},{0x574,7},{0x578,27},{0x57c,0},{0x580,0},{0x584,1000},
            {0x58c,10},{0x590,15},{0x594,-1},{0x598,5},{0x59c,-1},
            {0x5a0,1},{0x5a4,0},{0x5a8,-1},{0x5ac,60},{0x5b0,10}})
        nx::st<int32_t>(e+offset,value);
    for (const auto& [offset,value]:std::initializer_list<std::pair<unsigned,float>>{
            {0x560,2000.f},{0x564,2300.f},{0x568,1400.f},{0x56c,.3f},{0x588,.1f}})
        nx::st<float>(e+offset,value);
    run(main_00326C58,reinterpret_cast<uint64_t>(owner.data()),address(root));
    assert(owner==expected);
    // Optional settings absent: preserve caller defaults, not zero/fabricated values.
    Reader empty{};
    run(main_00326C58,reinterpret_cast<uint64_t>(owner.data()),address(empty));
    assert(owner==expected);
}
int main(int argc,char** argv) {
    assert(argc==EXPECTED_ARGC);
    IMAGE_SETUP
    std::ifstream file(argv[1],std::ios::binary); assert(file);
    const std::vector<unsigned char> original((std::istreambuf_iterator<char>(file)),{});
    auto bytes=read_delivery();
    assert(bytes.size()==131044 && bytes==original);
    Reader root{};
    run(main_019E3E88,address(root),reinterpret_cast<uint64_t>(bytes.data()));
    assert(get(main_019E3F14,root)==1 && get(main_019E3F24,root)==1);
    settings(root);
    integer(root,"Version",20); integer(root,"FestivalId",4058); integer(root,"SpecialStage",9999);
    Reader time=child(root,"Time");
    RUN_DATES
    RUN_PARSER
    const char* names[]={"Announce","Start","End","Result"};
    const char* dates[]={"2019-06-26T08:00:00+00:00","2019-07-18T12:00:00+00:00",
                         "2019-07-21T12:00:00+00:00","2019-07-21T14:00:00+00:00"};
    for (unsigned i=0;i<4;++i) {
        uint64_t text=0,ok=0;
        run(main_019E45AC,address(time),reinterpret_cast<uint64_t>(&text),key(names[i]),&ok);
        assert(ok==1 && std::strcmp(reinterpret_cast<const char*>(text),dates[i])==0);
        assert(text>=reinterpret_cast<uint64_t>(bytes.data()) && text<reinterpret_cast<uint64_t>(bytes.data()+bytes.size()));
    }
    Reader teams=child(root,"Teams");
    assert(get(main_019E3F44,teams)==1 && get(main_019E4000,teams)==3);
    for (unsigned i=0;i<3;++i) {
        Reader team{}; uint64_t ok=0;
        run(main_019E4320,address(teams),address(team),i,&ok); assert(ok==1);
        Reader color=child(team,"Color");
        assert(get(main_019E3F44,color)==1 && get(main_019E4000,color)==4);
        if (i<2) {
            Reader name=child(team,"Name"); assert(get(main_019E3F24,name)==1);
            Reader short_name=child(team,"ShortName"); assert(get(main_019E3F24,short_name)==1);
        }
    }
    // Missing and wrong-type queries must not fabricate output values.
    for (const char* name : {"missing-key","Time"}) {
        int32_t value=123; uint64_t ok=1;
        run(main_019E4714,address(root),reinterpret_cast<uint64_t>(&value),key(name),&ok);
        assert(ok==0 && value==123);
    }
    uint64_t text=123,ok=1;
    run(main_019E45AC,address(root),reinterpret_cast<uint64_t>(&text),key("FestivalId"),&ok);
    assert(ok==0 && text==123);
    Reader out{123,456};
    run(main_019E44DC,address(root),address(out),key("missing-key"),&ok);
    assert(ok==0 && out==Reader{});
    run(main_019E4320,address(teams),address(out),3,&ok); assert(ok==0 && out==Reader{});
    Reader invalid{123,456};
    std::array<unsigned char,16> bad{};
    run(main_019E3E88,address(invalid),reinterpret_cast<uint64_t>(bad.data()));
    assert(invalid==Reader{});
    run(main_019E3E88,address(invalid),0); assert(invalid==Reader{});
    assert(bytes==original);
    std::printf("PASS production BCAT delivery + unchanged game BYAML/settings readers: %u calls, real US4058 metadata/times/teams/settings, query failures, no input mutation\n",calls);
}
'''

DELIVERY = r'''
#include "ipc.h"
#include <cassert>
#include <vector>
#include "svc_bcat.cpp"
namespace nx {
void log(const char*, ...) {}
std::map<std::string,ServiceFactory>& factories() {
    static std::map<std::string,ServiceFactory> value; return value;
}
void register_service(const std::string& name,ServiceFactory factory) { factories()[name]=std::move(factory); }
uint32_t Service::handle(IpcCtx&) { assert(false); return 1; }
uint32_t handle_add(std::shared_ptr<KObject>) { assert(false); return 0; }
namespace plat {
FILE* fopen_utf8(const std::string& path,const char* mode) {
    std::wstring wide(mode,mode+std::strlen(mode));
    return _wfopen(std::filesystem::u8path(path).c_str(),wide.c_str());
}
int fseek64(FILE* file,int64_t offset,int origin) { return _fseeki64(file,offset,origin); }
}
}
std::vector<unsigned char> read_delivery() {
    using namespace nx;
    auto creator=factories().at("bcat:u")();
    IpcCtx create; uint64_t pid=0;
    create.cmd=1; create.in=reinterpret_cast<const uint8_t*>(&pid); create.in_size=8;
    assert(creator->handle(create)==0 && create.out_objects.size()==1);
    IpcCtx make_file; make_file.cmd=0;
    assert(create.out_objects[0]->handle(make_file)==0 && make_file.out_objects.size()==1);
    auto file=make_file.out_objects[0];
    std::array<char,64> names{};
    std::memcpy(names.data(),"fesdata",7); std::memcpy(names.data()+32,"Festival.byaml",15);
    IpcCtx open; open.cmd=0; open.in=reinterpret_cast<const uint8_t*>(names.data()); open.in_size=64;
    assert(file->handle(open)==0);
    IpcCtx size; size.cmd=2;
    assert(file->handle(size)==0 && size.out.size()==8);
    int64_t length=0; std::memcpy(&length,size.out.data(),8); assert(length==131044);
    std::vector<unsigned char> bytes(size_t(length),0);
    for (int64_t offset=0;offset<length;) {
        const auto count=uint64_t(std::min<int64_t>(997,length-offset));
        IpcCtx read; read.cmd=1;
        read.in=reinterpret_cast<const uint8_t*>(&offset); read.in_size=8;
        read.b.push_back({reinterpret_cast<uint64_t>(bytes.data()+offset),count});
        assert(file->handle(read)==0 && read.out.size()==8);
        int64_t actual=0; std::memcpy(&actual,read.out.data(),8);
        assert(actual==int64_t(count)); offset+=actual;
    }
    return bytes;
}
'''


def wsl(path):
    value = Path(path).resolve().as_posix()
    return '/mnt/' + value[0].lower() + value[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated', type=Path)
    parser.add_argument('festival', type=Path)
    parser.add_argument('--main-image', type=Path, help='Also execute the original ISO/calendar/epoch path using the pinned prepared image')
    parser.add_argument('--metadata-parser', action='store_true', help='Execute unchanged parser control flow with explicit external boundary stand-ins; requires --main-image')
    parser.add_argument('--news-parser', action='store_true', help='Execute unchanged news orchestration with an opaque command factory and bounded heap; requires --main-image')
    args = parser.parse_args()
    if args.metadata_parser and not args.main_image:
        parser.error('--metadata-parser requires --main-image')
    if args.news_parser and (not args.main_image or args.metadata_parser):
        parser.error('--news-parser requires --main-image and is separate from --metadata-parser')
    if hashlib.sha256(args.festival.read_bytes()).hexdigest() != EVENT_DIGEST:
        raise SystemExit('Expected unchanged pinned US4058 Festival.byaml')
    source = (args.generated / 'code_538.cpp').read_text()
    functions = dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', source, re.M | re.S))
    pending = ['main_' + name for name in READERS]
    selected, external = set(), set()
    while pending:
        name = pending.pop()
        if name in selected:
            continue
        if name not in functions:
            external.add(name)
            continue
        selected.add(name)
        pending.extend(re.findall(r'\b(main_[0-9A-F]+)\(c\)', functions[name]))
    bodies = ''.join('void ' + name + functions[name] for name in sorted(selected))
    if len(selected) != 34 or external != {'main_01B074C0'} or 'nx::call' in bodies:
        raise SystemExit('Unexpected BYAML reader dependencies')
    if hashlib.sha256(bodies.encode()).hexdigest() != BODY_DIGEST:
        raise SystemExit('Current BYAML reader bodies changed')
    parser_bodies = {}
    news_bodies = {}
    if args.news_parser:
        for name, (file, digest) in NEWS_FILES.items():
            body = re.search(r'^void main_' + name + r'\(.*?^}\n', (args.generated / file).read_text(), re.M | re.S)[0]
            if hashlib.sha256(body.encode()).hexdigest() != digest:
                raise SystemExit('Current news body changed: main_' + name)
            news_bodies['main_' + name] = body
        bodies += ''.join(news_bodies.values())
    if args.metadata_parser:
        float_selected, pending = set(), ['main_019E4BC4']
        while pending:
            name = pending.pop()
            if name in float_selected:
                continue
            if name not in functions:
                raise SystemExit('Unexpected float reader dependency: ' + name)
            float_selected.add(name)
            pending.extend(re.findall(r'\b(main_[0-9A-F]+)\(c\)', functions[name]))
        float_bodies = ''.join('void ' + name + functions[name] for name in sorted(float_selected))
        if len(float_selected) != 10 or hashlib.sha256(float_bodies.encode()).hexdigest() != FLOAT_DIGEST:
            raise SystemExit('Current float reader bodies changed')
        bodies += ''.join('void ' + name + functions[name] for name in sorted(float_selected - selected))
        selected |= float_selected
        for name, (file, digest) in PARSER_FILES.items():
            body = re.search(r'^void main_' + name + r'\(.*?^}\n', (args.generated / file).read_text(), re.M | re.S)[0]
            if hashlib.sha256(body.encode()).hexdigest() != digest:
                raise SystemExit('Current metadata parser body changed: main_' + name)
            parser_bodies['main_' + name] = body
        bodies += ''.join(parser_bodies.values())
    for name, (file, digest) in SETTINGS.items():
        body = re.search(r'^void main_' + name + r'\(.*?^}\n', (args.generated / file).read_text(), re.M | re.S)[0]
        if hashlib.sha256(body.encode()).hexdigest() != digest:
            raise SystemExit('Current settings body changed: main_' + name)
        bodies += body
    date_bodies = {}
    image = None
    if args.main_image:
        image = args.main_image.read_bytes()
        if hashlib.sha256(image).hexdigest() != IMAGE_DIGEST:
            raise SystemExit('Expected pinned current prepared main image')
        for file, names in DATE_FILES.items():
            source = (args.generated / file).read_text()
            for name in names:
                date_bodies['main_' + name] = re.search(r'^void main_' + name + r'\(.*?^}\n', source, re.M | re.S)[0]
        dates = ''.join(date_bodies[n] for n in sorted(date_bodies))
        if hashlib.sha256(dates.encode()).hexdigest() != DATE_DIGEST:
            raise SystemExit('Current date parser bodies changed')
        dependencies = set(re.findall(r'\b(main_[0-9A-F]+)\(c\)', dates)) - date_bodies.keys()
        if dependencies != {'main_019E3F14', 'main_019E45AC', 'main_01B06B90', 'main_01B07620'}:
            raise SystemExit('Unexpected date parser dependencies')
        bodies += dates
    conflict = subprocess.check_output([
        'powershell.exe', '-NoProfile', '-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"
    ], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before fixture compilation: ' + conflict)
    boundary_names = set(re.findall(r'void (main_[0-9A-F]+)\(', PARSER_BOUNDARIES)) if args.metadata_parser else set()
    if args.news_parser:
        boundary_names |= set(re.findall(r'void (main_[0-9A-F]+)\(', NEWS_TESTS))
    declarations = '\n'.join('void ' + name + '(nx::CPU&);' for name in sorted(selected | {'main_' + n for n in SETTINGS} | date_bodies.keys() | parser_bodies.keys() | news_bodies.keys() | boundary_names | {'main_01B06B90', 'main_01B07620'}))
    with tempfile.TemporaryDirectory(prefix='sp2-festival-byaml-', dir=Path(os.environ['LOCALAPPDATA']) / 'Temp/opencode') as temp:
        cpp, executable = Path(temp) / 'reader.cpp', Path(temp) / 'reader.exe'
        delivery = Path(temp) / 'delivery.cpp'
        bcat = Path(temp) / 'bcat'
        (bcat / 'fesdata').mkdir(parents=True)
        event = bcat / 'fesdata/Festival.byaml'
        event.write_bytes(args.festival.read_bytes())
        if hashlib.sha256(event.read_bytes()).hexdigest() != EVENT_DIGEST:
            raise SystemExit('Event changed while copying')
        setup = ''
        arguments = [str(executable), str(event)]
        if image is not None:
            # Load data only; no native instructions are executed from this image.
            seed = Path(temp) / 'image.bin'
            seed.write_bytes(image)
            arguments.append(str(seed))
            mod = struct.unpack_from('<I', image, 4)[0]
            offset = mod + struct.unpack_from('<i', image, mod + 4)[0]
            dynamic = {}
            while True:
                tag, value = struct.unpack_from('<qQ', image, offset)
                offset += 16
                if not tag:
                    break
                dynamic[tag] = value
            setup = 'std::ifstream seed(argv[2],std::ios::binary); assert(seed); seed.read(reinterpret_cast<char*>(image.data()),' + str(len(image)) + '); assert(seed.gcount()==' + str(len(image)) + ');\n'
            # Only the data relocations used by these string/date readers are needed.
            relevant = {0x2cfce28, 0x2cfcf80, 0x2cfd300, 0x2cfdc60, 0x2cfe340,
                        *range(0x2cfd600, 0x2cfd630, 8),
                        *range(0x29e73d8, 0x29e73f8, 8), *range(0x29e7588, 0x29e75a8, 8),
                         *range(0x29e9608, 0x29e9628, 8), 0x2c96600, 0x2c96610}
            if args.news_parser:
                relevant |= {0x2d00af8, 0x2d00b00, 0x2cfd4a0, 0x2cfd880,
                             0x29e7c68, 0x29e7c80, 0x29e8928, 0x29e8940}
            relocated = set()
            for offset in range(dynamic[7], dynamic[7] + dynamic[8], 24):
                address_, info, value = struct.unpack_from('<QQq', image, offset)
                if address_ in relevant:
                    if info != 1027 or not 0 <= value < 0x2f00000:
                        raise SystemExit('Unexpected date data relocation')
                    setup += f'nx::st<uint64_t>(NXB+{address_},NXB+{value});\n'
                    relocated.add(address_)
            if relocated != relevant:
                raise SystemExit('Missing date data relocations')
        fixture = FIXTURE.replace('FUNCTION_BODIES', declarations + '\n' + bodies)
        dates_fixture = DATES if image is not None else ''
        if args.news_parser:
            dates_fixture = 'static void news_virtual(nx::CPU&,uint64_t);\n' + dates_fixture.replace(
                'default: std::fprintf',
                'case 0x2c3c: main_00002C3C(c); return;\ncase 0x2ef0000: case 0x2ef0010: news_virtual(c,target-NXB); return;\ndefault: std::fprintf')
        fixture = fixture.replace('DATE_TESTS', dates_fixture)
        fixture = fixture.replace('PARSER_TESTS', PARSER_BOUNDARIES + PARSER_TESTS if args.metadata_parser else NEWS_TESTS if args.news_parser else '')
        fixture = fixture.replace('EXPECTED_ARGC', '3' if image is not None else '2').replace('IMAGE_SETUP', setup)
        fixture = fixture.replace('RUN_DATES', 'dates(time);' if image is not None else '')
        fixture = fixture.replace('RUN_PARSER', 'parser_contract(bytes,root);' if args.metadata_parser else 'news_contract(root);' if args.news_parser else '')
        cpp.write_text(fixture)
        delivery.write_text(DELIVERY)
        compiled = subprocess.run(['wsl.exe', COMPILER, '-std=c++20', '-O1', '-static',
                                   '-I' + wsl(ROOT / 'v552/runtime/include'),
                                   '-I' + wsl(ROOT / 'v552/runtime/src'),
                                   wsl(cpp), wsl(delivery), '-lbcrypt', '-o', wsl(executable)],
                                  capture_output=True, text=True)
        if compiled.returncode:
            raise SystemExit(compiled.stdout + compiled.stderr)
        env = {k: v for k, v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        env['NX_BCAT_ROOT'] = str(bcat)
        subprocess.run(arguments, env=env, check=True)
        if hashlib.sha256(event.read_bytes()).hexdigest() != EVENT_DIGEST:
            raise SystemExit('Delivery fixture mutated the event')
    print(json.dumps(dict(reader_count=len(selected), reader_sha256=BODY_DIGEST, settings_sha256=SETTINGS, event_sha256=EVENT_DIGEST,
                           date_reader_sha256=DATE_DIGEST if image is not None else None,
                           metadata_parser_sha256=PARSER_FILES if args.metadata_parser else None,
                           float_reader_sha256=FLOAT_DIGEST if args.metadata_parser else None,
                            metadata_parser_contract_verified=args.metadata_parser,
                            news_orchestration_contract_verified=args.news_parser,
                            news_sha256=NEWS_FILES if args.news_parser else None,
                           game_started=False, full_festival_parser_verified=False)))


if __name__ == '__main__':
    main()
