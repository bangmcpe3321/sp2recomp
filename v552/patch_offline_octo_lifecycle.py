"""Observe successful returns of original mission callbacks in a private code_311 copy."""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/offline_octo_lifecycle.h>\n'
FUNCTIONS = {
    '00F0B1EC': ('ProgressEntry', '8d998c04015f1751584e155f5c60d2db1381e9f96b480115e580929444b27666'),
    '00F0AD98': ('GoalEntry', '073a12b9243f6e8609897aa0e2027c1eccdcfed2ed7b9e6fad65b0cbef76dd96'),
    '00F0C198': ('DeathEntry', 'a99a747b2b500fa01f2345bc8369ca8ea551ab05ea8a05a3c81057a0f826218f'),
    '00F0C408': ('FallEntry', '01a748290c8b68477e89e94f56a5c6be684a4266359155847121d6e6ed504341'),
    '00F0C760': ('RespawnEntry', '6e71c826bd2ba9c926ff05fb50ecb85e503bc708ec0f582ba41aad4d953368c4'),
}


def adapter(event):
    return ('    const nx::OfflineOctoCallbackScope offline_octo_scope(\n'
            '        nx::offline_octo_lifecycle_selected(c, main_000E24D0), c.x[0],\n'
            '        nx::OfflineOctoCallback::' + event + ');\n')


def patch_text(text):
    clean = text.replace(INCLUDE, '')
    for event, digest in FUNCTIONS.values():
        clean = clean.replace(adapter(event), '')
    result = clean
    for name, (event, digest) in FUNCTIONS.items():
        matches = list(re.finditer(r'^void main_' + name + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError('Original mission callback changed: ' + name)
        original = matches[0][0]
        opening = original.index('\n') + 1
        result = result.replace(original, original[:opening] + adapter(event) + original[opening:], 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial, duplicate or modified lifecycle observation')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    result = patch_text(args.source.read_text())
    with args.destination.open('x', newline='\n') as stream:
        stream.write(result)
