"""Opt-in local NEX Lobby4 (code_425 main_014ABC88 state 9 bypass) in a private USA v5.5.2 code_425 copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_014ABC88'
DIGEST = '3318ea1825ffe26848e5047cacc3f3303b3efefde8c2afaa31f5cfa578a1fc78'
DECL = 'namespace nx { namespace local_nex { bool enabled(); } void log(const char*, ...); } // local-nex-lobby4\n'
TARGET = '    c.x[30] = NXB + 0x14abd08ull; main_0032A500(c); // bl #0x32a500\n'
ADAPTER = (
    '    if (nx::local_nex::enabled() && (uint32_t(c.x[0]) & 1u) == 0) {'
    ' c.x[0] = 1;'
    ' static int local_nex_lobby4_logs_ = 0;'
    ' if (local_nex_lobby4_logs_ < 16) {'
    ' ++local_nex_lobby4_logs_;'
    ' nx::log("[local-nex] lobby: code_425 bypassing main_0032A500==0 -> state 9\\n");'
    ' }'
    ' } // local-nex-lobby4\n'
)


def patch_text(text):
    normalized = text.replace('\r\n', '\n')
    clean = normalized.replace(ADAPTER, '').replace(DECL, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\([^\n]*\) \{\n.*?^}', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    original = matches[0][0]
    if original.count(TARGET) != 1:
        raise ValueError(FUNCTION + ': main_0032A500 call target changed')
    body = original.replace(TARGET, TARGET + ADAPTER, 1)
    result = clean.replace(original, body, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    if DECL not in result:
        result = result.replace(anchor, anchor + DECL, 1)
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified local NEX lobby4 adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text(encoding='utf-8')))
