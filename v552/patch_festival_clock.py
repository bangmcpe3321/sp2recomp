"""Prepare a private USA v5.5.2 festival clock adapter; never edit shared input.

Only timestamp calculation/update call sites can accept the explicit guest clock.
Original calls still execute. Network status, clock-manager state, event-data
validation and server authorization are not changed. No match/bot implementation.
"""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/festival_clock.h>\n'
ADAPTER = ' if (nx::guest_festival_clock_enabled()) c.x[0] = 1; /* local-festival-clock */'
FUNCTIONS = {
    'main_00324388': 'd29604b2c703aae2c36d630d76659ce2f909f39b2ff2ac283872209ed4235f20',
    'main_0032704C': '972363825f8c7922a845fcda68ccadd10fd48b398950f2ecebc0f7636e1ac8af',
}


def patch_text(text):
    clean = text.replace(INCLUDE, '').replace(ADAPTER, '')
    result = clean
    for name, digest in FUNCTIONS.items():
        matches = list(re.finditer(r'^void ' + name + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError(name + ': generated body changed')
        body = matches[0][0]
        anchor = 'main_000A5F38(c);'
        if anchor not in body:
            raise ValueError(name + ': readiness call missing')
        replacement = anchor + ADAPTER
        result = result.replace(body, body.replace(anchor, replacement), 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    # Reconstruct exactly when rerunning; reject edited/partial adapters.
    if text != clean and text != result:
        raise ValueError('Partial or modified festival clock adapter')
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
