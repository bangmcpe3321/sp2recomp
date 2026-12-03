"""Keep the v5.5.2 Yaz0 entry diagnostic and pre-write bounds guard across regeneration."""
import hashlib
import os
from pathlib import Path
import tempfile

from prepare import EXEFS, MAIN_BUILD

ROOT = Path(__file__).resolve().parent
NSO_SHA256 = 'fa0d9738e319a1fb02280118e243e007394651515a18fb6d3cd0d40af312916d'
INCLUDE = '#include <nx/yaz0_guard.h>\n'
MARKER = 'PATCH-YAZ0-GUARD:'

ASSET_ANCHOR = '    c.x[30] = NXB + 0x1975f6cull; main_019F742C(c); // bl #0x19f742c\n'
ASSET_HOOK = '    nx::yaz0_note_asset(c.x[25], c.x[23], uint32_t(c.x[24])); // PATCH-YAZ0-GUARD: main+1975f68\n'

WRAPPER_EDITS = (
    ('    { uint64_t a = c.x[31] + 0xffffffffffffffd0ull; nx::st<uint64_t>(a, uint64_t(c.x[22])); nx::st<uint64_t>(a + 8, uint64_t(c.x[21])); c.x[31] = a; } // stp x22, x21, [sp, #-0x30]!\n',
     '    nx::Yaz0CallContext yaz0_ctx_ = nx::yaz0_enter(c); // PATCH-YAZ0-GUARD: main+1aa7fa0\n'
     '    { uint64_t a = c.x[31] + 0xffffffffffffffd0ull; nx::st<uint64_t>(a, uint64_t(c.x[22])); nx::st<uint64_t>(a + 8, uint64_t(c.x[21])); c.x[31] = a; } // stp x22, x21, [sp, #-0x30]!\n'),
    ('    c.x[22] = uint32_t(0xfffffffeull); // mov w22, #-2\n',
     '    nx::yaz0_report_header_error(yaz0_ctx_, -2); // PATCH-YAZ0-GUARD: main+1aa8008\n'
     '    c.x[22] = uint32_t(0xfffffffeull); // mov w22, #-2\n'),
    ('    c.x[22] = uint32_t(0xffffffffull); // mov w22, #-1\n',
     '    nx::yaz0_report_header_error(yaz0_ctx_, -1); // PATCH-YAZ0-GUARD: main+1aa8010\n'
     '    c.x[22] = uint32_t(0xffffffffull); // mov w22, #-1\n'),
    ('    c.x[30] = NXB + 0x1aa8024ull; main_01AA9E5C(c); // bl #0x1aa9e5c\n',
     '    c.x[30] = NXB + 0x1aa8024ull; nx::yaz0_guarded_decode(c, yaz0_ctx_, main_01AA9E5C); // PATCH-YAZ0-GUARD: main+1aa8020\n'),
)


def verify_source(raw):
    if raw[0x40:0x60].hex() != MAIN_BUILD or hashlib.sha256(raw).hexdigest() != NSO_SHA256:
        raise ValueError('Yaz0 guard hooks require the verified USA v5.5.2 main NSO')


def _function_span(text, function):
    begin = text.index(f'void {function}(')
    end = text.find('\nvoid ', begin + 1)
    if end == -1:
        end = len(text)
    return begin, end, text[begin:end]


def _ensure_include(text):
    if text.count(INCLUDE) == 1:
        return text
    if text.count('#include "funcs.h"\n') != 1:
        raise ValueError('Generated include anchor changed')
    return text.replace('#include "funcs.h"\n', '#include "funcs.h"\n' + INCLUDE, 1)


def patch_asset_note(text):
    begin, end, body = _function_span(text, 'main_01975DB0')
    markers = body.count(MARKER)
    if markers not in (0, 1) or text.count(INCLUDE) != bool(markers):
        raise ValueError('Partial or duplicate Yaz0 asset-note patch')
    if body.count(ASSET_ANCHOR) != 1:
        raise ValueError('main_01975DB0: generated instruction anchor changed')
    if markers:
        if body.count(ASSET_HOOK + ASSET_ANCHOR) != 1:
            raise ValueError('main_01975DB0: Yaz0 asset-note hook moved or changed')
        return text
    body = body.replace(ASSET_ANCHOR, ASSET_HOOK + ASSET_ANCHOR, 1)
    return _ensure_include(text[:begin] + body + text[end:])


def patch_wrapper(text):
    begin, end, body = _function_span(text, 'main_01AA7FA0')
    markers = body.count(MARKER)
    if markers not in (0, len(WRAPPER_EDITS)) or text.count(INCLUDE) != bool(markers):
        raise ValueError('Partial or duplicate Yaz0 wrapper patch')
    if markers:
        for _, replacement in WRAPPER_EDITS:
            if body.count(replacement) != 1:
                raise ValueError('main_01AA7FA0: Yaz0 wrapper hook moved or changed')
        return text
    for old, new in WRAPPER_EDITS:
        if body.count(old) != 1:
            raise ValueError(f'main_01AA7FA0: generated anchor missing: {old.strip()}')
        body = body.replace(old, new, 1)
    return _ensure_include(text[:begin] + body + text[end:])


def _atomic_write(path, content):
    fd, tmp_name = tempfile.mkstemp(prefix=path.name + '.', suffix='.tmp', dir=str(path.parent))
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='\n') as handle:
            handle.write(content)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp_path, path)
    except Exception:
        tmp_path.unlink(missing_ok=True)
        raise


def apply(root=ROOT, exefs=EXEFS):
    verify_source((Path(exefs) / 'main').read_bytes())
    p529 = Path(root) / 'gen/main/code_529.cpp'
    p553 = Path(root) / 'gen/main/code_553.cpp'

    # Preflight both files completely in memory before modifying either file on disk.
    before529 = p529.read_text(encoding='utf-8')
    before553 = p553.read_text(encoding='utf-8')
    after529 = patch_asset_note(before529)
    after553 = patch_wrapper(before553)

    pending = []
    if before529 != after529:
        pending.append((p529, before529, after529))
    if before553 != after553:
        pending.append((p553, before553, after553))
    if not pending:
        return

    written = []
    try:
        for path, before, after in pending:
            _atomic_write(path, after)
            written.append((path, before))
    except Exception as error:
        for path, before in reversed(written):
            try:
                _atomic_write(path, before)
            except Exception as rollback_error:
                raise RuntimeError(
                    f'Yaz0 hook write failed ({error}) and rollback failed for {path}: {rollback_error}'
                ) from error
        raise
    print('Applied verified v5.5.2 Yaz0 diagnostic and bounds guard hooks', flush=True)


if __name__ == '__main__':
    apply()
