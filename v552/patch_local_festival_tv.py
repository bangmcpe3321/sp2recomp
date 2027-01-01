"""Select existing festival TV animation assets in a private v5.5.2 code_286 copy.

Keep the shared lighting predicate and all other model loads unchanged.
"""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_00DDE270'
DIGEST = 'c3b9860b4e3a07d3fa659a2d16f34ab2d0b29f5012d7af1f40f626fd1c1076a2'
INCLUDE = '#include <nx/local_festival.h>\n#include <nx/festival_delivery_trace.h>\n#include <cstring>\n'
ANCHOR = '    { uint64_t t = c.x[8]; c.x[30] = NXB + 0xdde314ull; nx::call(c, t); } // blr x8\n'
ADAPTER = '''    if (nx::local_festival_enabled()) { // local-festival-tv
        const nx::CPU saved = c;
        const char* name = reinterpret_cast<const char*>(saved.x[0]);
        if (name && (std::strcmp(name, "Obj_PlazaTVA") == 0 ||
                     std::strcmp(name, "Obj_PlazaTVB") == 0 ||
                     std::strcmp(name, "Obj_PlazaTVC") == 0)) {
            const uint64_t slot = nx::ld<uint64_t>(NXB + 0x2cfd5e8ull);
            const uint64_t manager = slot ? nx::ld<uint64_t>(slot) : 0;
            const uint64_t festival = manager ? nx::ld<uint64_t>(manager + 0x38) : 0;
            bool active = false;
            try {
                if (festival) {
                    c.x[0] = festival; main_0032420C(c);
                    if (c.x[0] & 1) {
                        c.x[0] = festival; main_00324204(c);
                        active = uint32_t(c.x[0]) == 2;
                    }
                }
            } catch (...) {
                c = saved;
                throw;
            }
            c = saved;
            if (active) c.x[21] = 1;
            nx::festival_delivery_trace<0x00dde314>(c.x[21]);
        }
    } // local-festival-tv-end
'''


def patch_text(text):
    clean = text.replace(INCLUDE, '').replace(ADAPTER, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\(.*?^}\n', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    body = matches[0][0]
    if body.count(ANCHOR) != 1:
        raise ValueError('TV model-name call changed')
    result = clean.replace(body, body.replace(ANCHOR, ANCHOR + ADAPTER), 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified local festival TV adapter')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    result = patch_text(args.source.read_text())
    with args.destination.open('x', newline='\n') as stream:
        stream.write(result)


if __name__ == '__main__':
    main()
