"""Opt-in local NEX Lobby3 (main_0148BCE4 state 9 bypass) in a private USA v5.5.2 code_423 copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_0148BCE4'
DIGEST = '9d00fb555e70e526f42451e57b433e3e2e27af3ffa7c55bc0d8e44be6d0d2942'
DECL = 'namespace nx { namespace local_nex { bool enabled(); } void log(const char*, ...); } // local-nex-lobby3\n'
TARGET = '    c.x[30] = NXB + 0x148bd90ull; main_0032A500(c); // bl #0x32a500\n'
ADAPTER = (
    '    if (nx::local_nex::enabled() && (uint32_t(c.x[0]) & 1u) == 0) {'
    ' c.x[0] = 1;'
    ' static int local_nex_lobby3_logs_ = 0;'
    ' if (local_nex_lobby3_logs_ < 16) {'
    ' ++local_nex_lobby3_logs_;'
    ' nx::log("[local-nex] lobby: main_0148BCE4 bypassing main_0032A500==0 -> state 9\\n");'
    ' }'
    ' } // local-nex-lobby3\n'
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
        raise ValueError('Partial or modified local NEX lobby3 adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
