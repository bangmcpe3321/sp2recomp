"""Adapt the original plaza day query in a private USA v5.5.2 code_208.cpp.

Keep the original initializer, blocked-mode gate and final stage override. This
does not enable the later lighting branch or change shared schedule eligibility.
"""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_00A40AA4'
DIGEST = 'cfed3a8e56802978c0e7539ba137e77c7d24ecb70560579c48b02f5e06ed4f02'
INCLUDE = '#include <nx/local_festival.h>\n#include <nx/festival_delivery_trace.h>\n#include <cstring>\n'
ANCHOR = '    c.x[30] = NXB + 0xa40b14ull; main_0032A778(c); // bl #0x32a778\n'
ADAPTER = '''    if (nx::local_festival_enabled()) { // local-festival-plaza-day
        const nx::CPU saved = c;
        try {
            const uint64_t status_slot = nx::ld<uint64_t>(NXB + 0x2cfcf88ull);
            const uint64_t status = status_slot ? nx::ld<uint64_t>(status_slot) : 0;
            const uint64_t map = status ? nx::ld<uint64_t>(status + 0x50) : 0;
            const uint64_t manager_slot = nx::ld<uint64_t>(NXB + 0x2cfd5e8ull);
            const uint64_t manager = manager_slot ? nx::ld<uint64_t>(manager_slot) : 0;
            const uint64_t festival = manager ? nx::ld<uint64_t>(manager + 0x38) : 0;
            uint64_t result = saved.x[0];
            if (map && festival && std::strcmp(reinterpret_cast<const char*>(map), "Fld_Plaza00_Plz") == 0) {
                c.x[0] = festival; main_0032420C(c);
                if (c.x[0] & 1) {
                    c.x[0] = festival; main_00324204(c);
                    if (uint32_t(c.x[0]) == 2) result = 1;
                }
            }
            c = saved;
            c.x[0] = result;
            nx::festival_delivery_trace<0x00a40b14>(result);
        } catch (...) {
            c = saved;
            throw;
        }
    } // local-festival-plaza-day-end
'''


def patch_text(text):
    clean = text.replace(INCLUDE, '').replace(ADAPTER, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\(.*?^}\n', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    body = matches[0][0]
    if body.count(ANCHOR) != 1 or clean.count('#include "funcs.h"\n') != 1:
        raise ValueError('Generated include/query anchor changed')
    result = clean.replace(body, body.replace(ANCHOR, ANCHOR + ADAPTER, 1), 1)
    result = result.replace('#include "funcs.h"\n', '#include "funcs.h"\n' + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified local festival day adapter')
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
