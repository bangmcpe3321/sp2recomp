"""Version-guarded, register-only Rival probes; never patch AI decisions."""
import hashlib
from pathlib import Path
import re

from patch_tutorial_skip import verify_source

INCLUDE = '#include <nx/ai_observe.h>\n'
# Exact original generated bodies, not historical symbol addresses. Constructor
# registers seven named states; these following routines request state dispatch.
FUNCTIONS = {
    'main_01196ED4': '47069b470a3d1c897109700dad3aaf75beb3780c6420e22ece104927037ebd64',
    'main_011971A4': 'ebea1d84c92c9df03b8d7faa3e46bdec1c6b3141f9b900130cadff1bb30a1c97',
    'main_01197270': 'eb8d98104df634e35f9752901e9c779ce734378985fbbffac81aa14ace6c2ce1',
    'main_011973F8': 'cf68738257a6415f2685871273dae4c95516da2c22e9ecdc0f772e40b23bbda0',
    'main_011974C8': '00f506dfd7af0857298e9c4d8ce88e00f7a4a84b806329bab632f886e491a171',
    'main_011975A8': 'b37b0fd400bd142310b3edaae53cd609c22ba7213657d914d0f4249f2473f897',
    'main_011976C8': 'e4fb646e770343168c38b37ce7739526bd3699ab7a8be8cce730d7db117649a8',
    'main_011977F0': '763bbf825a101f5cf8d42d321bf2fd19c6e075e33e41c9475e8a4ae7e8cab88f',
}
TAIL = '    { main_019F8578(c); return; } // b #0x19f8578\n'
# Octa constructors register 16 FastOcta, 8 FastOcta, and 7 Octa states.
# Their adjacent register-only wrappers target the same dispatcher. These are
# coverage anchors, not proof of completed transitions or stable actor identity.
OCTA_FUNCTIONS = {
    'main_011DB73C': 'e46e0b82e2b16936559b11d01b86de5abf2677e7c2c3937c6855022c4ece40cd',
    'main_011DDB24': 'b37ab9210c89ba12436a9e594c942153d41cb23be0984925bb5f2132c370dfe6',
    'main_011DEC0C': '9cc90ea0d98d6a6486e48208877f14126c6c86d00a755a99248376270578beeb',
    'main_011DFB08': '444979d730bd6ba7f977d32ba1f6b86a73219b8b4b4a7301a8fe591dd4e065ce',
    'main_011E0440': '41d1ea60d6486d9f2873cda986f98c2c21139200013198e09f0571d8c7feb701',
    'main_011E0780': '448e4544d9fcc757029f7a3628f039aaed1f0cd68f8c3058717fd81eaced8c6f',
}
# Registered Standby/Offense callbacks and their candidate update routes.
# Entry-only, once/site/process: callback execution is not completion proof.
CALLBACK_FUNCTIONS = {
    'main_011E079C': 'c392705aa9fdc3f9b77cb9c571b28ab1738429103d3e880af9da0d02b386feb2',
    'main_011E07A4': 'ae1299633057417ce82cb0221b1dfa91b0cc037d385b035dfbdc78ba32909645',
    'main_011E09B8': 'afcb233bf9f21dfa1cc09016e574c01360afc74519aed83c13cbe78c501cab79',
    'main_011E09BC': 'e466261825a4f862a7e83b189c142312e3dd5d94690e8318a35d7e89a5fad07c',
    'main_011DEF28': '4594c54347229f30b3d16b6c36668add0869b978420352f0cb2c20de1b49dfe6',
    'main_011DEF2C': 'ac8a00cee72330ac8d7a98b536998930464316a45fe2aba28bb875a50cedb10e',
    'main_011E074C': '7e40bfb8a4e121759db19969797d7fd3e948903bbc638537332425cc622f3be2',
    'main_011E3904': 'f5d29f506a1ae5a9b07577516734c13167039d929771e7aa53031ea378f5f3a1',
    'main_011DFAC4': '94a14281f8d15490e62a82ec36855a02193480ea4cc57910072abadd7836f419',
    'main_011DEFDC': '7a2c8a083feba9e43dbc7659b8857f4a3e89a7d6348f7b528bdc60ff1e01a922',
    'main_011DEFE4': 'd72c722a50037892d493695a9d12bb42e77313872ea958908caf582a5175342a',
    'main_011DFBF4': 'c1464c48e493d57aafaa476a17220cda6dd32b7b98ef803bca5bfac91564b817',
}
# Exact-body-guarded branch entry sites in the live FastOcta Offense callback.
# Numeric predicates are checked offline; sensor meanings remain unverified.
OFFENSE_OUTCOMES = {
    'L_11DF07C:;': 0x11DF07C,  # Early return.
    'L_11DF178:;': 0x11DF178,  # Request AttackTarget (2).
    'L_11DF1D0:;': 0x11DF1D0,  # Request Escape (6).
    'L_11DF1D8:;': 0x11DF1D8,  # Request Search (5).
    'L_11DF1FC:;': 0x11DF1FC,  # Tail-call controller-action gate.
}
ACTION_GATE_OUTCOMES = {
    'L_11DFC74:;': 0x11DFC74,  # Return without controller-state changes.
    'L_11DFC84:;': 0x11DFC84,  # Tail path to the original controller-state reset.
}
GENERATED_FILES = ('code_363.cpp', 'code_369.cpp')


