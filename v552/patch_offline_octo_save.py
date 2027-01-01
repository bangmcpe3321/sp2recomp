"""Observe Octo mission save requests and CommitSaveData results in private units."""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/offline_octo_rounds.h>\n'
REQUEST_FN = '00F16300'
REQUEST_DIGEST = '600ea472e1738068cd60b3da1f30c40b7d92ac3c718ed55b980e9230b06ddcae'
REQUEST_ENTRY = (
    '    const bool offline_octo_save_selected = nx::offline_octo_lifecycle_selected(c, main_000E24D0);\n'
    '    const uint64_t offline_octo_save_owner = c.x[0];\n'
)
REQUEST_ANCHOR = '    c.x[30] = NXB + 0xf16598ull; main_0197D2F4(c); // bl #0x197d2f4\n'
REQUEST_NOTICE = (
    '    if (offline_octo_save_selected)\n'
    '        nx::offline_octo_save_requested(offline_octo_save_owner, (c.x[0] & 1) != 0);\n'
)
COMMIT_FN = '0170D0D4'
COMMIT_DIGEST = 'ee16bf2a54687ffc2a6016a31ff2f418b913c1a610b4b22e478d5248a8d7ddf4'
COMMIT_ANCHOR = '    c.x[30] = NXB + 0x170d0fcull; main_01B08880(c); // bl #0x1b08880\n'
COMMIT_NOTICE = (
    '    if (nx::offline_octo_lifecycle_requested())\n'
    '        nx::offline_octo_save_committed(reinterpret_cast<const char*>(nx::ld<uint64_t>(c.x[19] + 0x8ull)), uint32_t(c.x[0]));\n'
)


def patch_text(text, filename):
    if filename == 'code_312.cpp':
        clean = text.replace(REQUEST_ENTRY, '').replace(REQUEST_NOTICE, '')
        matches = list(re.finditer(r'^void main_' + REQUEST_FN + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != REQUEST_DIGEST:
            raise ValueError('Original mission save-request body changed: ' + REQUEST_FN)
        original = matches[0][0]
        opening = original.index('\n') + 1
        if original.count(REQUEST_ANCHOR) != 1:
            raise ValueError('Original mission save-request site changed')
        changed = (original[:opening] + REQUEST_ENTRY + original[opening:]).replace(
            REQUEST_ANCHOR, REQUEST_ANCHOR + REQUEST_NOTICE, 1)
        result = clean.replace(original, changed, 1)
        if INCLUDE not in result:
            anchor = '#include "funcs.h"\n'
            if result.count(anchor) != 1:
                raise ValueError('Generated include anchor changed')
            result = result.replace(anchor, anchor + INCLUDE, 1)
        if text != clean and text != result:
            raise ValueError('Partial, duplicate or modified save-request adapter')
        return result
    if filename == 'code_477.cpp':
        clean = text.replace(INCLUDE, '').replace(COMMIT_NOTICE, '')
        matches = list(re.finditer(r'^void main_' + COMMIT_FN + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != COMMIT_DIGEST:
            raise ValueError('Original save-commit body changed: ' + COMMIT_FN)
        original = matches[0][0]
        if original.count(COMMIT_ANCHOR) != 1:
            raise ValueError('Original save-commit site changed')
        changed = original.replace(COMMIT_ANCHOR, COMMIT_ANCHOR + COMMIT_NOTICE, 1)
        result = clean.replace(original, changed, 1)
        anchor = '#include "funcs.h"\n'
        if result.count(anchor) != 1:
            raise ValueError('Generated include anchor changed')
        result = result.replace(anchor, anchor + INCLUDE, 1)
        if text != clean and text != result:
            raise ValueError('Partial, duplicate or modified save-commit adapter')
        return result
    raise ValueError('Unsupported file: ' + filename)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    result = patch_text(args.source.read_text(), args.source.name)
    with args.destination.open('x', newline='\n') as stream:
        stream.write(result)
