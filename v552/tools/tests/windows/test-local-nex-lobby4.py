"""Verify patch_local_nex_lobby4.py SHA pin, idempotency, and drift rejection (native Windows)."""
import importlib.util
from pathlib import Path
import tempfile

ROOT = Path(__file__).resolve().parents[4]
PATCHER_PATH = ROOT / 'v552/patch_local_nex_lobby4.py'
STOCK_CODE_425 = Path(r'D:\nintendo\sp2-win-build\gen\main\code_425.cpp')
spec = importlib.util.spec_from_file_location('patch_local_nex_lobby4', PATCHER_PATH)
patcher = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patcher)


def expect_value_error(label, text):
    try:
        patcher.patch_text(text)
    except ValueError:
        return
    raise AssertionError(f'{label}: expected ValueError')


def main():
    stock = STOCK_CODE_425.read_text(encoding='utf-8')

    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / 'code_425.cpp'
        dst = Path(tmp) / 'code_425_patched.cpp'
        src.write_text(stock, encoding='utf-8', newline='\n')

        # 1. Patch stock copy
        patched = patcher.patch_text(src.read_text(encoding='utf-8'))
        assert patcher.DECL in patched
        assert patcher.ADAPTER in patched
        assert patched.count(patcher.ADAPTER) == 1
        assert patched.count(patcher.DECL) == 1
        dst.write_text(patched, encoding='utf-8', newline='\n')

        # 2. Idempotency
        patched_again = patcher.patch_text(dst.read_text(encoding='utf-8'))
        assert patched_again == patched, 'patch_text is not idempotent'

        # 3. SHA drift rejection
        drifted_sha = stock.replace(
            'void main_014ABC88(nx::CPU& NX_RESTRICT c) {\n',
            'void main_014ABC88(nx::CPU& NX_RESTRICT c) {\n    // drift\n',
            1,
        )
        expect_value_error('SHA drift', drifted_sha)

        # 4. Target drift rejection
        drifted_target = stock.replace(patcher.TARGET, '    // missing call\n', 1)
        expect_value_error('target drift', drifted_target)

        # 5. Partial patch rejection (only ADAPTER present)
        partial_adapter = stock.replace(
            patcher.TARGET,
            patcher.TARGET + patcher.ADAPTER,
            1,
        )
        expect_value_error('partial patch (adapter only)', partial_adapter)

        # 6. Partial patch rejection (only DECL present)
        partial_decl = stock.replace('#include "funcs.h"\n', '#include "funcs.h"\n' + patcher.DECL, 1)
        expect_value_error('partial patch (decl only)', partial_decl)

    print('PASS: test-local-nex-lobby4')


if __name__ == '__main__':
    main()
