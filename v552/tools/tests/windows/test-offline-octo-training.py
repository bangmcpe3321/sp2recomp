"""Check that Octoling diagnostics preserve the original mission waiting flags."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
spec = importlib.util.spec_from_file_location('octo_patch', ROOT / 'v552/patch_offline_octo.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)

FIXTURE = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#define NOMINMAX
#include <windows.h>
#define NX_BASE 0x10000000ull
#include <nx/offline_octo.h>
#include <nx/festival_delivery_trace.h>
#define NXB NX_BASE
static uint32_t mode;
static unsigned calls;
static bool fail;
void main_000E24D0(nx::CPU& c) {
    ++calls;
    std::memset(&c, 0x5a, sizeof c); // Adapter must restore every CPU field.
    if (fail) throw std::runtime_error("synthetic mode-query failure");
    c.x[0] = mode;
}
namespace nx { void log(const char*, ...) {} }
void sleep_adapter(nx::CPU& c) {
SLEEP
}
void hidden_adapter(nx::CPU& c) {
HIDDEN
}
int main() {
    auto* image = VirtualAlloc(reinterpret_cast<void*>(NXB), 0x2cfe000,
                              MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE);
    assert(image == reinterpret_cast<void*>(NXB));
    std::array<unsigned char, 0x60> status{};
    std::array<unsigned char, 0x140> config{};
    uint64_t status_ptr = reinterpret_cast<uint64_t>(status.data());
    nx::st<uint64_t>(NXB + 0x2cfcf88, reinterpret_cast<uint64_t>(&status_ptr));
    const char* names[] = {nullptr, "Fld_OctAmida01Hoko_OctMsn", "Fld_OctForestBattle_OctMsn",
                          "Fld_OctAmida01Hoko_OctMsnExtra"};
    const char* flags[] = {nullptr, "0", "1"};
    unsigned cases = 0;
    for (auto flag : flags) {
        _putenv_s("NX_OFFLINE_OCTO", flag ? flag : "");
        for (mode = 0; mode <= 22; ++mode)
        for (const char* name : names)
        for (unsigned present = 0; present < 3; ++present)
        for (unsigned initial = 0; initial < 2; ++initial) {
            config.fill(0xa5);
            config[0xac] = config[0xad] = initial;
            auto expected = config;
            const bool selected = flag && !std::strcmp(flag,"1") && mode == 15 &&
                name && !std::strcmp(name,names[1]) && present == 2;
            status_ptr = present == 2 ? reinterpret_cast<uint64_t>(status.data()) : 0;
            nx::st<uint64_t>(NXB + 0x2cfcf88,
                present ? reinterpret_cast<uint64_t>(&status_ptr) : 0);
            nx::st<uint64_t>(reinterpret_cast<uint64_t>(status.data()) + 0x50,
                             reinterpret_cast<uint64_t>(name));
            const auto before_status = status;
            nx::CPU c{};
            std::memset(&c,0x69,sizeof c);
            c.x[23] = reinterpret_cast<uint64_t>(config.data()) + 0xac;
            const auto before = c;
            calls = 0;
            sleep_adapter(c);
            assert(!std::memcmp(&c,&before,sizeof c));
            c.x[23]++;
            const auto hidden_before = c;
            hidden_adapter(c);
            assert(!std::memcmp(&c,&hidden_before,sizeof c));
            assert(calls == unsigned(flag && !std::strcmp(flag,"1")) * 2);
            assert(config == expected && status == before_status);
            ++cases;
        }
    }
    _putenv_s("NX_OFFLINE_OCTO","1");
    nx::CPU c{};
    c.x[23] = reinterpret_cast<uint64_t>(config.data()) + 0xac;
    const auto before = c;
    const auto before_config = config;
    fail = true;
    try { sleep_adapter(c); assert(false); } catch (const std::runtime_error&) {}
    assert(!std::memcmp(&c,&before,sizeof c) && config == before_config);
    fail = false;
    for (const char* flag : {"10","-1","yes"}) {
        _putenv_s("NX_OFFLINE_OCTO",flag);
        try { sleep_adapter(c); assert(false); } catch (const std::runtime_error&) {}
        assert(!std::memcmp(&c,&before,sizeof c) && config == before_config);
    }
    _putenv_s("NX_OFFLINE_OCTO","1");
    for (unsigned invalid = 0; invalid < 2; ++invalid) {
        _putenv_s(invalid ? "NX_LAN_PEER" : "RECOMPLAUNCHER_DATA",
                  invalid ? "127.0.0.1" : "");
        try { sleep_adapter(c); assert(false); } catch (const std::runtime_error&) {}
        assert(!std::memcmp(&c,&before,sizeof c) && config == before_config);
        _putenv_s("RECOMPLAUNCHER_DATA","synthetic-isolated");
        _putenv_s("NX_LAN_PEER","");
    }
    assert(cases == 1656);
    assert(VirtualFree(image,0,MEM_RELEASE));
    std::printf("PASS %u waiting-flag preservation/CPU cases plus validation and exception restoration; no live intro-timing proof\n",cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('generated_main', type=Path)
    args = parser.parse_args()
    source = (args.generated_main / 'code_368.cpp').read_text()
    result = patch.patch_text(source)
    assert patch.patch_text(result) == result
    clean = result.replace(patch.INCLUDE, '')
    for kind in patch.ANCHORS:
        clean = clean.replace(patch.adapter(kind), '')
        assert 'nx::st<' not in patch.adapter(kind)
    assert clean == source
    def bodies(text):
        return dict(re.findall(r'^void (main_[0-9A-F]+)(\(.*?^}\n)', text, re.M|re.S))
    before, after = bodies(source), bodies(result)
    assert before.keys() == after.keys()
    assert {name for name in before if before[name] != after[name]} == {patch.FUNCTION}
    for invalid in (result.replace(patch.adapter('sleep'), ''),
                    result.replace(patch.adapter('hidden'), patch.adapter('hidden') * 2),
                    result.replace('nx::ld<uint8_t>(saved.x[23])', 'uint8_t(0)'),
                    source.replace(patch.ANCHORS['sleep'], patch.ANCHORS['sleep'] + '    ;\n')):
        try:
            patch.patch_text(invalid)
        except ValueError:
            pass
        else:
            raise AssertionError('Accepted partial/modified patch')
    conflict = subprocess.check_output(['powershell.exe','-NoProfile','-Command',
        "Get-Process | Where-Object {$_.ProcessName -like 'sp2-v552*' -or $_.ProcessName -eq 'pipeline-native-driver'} | Select-Object -ExpandProperty Id"], text=True).strip()
    if conflict:
        raise SystemExit('Close the game normally before compiling: ' + conflict)
    def wsl(path):
        value = Path(path).resolve().as_posix()
        return '/mnt/' + value[0].lower() + value[2:]
    with tempfile.TemporaryDirectory(prefix='sp2-octo-training-', dir=Path(os.environ['LOCALAPPDATA'])/'Temp/opencode') as temporary:
        cpp, exe = Path(temporary)/'training.cpp', Path(temporary)/'training.exe'
        cpp.write_text(FIXTURE.replace('SLEEP',patch.adapter('sleep')).replace('HIDDEN',patch.adapter('hidden')))
        process = subprocess.run(['wsl.exe','/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
            '-std=c++20','-O1','-static','-I'+wsl(ROOT/'v552/runtime/include'),wsl(cpp),'-o',wsl(exe)],text=True,capture_output=True)
        if process.returncode:
            raise SystemExit(process.stdout + process.stderr)
        env = {k:v for k,v in os.environ.items() if not k.startswith('NX_') and k != 'RECOMPLAUNCHER_DATA'}
        env['RECOMPLAUNCHER_DATA'] = 'synthetic-isolated'
        for trace in ('0','1'):
            subprocess.run([str(exe)],env=dict(env,NX_FESTIVAL_DELIVERY_TRACE=trace),check=True)
    print(json.dumps(dict(parser_sha256=patch.DIGEST,changed_function=patch.FUNCTION,
        game_started=False,full_parser_executed=False,bots_verified=False)))


if __name__ == '__main__':
    main()
