"""Opt-in Octoling splat/kill observation in a private USA v5.5.2 code_368 copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_011D4BEC'
DIGEST = '9c6a3005a48817a511901f028876729198d1a3339c98ac51ffbdac3471e0c33b'
INCLUDE = '#include <nx/offline_octo_rounds.h>\n'
ADAPTER = (
    '    if (nx::offline_octo_lifecycle_selected(c, main_000E24D0))\n'
    '        nx::offline_octo_kill_record(c.x[0], uint32_t(c.x[1]), uint32_t(c.x[2]));\n'
)


def patch_text(text):
    clean = text.replace(ADAPTER, '').replace(INCLUDE, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\([^\n]*\) \{\n.*?^}', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != DIGEST:
        raise ValueError(FUNCTION + ': generated body changed')
    original = matches[0][0]
    header = re.match(r'^void ' + FUNCTION + r'\([^\n]*\) \{\n', original)
    if not header:
        raise ValueError(FUNCTION + ': entry header changed')
    body = header[0] + ADAPTER + original[len(header[0]):]
    result = clean.replace(original, body, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    if INCLUDE not in result:
        result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified offline Octoling kill adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
