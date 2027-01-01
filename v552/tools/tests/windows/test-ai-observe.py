"""Offline checks of exact generated probes and bounded, default-off logging."""
import argparse
from pathlib import Path
import subprocess
import sys
import uuid

ROOT = Path(__file__).resolve().parents[4]
sys.path[:0] = [str(ROOT), str(ROOT / 'v552')]
from patch_ai_observe import GENERATED_FILES, INCLUDE, patch_text, verify_source


def reject(call):
    try:
        call()
    except ValueError:
        return
    raise AssertionError('Expected fail-closed rejection')


def wsl(path):
    path = Path(path).resolve().as_posix()
    return '/mnt/' + path[0].lower() + path[2:]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('generated', type=Path)
    args = parser.parse_args()
    reject(lambda: verify_source(bytes(256)))
    import re
    for name in GENERATED_FILES:
        before = (args.generated / name).read_text()
        after = patch_text(before, name)
        assert patch_text(after, name) == after
        assert after.count('// v552-ai-observe') == (15 if name == 'code_363.cpp' else 28)
        recovered = re.sub(r'^    nx::ai_observe(?:_callback<[^>\n]+>)?\([^\n]*\); // v552-ai-observe\n', '', after, flags=re.M).replace(INCLUDE, '')
        assert recovered == before  # Every original instruction and ordering retained.
        reject(lambda: patch_text(after.replace(INCLUDE, '', 1), name))
        reject(lambda: patch_text(after.replace('// v552-ai-observe', '// edited', 1), name))
        reject(lambda: patch_text(after.replace(INCLUDE, INCLUDE * 2, 1), name))
        target = 'main_011971A4' if name == 'code_363.cpp' else 'main_011DDB24'
        reject(lambda: patch_text(before.replace('void ' + target, 'void ' + target + 'X', 1), name))
        changed = before.replace('c.x[19] + 0xd0ull', 'c.x[19] + 0xd1ull', 1) if name == 'code_363.cpp' else before.replace('c.x[0]) + uint64_t(0x80ull)', 'c.x[0]) + uint64_t(0x81ull)', 1)
        assert changed != before
        reject(lambda: patch_text(changed, name))
        wrong = 'code_369.cpp' if name == 'code_363.cpp' else 'code_363.cpp'
        reject(lambda: patch_text(before, wrong))
        if name == 'code_369.cpp':
            assert after.count('nx::ai_observe_callback<') == 19
            for site in ('11df07c', '11df178', '11df1d0', '11df1d8', '11df1fc', '11dfc74', '11dfc84'):
                assert f'nx::ai_observe_callback<0x{site}>(c.x[19]);' in after
                reject(lambda site=site: patch_text(after.replace('ai_observe_callback<0x' + site + '>', 'ai_observe_callback<0x0>', 1), name))
            for site in ('011E074C', '011E3904', '011DFAC4', '011DEFDC', '011DEFE4', '011DFBF4'):
                assert f'nx::ai_observe_callback<0x{int(site, 16):x}>(c.x[0]);' in after
                reject(lambda site=site: patch_text(before.replace('void main_' + site, 'void main_' + site + 'X', 1), name))
            reject(lambda: patch_text(before.replace('void main_011E09BC', 'void main_011E09BCX', 1), name))
            reject(lambda: patch_text(after.replace('ai_observe_callback<0x11e079c>', 'ai_observe_callback<0x11e079d>', 1), name))
    reject(lambda: patch_text('', 'unknown.cpp'))

    out = ROOT / 'v552/build/ai-hooks' / ('test-' + uuid.uuid4().hex[:8])
    out.mkdir(parents=True)
    (out / 'test.cpp').write_text(r'''
#include <nx/ai_observe.h>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
static std::atomic<unsigned> calls{0};
void observe_other_module(unsigned request);
void callback_other_module();
namespace nx {
void log(const char* format, ...) {
    va_list args; va_start(args, format);
    char line[512]; vsnprintf(line, sizeof(line), format, args); va_end(args);
    assert(strstr(line, "observation only"));
    ++calls;
}
}
int main(int argc, char**) {
    if (argc > 1) {
        std::vector<std::thread> workers;
        for (unsigned i=0; i<8; ++i) workers.emplace_back([] {
            for (unsigned n=0; n<1000; ++n) {
                nx::ai_observe_callback<0x11e07a4>(0);
                callback_other_module();
            }
        });
        for (auto& worker: workers) worker.join();
        assert(calls == (nx::ai_observe_enabled() ? 2u : 0u));
        return 0;
    }
    std::vector<std::thread> workers;
    for (unsigned i=0; i<8; ++i) workers.emplace_back([] {
        for (unsigned n=0; n<1000; ++n) {
            if (n & 1) observe_other_module(n);
            else nx::ai_observe(0x1197270, 0, n);
        }
    });
    for (auto& worker: workers) worker.join();
    const char* value = std::getenv("NX_AI_OBSERVE");
    assert(calls == (value && !strcmp(value,"1") ? 256u : 0u));
}
''')
    (out / 'other.cpp').write_text('#include <nx/ai_observe.h>\nvoid observe_other_module(unsigned request) { nx::ai_observe(0x11ddb24, 0, request); }\nvoid callback_other_module() { nx::ai_observe_callback<0x11e07a4>(0); nx::ai_observe_callback<0x11e09bc>(0); }\n')
    subprocess.run(['wsl.exe', '/home/hexa/llvm-mingw/bin/x86_64-w64-mingw32-clang++',
                    '-std=c++20', '-O1', '-static', '-I' + wsl(ROOT / 'v552/runtime/include'),
                    wsl(out / 'test.cpp'), wsl(out / 'other.cpp'), '-o', wsl(out / 'test.exe')], check=True)
    import os
    for flag in (None, '0', 'true', '1', '10'):
        env = os.environ.copy()
        env.pop('NX_AI_OBSERVE', None)
        if flag is not None:
            env['NX_AI_OBSERVE'] = flag
        subprocess.run([str(out / 'test.exe')], env=env, check=True)
        subprocess.run([str(out / 'test.exe'), 'callbacks'], env=env, check=True)
    print('PASS: exact/idempotent probes, malformed/changed rejection, default off, shared 256-event cap and once/site callbacks across threads/modules; no guest execution', out)


if __name__ == '__main__':
    main()
