"""Opt-in local NEX Lobby BCAT schedule bypass in a private USA v5.5.2 code_422 copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_01488534'
DIGEST = '8b581c9fb3f175ed48a1fc39eaed4e3ea4e0bee80f4883288ddab2997d3d912f'
DECL = 'namespace nx { namespace local_nex { bool enabled(); } void log(const char*, ...); } // local-nex-lobby\n'
TARGET_83 = '    { uint64_t a = c.x[8] + 0x83ull; c.x[8] = uint32_t(nx::ld<uint8_t>(a)); } // ldrb w8, [x8, #0x83]\n'
ADAPTER_83 = '    if (nx::local_nex::enabled()) c.x[8] = 0; // local-nex-lobby: ignore +0x83 Plaza bounce\n'
TARGET_BCAT = '    c.x[30] = NXB + 0x1488598ull; main_0032A500(c); // bl #0x32a500\n'
ADAPTER_BCAT = (
    '    if (nx::local_nex::enabled()) {'
    ' static int local_nex_lobby_logs_ = 0;'
    ' if (local_nex_lobby_logs_ < 16) {'
    ' ++local_nex_lobby_logs_;'
    ' nx::log("[local-nex] lobby: bypassing empty BCAT schedule check (w0=%u) -> entering Lobby/Versus\\n", uint32_t(c.x[0]) & 1u);'
    ' }'
    ' goto L_1488618;'
    ' } // local-nex-lobby\n'
)


def patch_text(text):
    normalized = text.replace('\r\n', '\n')
    clean = normalized.replace(ADAPTER_83, '').replace(ADAPTER_BCAT, '').replace(DECL, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\([^\n]*\) \{\n.*?^}', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    original = matches[0][0]
    if original.count(TARGET_83) != 1:
        raise ValueError(FUNCTION + ': +0x83 flag target changed')
    if original.count(TARGET_BCAT) != 1:
        raise ValueError(FUNCTION + ': main_0032A500 call target changed')
    body = original.replace(TARGET_83, TARGET_83 + ADAPTER_83, 1)
    body = body.replace(TARGET_BCAT, TARGET_BCAT + ADAPTER_BCAT, 1)
    result = clean.replace(original, body, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    if DECL not in result:
        result = result.replace(anchor, anchor + DECL, 1)
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified local NEX lobby adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
