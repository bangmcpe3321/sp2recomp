"""Route verified USA v5.5.2 festival loading to explicit local delivery.

The local parent callback loads festival resources, validates them, computes the
phase and returns to sleep. It never enters online schedule/session states or
changes network/account results. Apply to private generated copies only.
"""
import argparse
import hashlib
from pathlib import Path
import re

INCLUDE = '#include <nx/local_festival.h>\n'
ADAPTER = '    if (nx::local_festival_read(c)) return; // local-festival-file\n'
FUNCTION = 'main_00327E00'
DIGEST = 'e8d438b7f2a0167ec6237ecde690b35939516013459a2df68c12e4467e2bf583'
ENTRY_FUNCTION = 'main_0142B3FC'
ENTRY_DIGEST = 'a0427708eb534fa75bc2b50fb72431dd0634bcf0d7d0fc589a89c2e7c40fde51'
ENTRY_ADAPTER = '''    if (nx::local_festival_enabled()) { // local-festival-entry
        const nx::CPU saved = c;
        const uint64_t parent = c.x[0];
        const uint64_t manager_slot = nx::ld<uint64_t>(NXB + 0x2cfd5e8ull);
        const uint64_t manager = manager_slot ? nx::ld<uint64_t>(manager_slot) : 0;
        const uint64_t festival = manager ? nx::ld<uint64_t>(manager + 0x38) : 0;
        if (!parent || !festival || !nx::ld<uint64_t>(parent + 0x60) ||
            !nx::ld<uint64_t>(festival + 0x2d58) || !nx::ld<uint64_t>(festival + 0x2d90) ||
            !nx::ld<uint64_t>(festival + 0x2d98))
            throw std::runtime_error("Local festival owner/resources are not constructed");
        static thread_local bool loading = false;
        if (loading) throw std::runtime_error("Reentrant local festival loading");
        loading = true;
        try {
            c.x[0] = festival;
            main_00324ABC(c);
            const bool loaded = (c.x[0] & 1) != 0;
            bool valid = false;
            if (loaded) {
                c.x[0] = festival; main_00326E60(c);
                c.x[0] = festival; main_0032704C(c);
                c.x[0] = festival; main_0032420C(c);
                valid = (c.x[0] & 1) != 0;
            }
            nx::log("festival local: load=%u valid=%u; returning to sleep, no online session", unsigned(loaded), unsigned(valid));
        } catch (...) {
            loading = false;
            c = saved;
            throw;
        }
        loading = false;
        c = saved;
        c.x[0] = parent;
        c.x[1] = 0;
        main_019F8578(c);
        return;
    } // local-festival-entry-end
'''
ENTRY_INCLUDE = '#include <nx/runtime.h>\n#include <stdexcept>\n'
LIST_FUNCTION = 'main_00328028'
LIST_DIGEST = '08314958a18b44d59f520d949f302b4cb516817ea82adf6eddd5187f67170453'
LIST_ANCHOR = '    { uint64_t a = c.x[20]; nx::st<uint32_t>(a, uint32_t(0u)); } // str wzr, [x20]\n'
LIST_ADAPTER = '''    if (nx::local_festival_list(c, c.x[20], nx::ld<uint64_t>(c.x[31] + 0x40),
            nx::ld<uint64_t>(NXB + 0x2cfd3a8ull) + 0x10)) goto L_32850C; // local-festival-directory
'''


def patch_text(text):
    entry = bool(re.search(r'^void ' + ENTRY_FUNCTION + r'\(', text, re.M))
    function, digest, adapter = (ENTRY_FUNCTION, ENTRY_DIGEST, ENTRY_ADAPTER) if entry else (FUNCTION, DIGEST, ADAPTER)
    include = INCLUDE + ENTRY_INCLUDE if entry else INCLUDE
    clean = text.replace(include, '').replace(adapter, '')
    if not entry:
        clean = clean.replace(LIST_ADAPTER, '')
    matches = list(re.finditer(r'^void ' + function + r'\(.*?^}\n', clean, re.M | re.S))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
        raise ValueError(function + ': generated body changed')
    body = matches[0][0]
    patched = body.replace('\n', '\n' + adapter, 1)
    result = clean.replace(body, patched, 1)
    if not entry:
        listing = list(re.finditer(r'^void ' + LIST_FUNCTION + r'\(.*?^}\n', clean, re.M | re.S))
        if len(listing) != 1 or hashlib.sha256(listing[0][0].encode()).hexdigest() != LIST_DIGEST:
            raise ValueError(LIST_FUNCTION + ': generated body changed')
        body = listing[0][0]
        if body.count(LIST_ANCHOR) != 1:
            raise ValueError('Directory reset anchor changed')
        result = result.replace(body, body.replace(LIST_ANCHOR, LIST_ANCHOR + LIST_ADAPTER, 1), 1)
    anchor = '#include "funcs.h"\n'
    if result.count(anchor) != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace(anchor, anchor + include, 1)
    if text != clean and text != result:
        raise ValueError('Partial or modified local festival adapter')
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
