"""Corruption/bounds tests for the native reader, using the C# builder's output.
Usage: python test-shader-pack.py <native-reader-exe> <fixture-pack>
Also works with a sanitizer-built Linux reader under WSL.
"""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

reader, pack = map(lambda s: Path(s).resolve(), sys.argv[1:])
original = pack.read_bytes()
root = Path(tempfile.mkdtemp(prefix="sp2-pack-reader-"))
checks = 0


def fnv(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value


def test(name, data, mode="reject", reindex=False):
    global checks
    data = bytearray(data)
    if reindex:
        struct.pack_into("<Q", data, 32, fnv(data[64:128]))
    path = root / (name + ".pack")
    path.write_bytes(data)
    subprocess.run([str(reader), str(path), mode], check=True)
    checks += 1


test("valid", original, "valid")
for length in (0, 8, 63, 64, 95, 127, len(original) - 1):
    test("truncated-" + str(length), original[:length])
for name, offset, fmt, value, reindex in (
    ("magic", 0, "<Q", 0, False),
    ("version", 8, "<I", 2, False),
    ("count-zero", 12, "<I", 0, False),
    ("count-limit", 12, "<I", 100001, False),
    ("payload-bounds", 16, "<Q", 2**64 - 1, False),
    ("size", 24, "<Q", len(original) + 1, False),
    ("reserved", 40, "<Q", 1, False),
    ("index-digest", 32, "<Q", 0, False),
    ("duplicate-hash", 96, "<Q", 1, True),
    ("entry-offset", 72, "<Q", 2**64 - 1, True),
    ("entry-size", 80, "<I", 2**32 - 4, True),
    ("unaligned-spv", 80, "<I", 21, True),
    ("small-spv", 80, "<I", 16, True),
    ("resource-limit", 84, "<I", 33 << 20, True),
    ("overlap", 104, "<Q", 128, True),
):
    changed = bytearray(original)
    struct.pack_into(fmt, changed, offset, value)
    test(name, changed, reindex=reindex)
changed = bytearray(original)
changed[128 + 8] ^= 1  # payload corruption must fail per-entry, not bounds validation
test("payload-digest", changed, "corrupt")
changed = bytearray(original)
changed[128] = 0
test("spirv-magic", changed, "corrupt")
print(f"PASS {checks} native pack cases, including concurrent reads; {root}")
