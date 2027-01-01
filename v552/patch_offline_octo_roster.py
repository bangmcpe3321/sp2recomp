"""Opt-in offline Octoling balanced roster in private USA v5.5.2 code_348/code_365 copies."""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include "nx/offline_octo_roster.h"\n'
INCLUDE_ANCHOR = '#include "funcs.h"\n'

CREATE_FUNCTION = 'main_010E73EC'
CREATE_DIGEST = 'a6e38ba338563bc3900ec5bbdee459007e7806ba2fc2f6fc624c5a1684cdb80b'
CREATE_TARGET = (
    '    { uint64_t a = c.x[8] + 0x38ull; c.x[0] = uint64_t(nx::ld<uint64_t>(a)); } // ldr x0, [x8, #0x38]\n'
    '    c.x[30] = NXB + 0x10e7418ull; main_001B3098(c); // bl #0x1b3098\n'
)
CREATE_ADAPTER = '    nx::offline_octo_roster_on_create_players(c.x[0]);\n'
CREATE_REPLACEMENT = (
    '    { uint64_t a = c.x[8] + 0x38ull; c.x[0] = uint64_t(nx::ld<uint64_t>(a)); } // ldr x0, [x8, #0x38]\n'
    + CREATE_ADAPTER
    + '    c.x[30] = NXB + 0x10e7418ull; main_001B3098(c); // bl #0x1b3098\n'
)

SQUAD_FUNCTION = 'main_011B0A80'
SQUAD_DIGEST = '55b6ca733d3df0b9f945cd970e3bc302ab246659f1b84099365033e85e961b19'
SQUAD_TARGET = (
    '    { uint64_t a = c.x[19] + 0x328ull; nx::st<uint32_t>(a, uint32_t(uint32_t(c.x[28]))); } // str w28, [x19, #0x328]\n'
)
SQUAD_ADAPTER = '    nx::offline_octo_roster_on_squad_team(c.x[19], nx::ld<uint32_t>(c.x[19] + 0xe9cull));\n'
SQUAD_REPLACEMENT = SQUAD_TARGET + SQUAD_ADAPTER


def _patch_one(text, function, digest, target, adapter, replacement):
    normalized = text.replace('\r\n', '\n')
    clean = normalized.replace(adapter, '').replace(INCLUDE, '')
    matches = list(re.finditer(r'^void ' + function + r'\([^\n]*\) \{\n.*?^}', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
        raise ValueError(function + ': generated body changed')
    original = matches[0][0]
    if original.count(target) != 1:
        raise ValueError(function + ': roster target changed')
    body = original.replace(target, replacement, 1)
    result = clean.replace(original, body, 1)
    if result.count(INCLUDE_ANCHOR) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(INCLUDE_ANCHOR, INCLUDE_ANCHOR + INCLUDE, 1)
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified offline Octoling roster adapter in ' + function)
    return result


def patch_code_348(text):
    return _patch_one(text, CREATE_FUNCTION, CREATE_DIGEST, CREATE_TARGET, CREATE_ADAPTER, CREATE_REPLACEMENT)


def patch_code_365(text):
    return _patch_one(text, SQUAD_FUNCTION, SQUAD_DIGEST, SQUAD_TARGET, SQUAD_ADAPTER, SQUAD_REPLACEMENT)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=('code_348', 'code_365'))
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    patcher = patch_code_348 if args.target == 'code_348' else patch_code_365
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patcher(args.source.read_text()))
