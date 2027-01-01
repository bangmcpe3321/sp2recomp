"""Track original Octo mission attempts in private generated units; never request a transition."""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/offline_octo_rounds.h>\n'
FUNCTIONS = {
    'code_311.cpp': {
        '00F080AC': ('Constructed', 'df7808296cd7cc89fe053604d9dcf98c89dfff4ab958afbe7b16fb970f6e518b'),
        '00F0B1EC': ('Progress', '8d998c04015f1751584e155f5c60d2db1381e9f96b480115e580929444b27666'),
        '00F0AD98': ('Goal', '073a12b9243f6e8609897aa0e2027c1eccdcfed2ed7b9e6fad65b0cbef76dd96'),
        '00F0C198': ('Death', 'a99a747b2b500fa01f2345bc8369ca8ea551ab05ea8a05a3c81057a0f826218f'),
        '00F0C408': ('Fall', '01a748290c8b68477e89e94f56a5c6be684a4266359155847121d6e6ed504341'),
        '00F0C760': ('Respawn', '6e71c826bd2ba9c926ff05fb50ecb85e503bc708ec0f582ba41aad4d953368c4'),
        '00F0CA9C': ('ContinueMenu', '9443a27c425800f533380e7b886d668789d2fc43782a088f5f0ae52cdffe3d3f'),
        '00F0D014': ('GameOverMenu', 'c6f92a8563b834b6469a3a62999a766d5f474732b169bd63f43aff62d3845362'),
    },
    'code_312.cpp': {
        '00F134BC': ('RetryRequested', '6ca0a178e9c6877161ad0bfbb2bc2ac293abc20e31d858b3e7ce68d3c93e3e08'),
        '00F188C4': ('Destroyed', '048dd474f29739c3b147f499c6a94f5dea8d3f5560dd3708df02291f61bc0f24'),
        '00F18954': ('Destroyed', '969eb130050126593715057178cd4cccfeb423f9b7155725853492f326f52002'),
        '00F11258': ('ResultWritten', 'c8fe6b0b8d4b8b9d28d4cc738ba634e5520e2cebdebd8c49c0528c798e0297ec'),
    },
}
RESULT_ANCHOR = '    c.x[30] = NXB + 0xf1156cull; main_019F81F4(c); // bl #0x19f81f4\n'
RESULT_ENTRY = '''    const bool offline_octo_result_selected = nx::offline_octo_lifecycle_selected(c, main_000E24D0);
    const uint64_t offline_octo_result_owner = c.x[0];
    const int32_t offline_octo_result_kind = int32_t(uint32_t(c.x[1]));
'''
RESULT_NOTICE = '''    if (offline_octo_result_selected)
        nx::offline_octo_round_record(offline_octo_result_owner, nx::OfflineOctoRoundEvent::ResultWritten, offline_octo_result_kind);
'''


def adapter(event):
    if event == 'ResultWritten':
        return RESULT_ENTRY
    selected = ('nx::offline_octo_lifecycle_requested()' if event in ('Constructed', 'Destroyed')
                else 'nx::offline_octo_lifecycle_selected(c, main_000E24D0)')
    return ('    const nx::OfflineOctoRoundScope offline_octo_round_scope(\n'
            '        ' + selected + ', c.x[0], nx::OfflineOctoRoundEvent::' + event + ');\n')


def patch_text(text, filename):
    functions = FUNCTIONS[filename]
    clean = text.replace(INCLUDE, '').replace(RESULT_NOTICE, '')
    for event, digest in functions.values():
        clean = clean.replace(adapter(event), '')
    result = clean
    for name, (event, digest) in functions.items():
        matches = list(re.finditer(r'^void main_' + name + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
            raise ValueError('Original mission body changed: ' + name)
        original = matches[0][0]
        opening = original.index('\n') + 1
        changed = original[:opening] + adapter(event) + original[opening:]
        if event == 'ResultWritten':
            if changed.count(RESULT_ANCHOR) != 1:
                raise ValueError('Original result finalizer site changed')
            changed = changed.replace(RESULT_ANCHOR, RESULT_ANCHOR + RESULT_NOTICE, 1)
        result = result.replace(original, changed, 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial, duplicate or modified round adapter')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    result = patch_text(args.source.read_text(), args.source.name)
    with args.destination.open('x', newline='\n') as stream:
        stream.write(result)
