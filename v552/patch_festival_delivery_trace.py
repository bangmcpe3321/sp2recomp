"""Add bounded observation to private generated copies; never change readiness.

Accepts original code_000.cpp/code_418.cpp or original/phase-adapted code_055.cpp. Exact bodies
are pinned before instrumentation; partial or modified probes are rejected.
"""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/festival_delivery_trace.h>\n'
PROBES = {
    'main_00006198': ('2e7e3ec1c6d2ca533ba6032555feef63d7b5060fba33dbd1381e386c0226e586', (
        ('main_000E23A0(c);', 'c.x[0]', '00006198'),
        ('main_000E235C(c);', 'c.x[0]', '000061D8'),
        ('main_01B06E10(c);', 'c.x[0]', '00006204'),
    )),
    'main_00328FC8': ('aa823f04c878136467aec9149c3509568f6ddaa80f0d01e67889e195647e9a07', (
        ('{', 'c.x[0]', '00328FC8'),
        ('main_000069E4(c);', 'c.x[0]', '00329000'),
        ('main_0000658C(c);', 'c.x[0]', '003291A0'),
    )),
    'main_00329314': ('45c1374a19c81f5c1821afae6e0278aa2e0f53cbaa73f7af12c7596c3fc7d14e', (
        ('{', 'c.x[0]', '00329314'),
        ('main_00324ABC(c);', 'c.x[0]', '00329340'),
    )),
    'main_00328AF0': ('a709c0f7873ef9a5ff3447e80ca812f5332522f35b6c5264cbad8d6f49c2489e', (
        ('{', 'c.x[0]', '00328AF0'),
    )),
    'main_00329FA0': ('94649131091a757611d675d9b71742bb298c1d009f3aff139af07bdc20cebfcb', (
        ('{', 'c.x[0]', '00329FA0'),
    )),
    'main_00328F88': ('597e1b48c2d818e03b450117467eaff787174734b2aaf6f6265ca53a94daf3cb', (
        ('{', 'c.x[0]', '00328F88'),
        ('main_00327D60(c);', 'c.x[0]', '00328F98'),
        ('main_019F8578(c);', 'c.x[1]', '00328FB8'),
    )),
    'main_0142B01C': ('b0788e08b90b01f9257c59e8effcf98d6f3509e001f6130fcb1431f533f531f7', (
        ('{', 'c.x[0]', '0142B01C'),
    )),
    'main_0142B760': ('56bcd245c3eea673d15784860a6064c4b78ac02b2d82c938e126c275ae2c0fbf', (
        ('{', 'c.x[0]', '0142B760'),
    )),
    'main_0142B8BC': ('7a5780e7148c446f1bfcffd030d8b02f8ad73bc7b859deabe2d3bc941e5e9a14', (
        ('{', 'c.x[0]', '0142B8BC'),
    )),
    'main_0142B8C0': ('2e68e77ad3d0a1482ea684b433507191024d6f2cb514356455d13891dbc0b09e', (
        ('// ldr w8, [x0, #0x10]', 'c.x[8]', '0142B8C0'),
    )),
}


def statement(value, site):
    return f' nx::festival_delivery_trace<0x{site}>({value}); /* festival-delivery-trace */'


def patch_text(text):
    clean = text.replace(INCLUDE, '')
    for _, probes in PROBES.values():
        for _, value, site in probes:
            clean = clean.replace(statement(value, site), '')
    if 'void main_00006198(' in clean:
        names = ('main_00006198',)
    elif 'void main_0142B01C(' in clean:
        names = tuple(name for name in PROBES if name.startswith('main_0142'))
    else:
        names = tuple(name for name in PROBES if name.startswith('main_0032'))
    result = clean
    for name in names:
        digest, probes = PROBES[name]
        matches = list(re.finditer(r'^void ' + name + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError(name + ': generated body changed')
        body = matches[0][0]
        adapted = body
        for anchor, value, site in probes:
            if anchor not in adapted:
                raise ValueError(name + ': probe anchor missing')
            # A comment anchor must insert before the comment, not inside it.
            replacement = (statement(value, site) + anchor) if anchor.startswith('//') else (anchor + statement(value, site))
            adapted = adapted.replace(anchor, replacement, 1 if anchor == '{' else -1)
        result = result.replace(body, adapted, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified delivery trace')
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
