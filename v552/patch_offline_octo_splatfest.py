"""Opt-in Splatfest night-mode query patch for a private USA v5.5.2 code_208.cpp."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_00A40AA4'
DIGEST = '29b05d11bd583b4383babfddbbd2d3a41a487f5c77661930d66fbfa3398bf53a'

INCLUDE_ANCHOR = '#include <nx/local_festival.h>\n'
INCLUDE = '#include <nx/offline_octo_splatfest.h>\n'

BLOCK_ANCHOR = '    c.x[30] = NXB + 0xa40b0cull; main_0032B238(c); // bl #0x32b238\n'
BLOCK_ADAPTER = '''    if (nx::local_festival_enabled() && nx::offline_octo_splatfest_match_enabled()) { // offline-octo-splatfest-unblock
        const uint64_t status_slot = nx::ld<uint64_t>(NXB + 0x2cfcf88ull);
        const uint64_t status = status_slot ? nx::ld<uint64_t>(status_slot) : 0;
        const uint64_t map = status ? nx::ld<uint64_t>(status + 0x50) : 0;
        if (map && nx::offline_octo_splatfest_is_octo_arena(reinterpret_cast<const char*>(map))) {
            c.x[0] = 0;
        }
    } // offline-octo-splatfest-unblock-end
'''

MAP_TARGET = '            if (map && festival && std::strcmp(reinterpret_cast<const char*>(map), "Fld_Plaza00_Plz") == 0) {\n'
MAP_REPLACEMENT = '            if (map && festival && nx::offline_octo_splatfest_should_apply_map(reinterpret_cast<const char*>(map))) {\n'

SKY_TARGET = '                    if (uint32_t(c.x[0]) == 2) result = 1;\n'
SKY_REPLACEMENT = (
    '                    if (uint32_t(c.x[0]) == 2) {\n'
    '                        result = 1;\n'
    '                        nx::offline_octo_splatfest_record_sky(reinterpret_cast<const char*>(map), uint32_t(c.x[0]), true);\n'
    '                    }\n'
)


def patch_text(text):
    normalized = text.replace('\r\n', '\n')
    clean = (
        normalized
        .replace(INCLUDE, '')
        .replace(BLOCK_ADAPTER, '')
        .replace(MAP_REPLACEMENT, MAP_TARGET)
        .replace(SKY_REPLACEMENT, SKY_TARGET)
    )
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\(.*?^}\n', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    original = matches[0][0]
    if original.count(BLOCK_ANCHOR) != 1 or original.count(MAP_TARGET) != 1 or original.count(SKY_TARGET) != 1:
        raise ValueError(FUNCTION + ': splatfest anchor changed')
    if clean.count(INCLUDE_ANCHOR) != 1:
        raise ValueError('Generated include anchor changed')
    body = original.replace(BLOCK_ANCHOR, BLOCK_ANCHOR + BLOCK_ADAPTER, 1)
    body = body.replace(MAP_TARGET, MAP_REPLACEMENT, 1)
    body = body.replace(SKY_TARGET, SKY_REPLACEMENT, 1)
    result = clean.replace(original, body, 1)
    result = result.replace(INCLUDE_ANCHOR, INCLUDE_ANCHOR + INCLUDE, 1)
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified offline octo splatfest adapter')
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
