"""Opt-in offline Octoling turf observation in a private USA v5.5.2 code_329 copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_01002410'
DIGEST = '6c910dae19edf51fe240526c5b5105ac5583300fd0deefe9ceb5500755646182'
INCLUDE = '#include "nx/offline_octo_rounds.h"\n'
TARGET = '    { uint64_t a = c.x[19] + 0x119cull; nx::st<uint32_t>(a, uint32_t(uint32_t(c.x[8]))); } // str w8, [x19, #0x119c]\n'
ADAPTER = (
    '    { const uint32_t octo_turf_delta_ = uint32_t(c.x[8]) - uint32_t(c.x[9]);'
    ' if (octo_turf_delta_ != 0u) {'
    ' nx::offline_octo_observe_turf(nx::ld<uint32_t>(c.x[19] + 0x480ull), octo_turf_delta_, uint32_t(c.x[8]));'
    ' } }\n'
)


def patch_text(text):
    normalized = text.replace('\r\n', '\n')
    clean = normalized.replace(ADAPTER, '').replace(INCLUDE, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\([^\n]*\) \{\n.*?^}', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    original = matches[0][0]
    if original.count(TARGET) != 1:
        raise ValueError(FUNCTION + ': turf store target changed')
    body = original.replace(TARGET, TARGET + ADAPTER, 1)
    result = clean.replace(original, body, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    if INCLUDE not in result:
        result = result.replace(anchor, anchor + INCLUDE, 1)
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified offline Octoling turf adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
