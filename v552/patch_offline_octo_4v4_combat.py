"""Opt-in offline Octoling 4v4 combat patches in private USA v5.5.2 code_346/code_368 copies."""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include "nx/offline_octo_roster.h"\n'
INCLUDE_ANCHOR = '#include "funcs.h"\n'

PLAYER_GET_FUNCTION = 'main_010CF340'
PLAYER_GET_DIGEST = '8f35873c830f6249c62ee1bef94ca52c653a39bf93b125d3692ed2c43c5bde8f'
PLAYER_GET_TARGET = 'void main_010CF340(nx::CPU& NX_RESTRICT c) {\n'
PLAYER_GET_ADAPTER = '    if (nx::offline_octo_roster_is_balanced_active()) { main_010CF368(c); return; }\n'
PLAYER_GET_REPLACEMENT = PLAYER_GET_TARGET + PLAYER_GET_ADAPTER

INIT_SPAWN_FUNCTION = 'main_011CFB7C'
INIT_SPAWN_DIGEST = 'f2f017702ed699d638f2943f321599d444ab95c9928e9fd40396df55fb51ca6e'
INIT_SPAWN_TARGET = (
    '    c.x[20] = uint64_t(uint64_t(c.x[19]) + uint64_t(0x36cull)); // add x20, x19, #0x36c\n'
)
INIT_SPAWN_ADAPTER = (
    '    nx::offline_octo_roster_relocate_alpha_spawn(c.x[19], NXB + 0x2cfdcf8ull);\n'
)
INIT_SPAWN_REPLACEMENT = INIT_SPAWN_ADAPTER + INIT_SPAWN_TARGET

RESPAWN_FUNCTION = 'main_011D4E3C'
RESPAWN_DIGEST = '2dc25f07d3e44bb9151dcf8d2b6957b700a7e4608be5d74f47b40fb108e095e7'
RESPAWN_TARGET = 'void main_011D4E3C(nx::CPU& NX_RESTRICT c) {\n'
RESPAWN_ADAPTER = (
    '    nx::offline_octo_roster_relocate_alpha_spawn(c.x[0], NXB + 0x2cfdcf8ull);\n'
)
RESPAWN_REPLACEMENT = RESPAWN_TARGET + RESPAWN_ADAPTER


def _patch_functions(text, specs):
    normalized = text.replace('\r\n', '\n')
    clean = normalized.replace(INCLUDE, '')
    for _, _, _, adapter, _ in specs:
        clean = clean.replace(adapter, '')
    result = clean
    for function, digest, target, adapter, replacement in specs:
        matches = list(re.finditer(r'^void ' + function + r'\([^\n]*\) \{\n.*?^}', result, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError(function + ': generated body changed')
        original = matches[0][0]
        if original.count(target) != 1:
            raise ValueError(function + ': combat target changed')
        body = original.replace(target, replacement, 1)
        result = result.replace(original, body, 1)
    if result.count(INCLUDE_ANCHOR) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(INCLUDE_ANCHOR, INCLUDE_ANCHOR + INCLUDE, 1)
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified offline Octoling 4v4 combat adapter')
    return result


def patch_code_346(text):
    return _patch_functions(text, [
        (PLAYER_GET_FUNCTION, PLAYER_GET_DIGEST, PLAYER_GET_TARGET, PLAYER_GET_ADAPTER, PLAYER_GET_REPLACEMENT),
    ])


def patch_code_368(text):
    return _patch_functions(text, [
        (INIT_SPAWN_FUNCTION, INIT_SPAWN_DIGEST, INIT_SPAWN_TARGET, INIT_SPAWN_ADAPTER, INIT_SPAWN_REPLACEMENT),
        (RESPAWN_FUNCTION, RESPAWN_DIGEST, RESPAWN_TARGET, RESPAWN_ADAPTER, RESPAWN_REPLACEMENT),
    ])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=('code_346', 'code_368'))
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    patcher = patch_code_346 if args.target == 'code_346' else patch_code_368
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patcher(args.source.read_text()))