def patch_text(text, filename='code_363.cpp'):
    if filename not in GENERATED_FILES:
        raise ValueError(f'Unsupported AI observation module: {filename}')
    functions = FUNCTIONS if filename == 'code_363.cpp' else OCTA_FUNCTIONS | CALLBACK_FUNCTIONS
    constructors = {'main_01196ED4', 'main_011DB73C', 'main_011DEC0C', 'main_011E0440'}
    # Strip only our exact probes, then require both pristine body hashes and
    # byte-for-byte idempotence. Partial, moved, duplicate or edited hooks fail.
    clean = text.replace(INCLUDE, '')
    clean = re.sub(r'^    nx::ai_observe(?:_callback<[^>\n]+>)?\([^\n]*\); // v552-ai-observe\n', '', clean, flags=re.M)
    result = clean
    for name, digest in functions.items():
        matches = list(re.finditer(r'^void ' + name + r'\(.*?^}\n', clean, re.M | re.S))
        if len(matches) != 1:
            raise ValueError(f'{name}: expected one generated function')
        body = matches[0][0]
        if hashlib.sha256(body.encode()).hexdigest() != digest:
            raise ValueError(f'{name}: generated body changed')
        site = int(name[5:], 16)
        entry = (f'    nx::ai_observe_callback<0x{site:x}>(c.x[0]); // v552-ai-observe\n'
                 if name in CALLBACK_FUNCTIONS else
                 f'    nx::ai_observe(0x{site:x}, c.x[0]); // v552-ai-observe\n')
        patched = body.replace('\n', '\n' + entry, 1)
        branches = (OFFENSE_OUTCOMES if name == 'main_011DEFE4' else
                    ACTION_GATE_OUTCOMES if name == 'main_011DFBF4' else {})
        if branches:
            for label, branch_site in branches.items():
                anchor = label + '\n'
                if body.count(anchor) != 1:
                    raise ValueError(f'{name}: decision anchor changed: {label}')
                probe = f'    nx::ai_observe_callback<0x{branch_site:x}>(c.x[19]); // v552-ai-observe\n'
                patched = patched.replace(anchor, anchor + probe, 1)
        if name not in constructors and name not in CALLBACK_FUNCTIONS:
            if body.count(TAIL) != 1:
                raise ValueError(f'{name}: dispatcher anchor changed')
            probe = f'    nx::ai_observe(0x{site:x}, c.x[0], uint32_t(c.x[1])); // v552-ai-observe\n'
            patched = patched.replace(TAIL, probe + TAIL)
        result = result.replace(body, patched, 1)
    if result.count('#include "funcs.h"\n') != 1:
        raise ValueError('Generated include anchor changed')
    result = result.replace('#include "funcs.h"\n', '#include "funcs.h"\n' + INCLUDE, 1)
    if text != clean and text != result:
        raise ValueError('Partial, duplicate or moved AI observation patch')
    return result


def apply():
    from prepare import EXEFS
    verify_source((EXEFS / 'main').read_bytes())
    generated = Path(__file__).resolve().parent / 'gen/main'
    # Validate both modules before changing either one.
    changes = [(generated / name, (generated / name).read_text()) for name in GENERATED_FILES]
    patched = [(target, before, patch_text(before, target.name)) for target, before in changes]
    for target, before, after in patched:
        if before != after:
            target.write_text(after)
            print(f'Applied verified v5.5.2 AI observation probes: {target.name} (default off)', flush=True)


if __name__ == '__main__':
    apply()
