"""Verify patch_local_nex_lobby.py SHA pin, idempotency, and drift rejection."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
PATCHER_PATH = ROOT / 'v552/patch_local_nex_lobby.py'
spec = importlib.util.spec_from_file_location('patch_local_nex_lobby', PATCHER_PATH)
patcher = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patcher)


def read_stock_code_422():
    res = subprocess.run(
        ['wsl.exe', 'cat', '/home/hexa/sp2port-v552/gen/main/code_422.cpp'],
        capture_output=True, text=True, check=True,
    )
    return res.stdout


def expect_value_error(label, text):
    try:
        patcher.patch_text(text)
    except ValueError:
        return
    raise AssertionError(f'{label}: expected ValueError')


def main():
    stock = read_stock_code_422()

    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / 'code_422.cpp'
        dst = Path(tmp) / 'code_422_patched.cpp'
        src.write_text(stock, encoding='utf-8', newline='\n')

        # 1. Patch stock copy
        patched = patcher.patch_text(src.read_text(encoding='utf-8'))
        assert patcher.DECL in patched
        assert patcher.ADAPTER_83 in patched
        assert patcher.ADAPTER_BCAT in patched
        assert patched.count(patcher.ADAPTER_83) == 1
        assert patched.count(patcher.ADAPTER_BCAT) == 1
        assert patched.count(patcher.DECL) == 1
        dst.write_text(patched, encoding='utf-8', newline='\n')

        # 2. Idempotency
        patched_again = patcher.patch_text(dst.read_text(encoding='utf-8'))
        assert patched_again == patched, 'patch_text is not idempotent'

        # 3. SHA drift rejection
        drifted_sha = stock.replace(
            'void main_01488534(nx::CPU& NX_RESTRICT c) {\n',
            'void main_01488534(nx::CPU& NX_RESTRICT c) {\n    // drift\n',
            1,
        )
        expect_value_error('SHA drift', drifted_sha)

        # 4. Target drift rejection
        drifted_target = stock.replace(patcher.TARGET_BCAT, '    // missing call\n', 1)
        expect_value_error('target drift', drifted_target)

        # 5. Partial patch rejection (only ADAPTER_BCAT present)
        partial_bcat = stock.replace(
            patcher.TARGET_BCAT,
            patcher.TARGET_BCAT + patcher.ADAPTER_BCAT,
            1,
        )
        expect_value_error('partial patch (bcat only)', partial_bcat)

        # 6. Partial patch rejection (only DECL present)
        partial_decl = stock.replace('#include "funcs.h"\n', '#include "funcs.h"\n' + patcher.DECL, 1)
        expect_value_error('partial patch (decl only)', partial_decl)

    print('PASS: test-local-nex-lobby')


if __name__ == '__main__':
    main()
