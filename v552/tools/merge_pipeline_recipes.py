#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Merge and verify SP2PIPE1 pipeline recipe caches (known-pipelines-v1.bin).

Pure standard library implementation. Filters strictly by target settings SHA-1
so incompatible pipeline recipe sets are never mixed.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import tempfile
from pathlib import Path

MAGIC = b"SP2PIPE1"
VERSION = 1
STATE_BYTES = 704
RECORD_BYTES = 816
HEADER_BYTES = 72
MAX_RECORDS = 8192
MAX_FILE_BYTES = HEADER_BYTES + MAX_RECORDS * RECORD_BYTES
DEFAULT_SETTINGS = "14d4a06de4831929a277897e3c67392ee171cec9"

FNV1A_OFFSET = 1469598103934665603
FNV1A_PRIME = 1099511628211
FNV1A_MASK = (1 << 64) - 1


def fnv1a_64(data: bytes | bytearray | memoryview) -> int:
    checksum = FNV1A_OFFSET
    for byte in data:
        checksum = ((checksum ^ byte) * FNV1A_PRIME) & FNV1A_MASK
    return checksum


def _is_lower_hex(value: bytes) -> bool:
    return all(b in b"0123456789abcdef" for b in value)


def read_and_validate(path: Path, check_duplicates: bool = False) -> tuple[str, list[bytes], int]:
    """Read and validate an SP2PIPE1 file.

    Returns (settings_sha1, records, stored_checksum).
    """
    stat = path.stat()
    if stat.st_size < HEADER_BYTES:
        raise ValueError(f"{path}: file too small ({stat.st_size} < {HEADER_BYTES})")
    if stat.st_size > MAX_FILE_BYTES:
        raise ValueError(f"{path}: file exceeds format limit ({stat.st_size} > {MAX_FILE_BYTES})")

    data = path.read_bytes()
    if data[:8] != MAGIC:
        raise ValueError(f"{path}: invalid magic {data[:8]!r}")

    version, state_bytes, count, record_bytes = struct.unpack_from("<4I", data, 8)
    if version != VERSION:
        raise ValueError(f"{path}: unsupported version {version} (expected {VERSION})")
    if state_bytes != STATE_BYTES:
        raise ValueError(f"{path}: unsupported state_bytes {state_bytes} (expected {STATE_BYTES})")
    if record_bytes != RECORD_BYTES:
        raise ValueError(f"{path}: unsupported record_bytes {record_bytes} (expected {RECORD_BYTES})")
    if count > MAX_RECORDS:
        raise ValueError(f"{path}: count {count} exceeds limit {MAX_RECORDS}")

    expected_size = HEADER_BYTES + count * record_bytes
    if len(data) != expected_size:
        raise ValueError(f"{path}: size mismatch (got {len(data)}, expected {expected_size})")

    raw_settings = data[24:64]
    if not _is_lower_hex(raw_settings):
        raise ValueError(f"{path}: invalid settings SHA-1 {raw_settings!r}")
    settings_sha1 = raw_settings.decode("ascii")

    stored_checksum = struct.unpack_from("<Q", data, 64)[0]
    payload = memoryview(data)[HEADER_BYTES:]
    computed_checksum = fnv1a_64(payload)
    if computed_checksum != stored_checksum:
        raise ValueError(
            f"{path}: FNV-1a checksum mismatch "
            f"(stored={stored_checksum:#018x}, computed={computed_checksum:#018x})"
        )

    records = [data[i : i + record_bytes] for i in range(HEADER_BYTES, len(data), record_bytes)]
    if check_duplicates and len(set(records)) != len(records):
        raise ValueError(f"{path}: contains duplicate records ({len(records) - len(set(records))} dupes)")

    return settings_sha1, records, stored_checksum


def build_payload(settings_sha1: str, records: list[bytes]) -> tuple[bytes, int]:
    if len(records) > MAX_RECORDS:
        raise ValueError(f"record count {len(records)} exceeds hard limit {MAX_RECORDS}")
    settings_bytes = settings_sha1.encode("ascii")
    if len(settings_bytes) != 40 or not _is_lower_hex(settings_bytes):
        raise ValueError(f"invalid target settings SHA-1: {settings_sha1!r}")

    payload = b"".join(records)
    checksum = fnv1a_64(payload)
    header = struct.pack(
        "<8s4I40sQ",
        MAGIC,
        VERSION,
        STATE_BYTES,
        len(records),
        RECORD_BYTES,
        settings_bytes,
        checksum,
    )
    assert len(header) == HEADER_BYTES
    return header + payload, checksum


def atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp_name = tempfile.mkstemp(prefix=f".{path.name}.", suffix=".tmp", dir=str(path.parent))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp_name, path)
    except Exception:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def discover_inputs(scan_root: Path) -> list[Path]:
    found: set[Path] = set()
    for path in scan_root.glob("playtest-*/test-data/cache/**/known-pipelines-v1.bin"):
        if path.is_file():
            found.add(path.resolve())
    return sorted(found)


def verify_file(path: Path) -> int:
    settings_sha1, records, checksum = read_and_validate(path, check_duplicates=True)
    data = path.read_bytes()
    sha256 = hashlib.sha256(data).hexdigest()
    print(f"VERIFY: PASS")
    print(f"  path: {path}")
    print(f"  settings: {settings_sha1}")
    print(f"  records: {len(records)}")
    print(f"  bytes: {len(data)}")
    print(f"  fnv1a64: {checksum:#018x}")
    print(f"  sha256: {sha256}")
    return 0


def merge_files(scan_root: Path, output_path: Path, target_settings: str) -> int:
    inputs = discover_inputs(scan_root)
    if not inputs:
        print(f"ERROR: no known-pipelines-v1.bin found under {scan_root}", file=sys.stderr)
        return 1

    matched_files: list[tuple[Path, int]] = []
    skipped_settings: list[tuple[Path, str, int]] = []
    invalid_files: list[tuple[Path, str]] = []
    unique_records: set[bytes] = set()
    total_raw_records = 0

    for path in inputs:
        try:
            settings_sha1, records, _ = read_and_validate(path, check_duplicates=False)
        except Exception as exc:
            invalid_files.append((path, str(exc)))
            continue

        if settings_sha1 != target_settings:
            skipped_settings.append((path, settings_sha1, len(records)))
            continue

        matched_files.append((path, len(records)))
        total_raw_records += len(records)
        unique_records.update(records)

    sorted_records = sorted(unique_records)
    if len(sorted_records) > MAX_RECORDS:
        print(
            f"WARNING: truncating {len(sorted_records)} unique records to hard limit {MAX_RECORDS}",
            file=sys.stderr,
        )
        sorted_records = sorted_records[:MAX_RECORDS]

    out_bytes, checksum = build_payload(target_settings, sorted_records)
    atomic_write(output_path, out_bytes)
    sha256 = hashlib.sha256(out_bytes).hexdigest()

    print(f"MERGED: {output_path}")
    print(f"  scan_root: {scan_root}")
    print(f"  discovered_files: {len(inputs)}")
    print(f"  matched_files: {len(matched_files)}")
    print(f"  skipped_incompatible_settings: {len(skipped_settings)}")
    print(f"  invalid_files: {len(invalid_files)}")
    print(f"  settings: {target_settings}")
    print(f"  total_raw_records: {total_raw_records}")
    print(f"  unique_merged_records: {len(sorted_records)}")
    print(f"  bytes: {len(out_bytes)}")
    print(f"  fnv1a64: {checksum:#018x}")
    print(f"  sha256: {sha256}")

    if skipped_settings:
        print("  skipped_details:")
        for p, s, c in skipped_settings:
            print(f"    - {s} ({c} rec): {p}")
    if invalid_files:
        print("  invalid_details:")
        for p, err in invalid_files:
            print(f"    - {err}")

    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--scan-root",
        type=Path,
        default=None,
        help="Root directory containing playtest-*/test-data/cache/",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=None,
        help="Output path for merged known-pipelines-v1.bin",
    )
    parser.add_argument(
        "--settings",
        default=DEFAULT_SETTINGS,
        help=f"Target 40-char lowercase ASCII settings SHA-1 (default: {DEFAULT_SETTINGS})",
    )
    parser.add_argument(
        "--verify",
        type=Path,
        default=None,
        help="Verify an existing SP2PIPE1 file instead of merging",
    )
    args = parser.parse_args()

    if args.verify is not None:
        return verify_file(args.verify)

    if args.scan_root is None or args.output is None:
        parser.error("--scan-root and --output are required unless --verify is used")

    return merge_files(args.scan_root, args.output, args.settings)


if __name__ == "__main__":
    raise SystemExit(main())
