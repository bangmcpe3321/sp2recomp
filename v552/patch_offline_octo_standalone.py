"""Opt-in standalone Octoling match entry poll in a private USA v5.5.2 code_539 copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = 'main_019F42F0'
DIGEST = '19e3db964a4450f76f2598f6047909803661943073d0d6220d3cdc106d881824'
INCLUDE = '#include <nx/offline_octo_standalone.h>\n'
ADAPTER = (
    '    nx::offline_octo_standalone_poll('
    'c, main_000E24D0, main_000ACDF0, main_01980078, main_0197FE88);\n'
)


def patch_text(text):
    normalized = text.replace('\r\n', '\n')
    clean = normalized.replace(ADAPTER, '').replace(INCLUDE, '')
    matches = list(re.finditer(r'^void ' + FUNCTION + r'\([^\n]*\) \{\n.*?^}\n', clean, re.M | re.S))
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
    if normalized != clean and normalized != result:
        raise ValueError('Partial or modified offline Octoling standalone adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    with args.destination.open('x', newline='\n') as stream:
        stream.write(patch_text(args.source.read_text()))
