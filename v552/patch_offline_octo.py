"""Opt-in Octoling training in a private USA v5.5.2 code_368 copy.

Retain original map loading, actors, switch/respawn graph and AI. Observe the
two parsed waiting flags without clearing them or fabricating scene mode.
"""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_011D745C'
DIGEST = 'b87adba5b810233a222ef451a991bdfcf5a30d8ca9d440671e8ae3780f478233'
INCLUDE = '#include <nx/offline_octo.h>\n#include <nx/festival_delivery_trace.h>\n'
ANCHORS = {
    'sleep': '    c.x[30] = NXB + 0x11d7784ull; main_019E4670(c); // bl #0x19e4670\n',
    'hidden': '    c.x[30] = NXB + 0x11d78f8ull; main_019E4670(c); // bl #0x19e4670\n',
}


def adapter(kind):
    site = '011d7784' if kind == 'sleep' else '011d78f8'
    return '''    if (nx::offline_octo_enabled()) { // offline-octo-KIND
        const nx::CPU saved = c;
        bool selected = false;
        try {
            main_000E24D0(c);
            const uint32_t mode = uint32_t(c.x[0]);
            const uint64_t slot = nx::ld<uint64_t>(NXB + 0x2cfcf88ull);
            const uint64_t status = slot ? nx::ld<uint64_t>(slot) : 0;
            const char* map = status ? reinterpret_cast<const char*>(nx::ld<uint64_t>(status + 0x50)) : nullptr;
            selected = nx::offline_octo_map(mode, map);
        } catch (...) {
            c = saved;
            throw;
        }
        c = saved;
        if (selected) {
            nx::festival_delivery_trace<0xSITE>(nx::ld<uint8_t>(saved.x[23]));
        }
    } // offline-octo-KIND-end
'''.replace('KIND', kind).replace('SITE', site)


def patch_text(text):
    clean = text.replace(INCLUDE, '')
    for kind in ANCHORS:
        clean = clean.replace(adapter(kind), '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\(.*?^}\n', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    original = body = matches[0][0]
    for kind, anchor in ANCHORS.items():
        if body.count(anchor) != 1:
            raise ValueError('Octoling waiting-flag read changed: ' + kind)
        body = body.replace(anchor, anchor + adapter(kind), 1)
    result = clean.replace(original, body, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified offline Octoling adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
