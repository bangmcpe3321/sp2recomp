"""Add an explicit map-highlight request to one private generated UI update."""
import argparse
import hashlib
import re
from pathlib import Path

FUNCTION = "012D0BE8"
DIGEST = "2565bacf242641d0c03b298fc502ceb57e7b4873edb3ecb5104b0f9eceffc1ad"
INCLUDE = '#include <nx/offline_octo_selector.h>\n'
ADAPTER = ("    nx::offline_octo_selector_update(c, c.x[0], main_000ACDF0, "
           "main_012CE248, main_012D1120); // offline-octo-selector\n")


def patch_text(text):
    original = text.replace(INCLUDE, "").replace(ADAPTER, "")
    match = re.search(r"^void main_" + FUNCTION + r"\(.*?^}\n", original, re.M | re.S)
    if not match or hashlib.sha256(match[0].encode()).hexdigest() != DIGEST:
        raise ValueError("Octoling map update body does not match the verified version")
    body = match[0].replace("{\n", "{\n" + ADAPTER, 1)
    patched = original[:match.start()] + body + original[match.end():]
    if '#include "funcs.h"\n' not in patched:
        raise ValueError("Missing generated function declarations")
    patched = patched.replace('#include "funcs.h"\n', '#include "funcs.h"\n' + INCLUDE, 1)
    if text != original and text != patched:
        raise ValueError("Partial or modified Octoling selector adapter")
    return patched


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    result = patch_text(args.source.read_text(encoding="utf-8"))
    with args.destination.open("x", encoding="utf-8", newline="\n") as output:
        output.write(result)
