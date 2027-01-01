"""Use loaded local festival resources in USA v5.5.2 resource-type selectors.

Apply only to private generated code_401.cpp. The plaza-light boolean selector
is deliberately unchanged: loaded metadata does not establish scene objects.
Shared schedule/session eligibility
stays unchanged; local mode still requires the original resource-valid predicate
and active phase. Disabled mode executes the exact original selector bodies.
"""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/local_festival.h>\n#include <nx/festival_delivery_trace.h>\n'
FUNCTIONS = {
    'main_0135A398': '2ba65fdfebcefdbc3598fc8ba5cd182208eb39a70bb39a2ae28e9109bef38aa0',
    'main_0135A404': '53489f3bc5c285ea4ea11e8797c1e348d9adeda59345701143298068de64b2fc',
}


def adapter(function):
    compare = function == 'main_0135A404'
    result = '(type == uint32_t(saved.x[1]))' if compare else 'type'
    fallback = '0u' if compare else '0xffffffffu'
    condition = 'nx::local_festival_enabled()'
    return '''    if (CONDITION) { // local-festival-presentation
        const nx::CPU saved = c;
        const uint64_t slot = nx::ld<uint64_t>(NXB + 0x2cfd5e8ull);
        const uint64_t manager = slot ? nx::ld<uint64_t>(slot) : 0;
        const uint64_t festival = manager ? nx::ld<uint64_t>(manager + 0x38) : 0;
        uint32_t result = FALLBACK;
        try {
            if (festival) {
                c.x[0] = festival; main_0032420C(c);
                if (c.x[0] & 1) {
                    c.x[0] = festival; main_00324204(c);
                    if (uint32_t(c.x[0]) == 2) {
                        c.x[0] = festival; main_00324438(c);
                        const uint32_t type = uint32_t(c.x[0]);
                        result = RESULT;
                    }
                }
            }
        } catch (...) {
            c = saved;
            throw;
        }
        c = saved;
        c.x[0] = result;
        nx::festival_delivery_trace<SITE>(result);
        return;
    } // local-festival-presentation-end
'''.replace('CONDITION', condition).replace('FALLBACK', fallback).replace('RESULT', result).replace('SITE', '0x' + function[5:])


def patch_text(text):
    clean = text.replace(INCLUDE, '')
    for function in FUNCTIONS:
        clean = clean.replace(adapter(function), '')
    result = clean
    for function, digest in FUNCTIONS.items():
        matches = list(re.finditer(r'^void ' + function + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError(function + ': generated body changed')
        body = matches[0][0]
        result = result.replace(body, body.replace('\n', '\n' + adapter(function), 1), 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified local festival presentation adapter')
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
