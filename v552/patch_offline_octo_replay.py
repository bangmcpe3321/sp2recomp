"""Consume explicit replay requests at the original mission result-exit scene request."""
import argparse
import hashlib
from pathlib import Path
import re

NAME = '00F11E8C'
DIGEST = 'c25562dae455c229a513db733833dbe291f183ad1e0e48500e0407792f10988a'
INCLUDE = '#include <nx/offline_octo_replay.h>\n'
ENTRY = '    const uint64_t offline_octo_replay_owner = c.x[0];\n'
ANCHOR = '    c.x[30] = NXB + 0xf11fdcull; main_019F3F88(c); // bl #0x19f3f88\n'
ADAPTER = ('    c.x[30] = NXB + 0xf11fdcull;\n'
           '    if (!nx::offline_octo_replay_exit(c, offline_octo_replay_owner, '
           'main_000E24D0, main_01980078, main_0197FE88)) main_019F3F88(c);\n')


def patch_text(text):
    clean = text.replace(INCLUDE, '').replace(ENTRY, '').replace(ADAPTER, ANCHOR)
    matches = list(re.finditer(r'^void main_' + NAME + r'\(.*?^}\n', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError('Original mission update changed')
    body = matches[0][0]
    opening = body.index('\n') + 1
    if body.count(ANCHOR) != 1:
        raise ValueError('Original result-exit scene request changed')
    changed = (body[:opening] + ENTRY + body[opening:]).replace(ANCHOR, ADAPTER, 1)
    result = clean.replace(body, changed, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial, duplicate or modified replay adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
