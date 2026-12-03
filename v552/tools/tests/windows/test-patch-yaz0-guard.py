"""Verify two-file preflight, rollback, idempotence, and anchor matching in patch_yaz0_guard.py."""
from pathlib import Path
import shutil
import sys
import tempfile

V552_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(V552_ROOT))
import patch_yaz0_guard  # noqa: E402


def main():
    exefs = Path('/mnt/d/nintendo/hactool-1.4.0-win/s2_update_v552/exefs')
    gen_src = Path('/home/hexa/sp2port-v552/gen/main')
    if not (exefs / 'main').exists() or not (gen_src / 'code_529.cpp').exists():
        print('SKIP: local NSO or generated files not present')
        return

    orig529 = (gen_src / 'code_529.cpp').read_text(encoding='utf-8')
    orig553 = (gen_src / 'code_553.cpp').read_text(encoding='utf-8')

    with tempfile.TemporaryDirectory(prefix='yaz0-hook-test-') as tmp:
        root = Path(tmp)
        gen = root / 'gen/main'
        gen.mkdir(parents=True)
        p529 = gen / 'code_529.cpp'
        p553 = gen / 'code_553.cpp'

        # 1. Broken second-file anchor must NOT modify code_529.cpp on disk.
        p529.write_text(orig529, encoding='utf-8')
        p553.write_text(orig553.replace('mov w22, #-1', 'mov w22, #-99'), encoding='utf-8')
        try:
            patch_yaz0_guard.apply(root=root, exefs=exefs)
            raise AssertionError('Expected ValueError for changed code_553 anchor')
        except ValueError:
            pass
        assert p529.read_text(encoding='utf-8') == orig529, 'code_529.cpp was modified despite second-file failure'

        # 2. Broken first-file anchor must NOT modify code_553.cpp on disk.
        p529.write_text(orig529.replace('main_019F742C(c);', 'main_019F742C_bad(c);'), encoding='utf-8')
        p553.write_text(orig553, encoding='utf-8')
        try:
            patch_yaz0_guard.apply(root=root, exefs=exefs)
            raise AssertionError('Expected ValueError for changed code_529 anchor')
        except ValueError:
            pass
        assert p553.read_text(encoding='utf-8') == orig553, 'code_553.cpp was modified despite first-file failure'

        # 3. Write failure on second file must roll back first file cleanly.
        p529.write_text(orig529, encoding='utf-8')
        p553.write_text(orig553, encoding='utf-8')
        real_write = patch_yaz0_guard._atomic_write
        calls = {'count': 0}

        def fail_second(path, content):
            calls['count'] += 1
            if calls['count'] == 2:
                raise OSError('simulated write failure on second file')
            return real_write(path, content)

        patch_yaz0_guard._atomic_write = fail_second
        try:
            patch_yaz0_guard.apply(root=root, exefs=exefs)
            raise AssertionError('Expected OSError on second file write')
        except OSError:
            pass
        finally:
            patch_yaz0_guard._atomic_write = real_write
        assert p529.read_text(encoding='utf-8') == orig529, 'code_529.cpp was not rolled back after second-file write error'
        assert p553.read_text(encoding='utf-8') == orig553, 'code_553.cpp should remain original'

        # 4. Valid apply patches both files, is idempotent, and matches yaz0-guard-test.cpp wrapper copy.
        p529.write_text(orig529, encoding='utf-8')
        p553.write_text(orig553, encoding='utf-8')
        patch_yaz0_guard.apply(root=root, exefs=exefs)
        patched529 = p529.read_text(encoding='utf-8')
        patched553 = p553.read_text(encoding='utf-8')
        assert patched529 != orig529 and patched553 != orig553
        patch_yaz0_guard.apply(root=root, exefs=exefs)
        assert p529.read_text(encoding='utf-8') == patched529
        assert p553.read_text(encoding='utf-8') == patched553

        # Verify yaz0-guard-test.cpp's embedded main_01AA7FA0 matches the real patched function body.
        test_cpp = (V552_ROOT / 'tools/tests/windows/yaz0-guard-test.cpp').read_text(encoding='utf-8')
        b0, e0, patched_fn = patch_yaz0_guard._function_span(patched553, 'main_01AA7FA0')
        patched_lines = [l.rstrip() for l in patched_fn.splitlines()[1:-1]]
        for line in patched_lines:
            assert line in test_cpp, f'Test wrapper diverged from patched main_01AA7FA0 at: {line}'

    print('PASS: patch_yaz0_guard preflight, rollback, idempotence, and test wrapper parity')


if __name__ == '__main__':
    main()
