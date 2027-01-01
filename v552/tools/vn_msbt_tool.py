#!/usr/bin/env python3
"""Splatoon 2 v5.5.2 MSBT/SARC/Yaz0 extract, rebuild, and round-trip verifier.

Usage:
    python vn_msbt_tool.py verify-roundtrip
    python vn_msbt_tool.py extract
    python vn_msbt_tool.py extract-phase2
    python vn_msbt_tool.py build
"""

from __future__ import annotations

import argparse
import fnmatch
import json
import re
import struct
import sys
from collections import Counter
from pathlib import Path
from typing import Dict, List, Set, Tuple

import oead

DEFAULT_ROMFS = Path(r"D:\nintendo\hactool-1.4.0-win\s2_update_v552\romfs")
DEFAULT_MODS = Path(
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210\sp2recomp"
    r"\v552\build\mods\local-delivery-20261221"
)
TITLE_ID = "01003BC0000A0000"

ARCHIVES = [
    "LayoutMsg_USen.release.szs",
    "CommonMsg_USen.release.szs",
]

# Exact 33 core Phase 1 CommonMsg files (800 strings; excludes GearName_*, Byname*, Octa_*, Talk*, etc.)
PHASE1_COMMON_FILES = [
    "AmPm.msbt",
    "Calendar.msbt",
    "CoopCmnMsg.msbt",
    "CoopEnemy.msbt",
    "CoopGrade.msbt",
    "CoopStageName.msbt",
    "CuiMsgWin.msbt",
    "DateTime.msbt",
    "ErrorViewer.msbt",
    "GearBrandName.msbt",
    "GearDetail.msbt",
    "GearSkillExplain.msbt",
    "GearSkillExplain_MainWeaponUp.msbt",
    "GearSkillName.msbt",
    "MiniGameLabel.msbt",
    "Narration_LobbyLocal.msbt",
    "Narration_LobbyVersus.msbt",
    "Narration_Plaza.msbt",
    "Narration_Tips.msbt",
    "VSFestColor.msbt",
    "VSFestRank.msbt",
    "VSFestReport.msbt",
    "VSGameModeName.msbt",
    "VSRegularWinGrade.msbt",
    "VSRuleName.msbt",
    "VSStageName.msbt",
    "VSUdemae.msbt",
    "WeaponDetail.msbt",
    "WeaponName_Main.msbt",
    "WeaponName_Special.msbt",
    "WeaponName_Sub.msbt",
    "WeaponParamName.msbt",
    "Week.msbt",
]

PHASE2_EXCLUDED_FILES = {"PreviewWidth_NotInGame.msbt"}

WRAP_NARROW_PATTERNS = ("TalkNews.msbt", "TalkNewsStage.msbt")
WRAP_STANDARD_PATTERNS = (
    "TalkWorld.msbt",
    "TalkWorldAori.msbt",
    "TalkMission.msbt",
    "TalkShop*.msbt",
    "TalkCoop.msbt",
    "TalkVender.msbt",
    "TalkStall.msbt",
    "Narration_*.msbt",
    "Octa_Talk*.msbt",
    "Octa_Fld_*.msbt",
    "CuiMsgWin.msbt",
)

TOKEN_RE = re.compile(r"<<T\d+>>")
TOKEN_SPLIT_RE = re.compile(r"(<<T\d+>>)")
ALIGN_16 = lambda n: (n + 15) & ~15
PAD_BYTE = b"\xAB"


def get_wrap_mode(file_name: str) -> str | None:
    if any(fnmatch.fnmatch(file_name, p) for p in WRAP_NARROW_PATTERNS):
        return "narrow"
    if any(fnmatch.fnmatch(file_name, p) for p in WRAP_STANDARD_PATTERNS):
        return "standard"
    return None


def is_page_break_tag(raw: bytes) -> bool:
    if len(raw) < 6:
        return False
    unit, grp, typ = struct.unpack_from("<HHH", raw, 0)
    return unit == 0x000E and grp == 0 and typ == 4


def visible_len(s: str) -> int:
    return len(TOKEN_RE.sub("", s))


def wrap_page_text(text: str, limit: int) -> str:
    """Reflow a single page so visible line lengths fit within `limit`.

    Preserves <<Tk>> tokens intact and never breaks inside a token.
    """
    collapsed = re.sub(r"\s+", " ", text.replace("\n", " ")).strip()
    if not collapsed:
        return text
    # Split into whitespace-delimited words while keeping <<Tk>> tokens atomic
    raw_words = collapsed.split(" ")
    lines: List[str] = []
    cur = ""
    cur_vis = 0
    for w in raw_words:
        if not w:
            continue
        w_vis = visible_len(w)
        if not cur:
            cur = w
            cur_vis = w_vis
        elif cur_vis + 1 + w_vis <= limit:
            cur = f"{cur} {w}"
            cur_vis += 1 + w_vis
        else:
            lines.append(cur)
            cur = w
            cur_vis = w_vis
    if cur:
        lines.append(cur)
    return "\n".join(lines)


def split_by_page_breaks(text: str, page_break_toks: Set[str]) -> Tuple[List[str], List[str]]:
    """Split text into (pages, separator_tokens) preserving exact page-break tokens."""
    if not page_break_toks:
        return [text], []
    pages: List[str] = []
    seps: List[str] = []
    cur: List[str] = []
    for part in TOKEN_SPLIT_RE.split(text):
        if part in page_break_toks:
            pages.append("".join(cur))
            seps.append(part)
            cur = []
        else:
            cur.append(part)
    pages.append("".join(cur))
    return pages, seps


ELLIPSIS_NOSPACE_RE = re.compile(r"(?<=[^\s\.])\.\.\.(?=[^\W\d_])")


def fix_ellipsis_spacing(text: str) -> str:
    """Insert a missing space after '...' when immediately followed by a letter, outside <<Tk>> tokens."""
    parts = TOKEN_SPLIT_RE.split(text)
    for i, part in enumerate(parts):
        if not TOKEN_RE.fullmatch(part):
            parts[i] = ELLIPSIS_NOSPACE_RE.sub("... ", part)
    return "".join(parts)


def smart_wrap_dialogue(
    en_text: str, vi_text: str, tag_map: Dict[str, bytes], mode: str
) -> Tuple[str, int]:
    """Word-wrap overflowing pages of a dialogue/news/narration string.

    Preserves line count where possible by widening `limit` in steps of +2
    so 2-line boxes stay 2 lines and 3-line boxes stay 3 lines.
    Returns (possibly_wrapped_vi_text, num_pages_wrapped).
    """
    pb_toks = {k for k, v in tag_map.items() if is_page_break_tag(v)}
    en_pages, _en_seps = split_by_page_breaks(en_text, pb_toks)
    vi_pages, vi_seps = split_by_page_breaks(vi_text, pb_toks)

    same_pages = len(en_pages) == len(vi_pages)
    if not same_pages:
        en_max_global = max((visible_len(line) for line in en_text.split("\n")), default=0)
        en_lines_global = max((len(p.split("\n")) for p in en_pages), default=1)
    else:
        en_max_global = 0
        en_lines_global = 1

    wrapped_count = 0
    new_pages: List[str] = []
    for idx, vp in enumerate(vi_pages):
        ep = en_pages[idx] if idx < len(en_pages) else ""
        if same_pages:
            en_max_len = max((visible_len(line) for line in ep.split("\n")), default=0)
            en_lines = max(len(ep.strip("\n").split("\n")), 1)
        else:
            en_max_len = en_max_global
            en_lines = en_lines_global
        max_allowed_lines = max(en_lines, 2)

        if mode == "narrow":
            limit = min(max(en_max_len + 2, 30), 36)
            widen_cap = 40
        else:
            limit = max(en_max_len + 4, 46)
            widen_cap = 54

        # Preserve leading/trailing newlines (like leading newline after page break)
        lead = vp[: len(vp) - len(vp.lstrip("\n"))]
        trail = vp[len(vp.rstrip("\n")) :]
        core = vp.strip("\n")
        cur_lines = core.split("\n")
        max_vi_line = max((visible_len(line) for line in cur_lines), default=0)
        if max_vi_line > limit or len(cur_lines) > max_allowed_lines:
            reflowed = wrap_page_text(core, limit)
            cur_limit = limit
            while len(reflowed.split("\n")) > max_allowed_lines and cur_limit < widen_cap:
                cur_limit = min(cur_limit + 2, widen_cap)
                reflowed = wrap_page_text(core, cur_limit)
            candidate = lead + reflowed + trail
            if candidate != vp:
                new_pages.append(candidate)
                wrapped_count += 1
                continue
        new_pages.append(vp)

    if wrapped_count == 0:
        return vi_text, 0
    out_parts: List[str] = []
    for idx, p in enumerate(new_pages):
        out_parts.append(p)
        if idx < len(vi_seps):
            out_parts.append(vi_seps[idx])
    return "".join(out_parts), wrapped_count


def parse_lbl1_map(sec_data: bytes) -> Dict[int, str]:
    """Map TXT2 string index -> label string from LBL1 section payload."""
    if len(sec_data) < 4:
        return {}
    num_groups = struct.unpack_from("<I", sec_data, 0)[0]
    labels: Dict[int, str] = {}
    for g in range(num_groups):
        count, offset = struct.unpack_from("<II", sec_data, 4 + g * 8)
        pos = offset
        for _ in range(count):
            name_len = sec_data[pos]
            pos += 1
            name = sec_data[pos : pos + name_len].decode("ascii", errors="replace")
            pos += name_len
            idx = struct.unpack_from("<I", sec_data, pos)[0]
            pos += 4
            labels[idx] = name
    return labels


def tokenize_utf16_entry(raw: bytes) -> Tuple[str, Dict[str, bytes]]:
    """Tokenize a single null-terminated UTF-16LE TXT2 entry.

    Keeps U+000A as literal '\\n'. Replaces 0x000E (open) and 0x000F (close)
    control tags with opaque <<T0>>, <<T1>>, ... tokens and stores their exact
    raw bytes in the returned dictionary.
    """
    if len(raw) < 2 or raw[-2:] != b"\x00\x00":
        raise ValueError("TXT2 entry missing UTF-16LE null terminator")
    body = raw[:-2]
    if len(body) % 2 != 0:
        raise ValueError("TXT2 entry has odd byte length")

    parts: List[str] = []
    tags: Dict[str, bytes] = {}
    tag_idx = 0
    pos = 0
    while pos < len(body):
        unit = struct.unpack_from("<H", body, pos)[0]
        if unit == 0x000E:
            if pos + 8 > len(body):
                raise ValueError("Truncated 0x000E tag header")
            param_len = struct.unpack_from("<H", body, pos + 6)[0]
            end = pos + 8 + param_len
            if end > len(body):
                raise ValueError("Truncated 0x000E tag payload")
            tok = f"<<T{tag_idx}>>"
            tag_idx += 1
            tags[tok] = body[pos:end]
            parts.append(tok)
            pos = end
        elif unit == 0x000F:
            end = pos + 6
            if end > len(body):
                raise ValueError("Truncated 0x000F tag")
            tok = f"<<T{tag_idx}>>"
            tag_idx += 1
            tags[tok] = body[pos:end]
            parts.append(tok)
            pos = end
        elif unit == 0x000A:
            parts.append("\n")
            pos += 2
        else:
            # Handle UTF-16 surrogate pairs cleanly
            if 0xD800 <= unit <= 0xDBFF and pos + 4 <= len(body):
                parts.append(body[pos : pos + 4].decode("utf-16-le"))
                pos += 4
            else:
                parts.append(body[pos : pos + 2].decode("utf-16-le"))
                pos += 2

    return "".join(parts), tags


def encode_utf16_entry(text: str, tags: Dict[str, bytes]) -> bytes:
    """Re-encode tokenized text back into null-terminated UTF-16LE bytes."""
    out = bytearray()
    pos = 0
    for m in TOKEN_RE.finditer(text):
        if m.start() > pos:
            chunk = text[pos : m.start()]
            out.extend(chunk.encode("utf-16-le"))
        tok = m.group(0)
        if tok not in tags:
            raise ValueError(f"Unknown control tag token: {tok}")
        out.extend(tags[tok])
        pos = m.end()
    if pos < len(text):
        out.extend(text[pos:].encode("utf-16-le"))
    out.extend(b"\x00\x00")
    return bytes(out)


def parse_msbt(data: bytes) -> dict:
    """Parse an LE UTF-16LE v3 MSBT file while preserving every section verbatim."""
    if data[:8] != b"MsgStdBn":
        raise ValueError(f"Invalid MSBT magic: {data[:8]!r}")
    bom = struct.unpack_from("<H", data, 8)[0]
    if bom != 0xFEFF:
        raise ValueError(f"Unsupported MSBT BOM (expected LE 0xFEFF): {bom:#x}")
    encoding = data[12]
    version = data[13]
    num_sections = struct.unpack_from("<H", data, 14)[0]
    if encoding != 1 or version != 3:
        raise ValueError(f"Unsupported MSBT encoding={encoding} version={version}")
    file_size = struct.unpack_from("<I", data, 18)[0]
    if file_size != len(data):
        raise ValueError(f"MSBT file size mismatch: header={file_size} actual={len(data)}")

    header_pad = data[16:18] + data[22:32]
    pos = 0x20
    sections: List[Tuple[bytes, bytes, bytes]] = []
    txt2_strings: List[bytes] = []
    labels: Dict[int, str] = {}

    for _ in range(num_sections):
        sec_magic = data[pos : pos + 4]
        sec_len = struct.unpack_from("<I", data, pos + 4)[0]
        sec_pad = data[pos + 8 : pos + 16]
        payload_start = pos + 16
        payload_end = payload_start + sec_len
        payload = data[payload_start:payload_end]
        if sec_magic == b"LBL1":
            labels = parse_lbl1_map(payload)
        elif sec_magic == b"TXT2":
            count = struct.unpack_from("<I", payload, 0)[0]
            offsets = [struct.unpack_from("<I", payload, 4 + i * 4)[0] for i in range(count)]
            for i in range(count):
                s = offsets[i]
                e = offsets[i + 1] if i + 1 < count else sec_len
                txt2_strings.append(payload[s:e])
        sections.append((sec_magic, sec_pad, payload))
        pos = payload_start + ALIGN_16(sec_len)

    return {
        "encoding": encoding,
        "version": version,
        "header_reserved": data[16:18],
        "header_tail": data[22:32],
        "sections": sections,
        "labels": labels,
        "raw_strings": txt2_strings,
    }


def rebuild_msbt(parsed: dict, new_raw_strings: List[bytes]) -> bytes:
    """Rebuild an MSBT binary using new TXT2 raw entries."""
    out = bytearray(0x20)
    out[0:8] = b"MsgStdBn"
    struct.pack_into("<H", out, 8, 0xFEFF)
    out[10:12] = b"\x00\x00"
    out[12] = parsed["encoding"]
    out[13] = parsed["version"]
    struct.pack_into("<H", out, 14, len(parsed["sections"]))
    out[16:18] = parsed["header_reserved"]
    out[22:32] = parsed["header_tail"]

    for sec_magic, sec_pad, payload in parsed["sections"]:
        if sec_magic == b"TXT2":
            count = len(new_raw_strings)
            header_len = 4 + count * 4
            buf = bytearray(header_len)
            struct.pack_into("<I", buf, 0, count)
            cur = header_len
            for i, entry in enumerate(new_raw_strings):
                struct.pack_into("<I", buf, 4 + i * 4, cur)
                buf.extend(entry)
                cur += len(entry)
            sec_payload = bytes(buf)
        else:
            sec_payload = payload

        sec_len = len(sec_payload)
        out.extend(sec_magic)
        out.extend(struct.pack("<I", sec_len))
        out.extend(sec_pad)
        out.extend(sec_payload)
        pad_needed = ALIGN_16(sec_len) - sec_len
        if pad_needed:
            out.extend(PAD_BYTE * pad_needed)

    struct.pack_into("<I", out, 18, len(out))
    return bytes(out)


def sarc_hash_key(name: str, mult: int = 0x65) -> int:
    h = 0
    for b in name.encode("utf-8"):
        h = (h * mult + b) & 0xFFFFFFFF
    return h


def write_szs_from_files(files: Dict[str, bytes], endianness=oead.Endianness.Little) -> bytes:
    """Pack a dict of {name: bytes} into a Little-Endian SARC (0x100 align) and Yaz0 compress."""
    writer = oead.SarcWriter(endianness)
    writer.set_min_alignment(0x100)
    # Sort by SARC hash multiplier 0x65 for deterministic layout
    for name in sorted(files.keys(), key=lambda n: (sarc_hash_key(n, 0x65), n)):
        writer.files[name] = files[name]
    _align, sarc_bytes = writer.write()
    return bytes(oead.yaz0.compress(sarc_bytes, 0x100, 7))


def has_translatable_letters(text: str) -> bool:
    plain = TOKEN_RE.sub("", text)
    return any(ch.isalpha() for ch in plain)


def verify_sarc_hash_order(sarc_bytes: bytes) -> bool:
    """Verify SARC SFAT nodes are sorted by hash with multiplier 0x65."""
    assert sarc_bytes[:4] == b"SARC"
    sfat_off = struct.unpack_from("<H", sarc_bytes, 4)[0]
    assert sarc_bytes[sfat_off : sfat_off + 4] == b"SFAT"
    node_count = struct.unpack_from("<H", sarc_bytes, sfat_off + 6)[0]
    mult = struct.unpack_from("<I", sarc_bytes, sfat_off + 8)[0]
    if mult != 0x65:
        return False
    prev_hash = -1
    for i in range(node_count):
        h = struct.unpack_from("<I", sarc_bytes, sfat_off + 12 + i * 16)[0]
        if h < prev_hash:
            return False
        prev_hash = h
    return True


def cmd_verify_roundtrip(args: argparse.Namespace) -> int:
    msg_dir = args.romfs / "Message"
    total_files = 0
    total_strings = 0
    byte_mismatches = 0

    for arc_name in ARCHIVES:
        raw_szs = (msg_dir / arc_name).read_bytes()
        sarc_in = oead.Sarc(oead.yaz0.decompress(raw_szs))
        rebuilt_files: Dict[str, bytes] = {}
        arc_strings = 0
        arc_files = 0

        for f in sarc_in.get_files():
            orig = bytes(f.data)
            parsed = parse_msbt(orig)
            re_encoded: List[bytes] = []
            for raw_entry in parsed["raw_strings"]:
                tok_text, tags = tokenize_utf16_entry(raw_entry)
                rt_entry = encode_utf16_entry(tok_text, tags)
                if rt_entry != raw_entry:
                    print(
                        f"FAIL string mismatch in {arc_name}::{f.name} "
                        f"idx={len(re_encoded)}"
                    )
                    byte_mismatches += 1
                re_encoded.append(rt_entry)
                arc_strings += 1

            rebuilt = rebuild_msbt(parsed, re_encoded)
            if rebuilt != orig:
                print(
                    f"FAIL file mismatch in {arc_name}::{f.name} "
                    f"(orig={len(orig)} rebuilt={len(rebuilt)})"
                )
                byte_mismatches += 1
            rebuilt_files[f.name] = rebuilt
            arc_files += 1

        # Rebuild SARC + Yaz0 in memory and verify decompress + hash order + contents
        szs_out = write_szs_from_files(rebuilt_files, sarc_in.get_endianness())
        dec_out = bytes(oead.yaz0.decompress(szs_out))
        if not verify_sarc_hash_order(dec_out):
            print(f"FAIL SARC hash order (0x65) check failed for {arc_name}")
            return 1
        sarc_out = oead.Sarc(dec_out)
        out_files = {f.name: bytes(f.data) for f in sarc_out.get_files()}
        if out_files != rebuilt_files:
            print(f"FAIL SARC round-trip mismatch for {arc_name}")
            return 1

        total_files += arc_files
        total_strings += arc_strings
        print(
            f"OK {arc_name}: {arc_files} files, {arc_strings} strings, "
            f"repacked szs={len(szs_out):,}B (sarc={len(dec_out):,}B, hash_mult=0x65, align=0x100)"
        )

    if byte_mismatches:
        print(f"ROUND-TRIP FAILED: {byte_mismatches} mismatches")
        return 1

    print(
        f"ROUND-TRIP PASS: {total_files} files, {total_strings} strings — "
        f"100% byte-identical MSBT + valid SARC/Yaz0."
    )
    return 0


def cmd_extract(args: argparse.Namespace) -> int:
    msg_dir = args.romfs / "Message"
    batches_dir = args.mods / "vn-work" / "batches"
    batches_dir.mkdir(parents=True, exist_ok=True)

    phase1_common_set = set(PHASE1_COMMON_FILES)
    entries: List[dict] = []
    manifest_tags: Dict[str, Dict[str, str]] = {}
    stats = {
        "layout_files": 0,
        "layout_strings": 0,
        "common_files": 0,
        "common_strings": 0,
        "skipped_non_translatable": 0,
    }

    for arc_name in ARCHIVES:
        raw_szs = (msg_dir / arc_name).read_bytes()
        sarc = oead.Sarc(oead.yaz0.decompress(raw_szs))
        for f in sorted(sarc.get_files(), key=lambda x: x.name):
            if arc_name == "CommonMsg_USen.release.szs" and f.name not in phase1_common_set:
                continue
            parsed = parse_msbt(bytes(f.data))
            if arc_name.startswith("LayoutMsg_"):
                stats["layout_files"] += 1
                stats["layout_strings"] += len(parsed["raw_strings"])
            else:
                stats["common_files"] += 1
                stats["common_strings"] += len(parsed["raw_strings"])

            for idx, raw_entry in enumerate(parsed["raw_strings"]):
                tok_text, tags = tokenize_utf16_entry(raw_entry)
                if not has_translatable_letters(tok_text):
                    stats["skipped_non_translatable"] += 1
                    continue
                entry_id = f"{arc_name}::{f.name}::{idx}"
                if tags:
                    manifest_tags[entry_id] = {k: v.hex() for k, v in tags.items()}
                entries.append(
                    {
                        "id": entry_id,
                        "archive": arc_name,
                        "file": f.name,
                        "index": idx,
                        "label": parsed["labels"].get(idx, ""),
                        "en": tok_text,
                        "vi": "",
                    }
                )

    num_batches = 5
    base, rem = divmod(len(entries), num_batches)
    cur = 0
    batch_sizes = []
    for b in range(num_batches):
        sz = base + (1 if b < rem else 0)
        chunk = entries[cur : cur + sz]
        cur += sz
        batch_path = batches_dir / f"batch_{b + 1}.json"
        batch_path.write_text(
            json.dumps(chunk, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
        )
        batch_sizes.append((batch_path.name, len(chunk)))

    manifest = {
        "phase1_stats": stats,
        "total_phase1_files": stats["layout_files"] + stats["common_files"],
        "total_phase1_strings": stats["layout_strings"] + stats["common_strings"],
        "total_extracted_translatable": len(entries),
        "phase1_common_files": PHASE1_COMMON_FILES,
        "tags": manifest_tags,
    }
    manifest_path = batches_dir / "manifest.json"
    manifest_path.write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    print(
        f"EXTRACTED Phase 1: {manifest['total_phase1_files']} files "
        f"(Layout={stats['layout_files']}/{stats['layout_strings']}, "
        f"Common={stats['common_files']}/{stats['common_strings']}), "
        f"total_raw={manifest['total_phase1_strings']}, "
        f"skipped_empty_or_tagonly={stats['skipped_non_translatable']}, "
        f"translatable={len(entries)}"
    )
    for name, sz in batch_sizes:
        print(f"  {name}: {sz} strings")
    print(f"  manifest.json: {len(manifest_tags)} tagged entries")
    return 0


def cmd_extract_phase2(args: argparse.Namespace) -> int:
    msg_dir = args.romfs / "Message"
    batches_dir = args.mods / "vn-work" / "phase2_batches"
    batches_dir.mkdir(parents=True, exist_ok=True)

    arc_name = "CommonMsg_USen.release.szs"
    phase1_common_set = set(PHASE1_COMMON_FILES)
    entries: List[dict] = []
    manifest_tags: Dict[str, Dict[str, str]] = {}
    phase2_files: List[str] = []
    stats = {
        "common_files": 0,
        "common_strings": 0,
        "skipped_excluded_files": 0,
        "skipped_non_translatable": 0,
    }

    raw_szs = (msg_dir / arc_name).read_bytes()
    sarc = oead.Sarc(oead.yaz0.decompress(raw_szs))
    for f in sorted(sarc.get_files(), key=lambda x: x.name):
        if f.name in phase1_common_set:
            continue
        if f.name in PHASE2_EXCLUDED_FILES:
            stats["skipped_excluded_files"] += 1
            continue
        parsed = parse_msbt(bytes(f.data))
        phase2_files.append(f.name)
        stats["common_files"] += 1
        stats["common_strings"] += len(parsed["raw_strings"])

        for idx, raw_entry in enumerate(parsed["raw_strings"]):
            tok_text, tags = tokenize_utf16_entry(raw_entry)
            if not has_translatable_letters(tok_text):
                stats["skipped_non_translatable"] += 1
                continue
            entry_id = f"{arc_name}::{f.name}::{idx}"
            if tags:
                manifest_tags[entry_id] = {k: v.hex() for k, v in tags.items()}
            entries.append(
                {
                    "id": entry_id,
                    "archive": arc_name,
                    "file": f.name,
                    "index": idx,
                    "label": parsed["labels"].get(idx, ""),
                    "en": tok_text,
                    "vi": "",
                }
            )

    num_batches = 12
    base, rem = divmod(len(entries), num_batches)
    cur = 0
    batch_info = []
    for b in range(num_batches):
        sz = base + (1 if b < rem else 0)
        chunk = entries[cur : cur + sz]
        cur += sz
        batch_path = batches_dir / f"p2_batch_{b + 1:02d}.json"
        batch_path.write_text(
            json.dumps(chunk, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
        )
        seen_files: List[str] = []
        seen_set = set()
        for item in chunk:
            fn = item["file"]
            if fn not in seen_set:
                seen_set.add(fn)
                seen_files.append(fn)
        batch_info.append((batch_path.name, len(chunk), seen_files))

    manifest = {
        "phase2_stats": stats,
        "total_phase2_files": stats["common_files"],
        "total_phase2_strings": stats["common_strings"],
        "total_extracted_translatable": len(entries),
        "phase2_common_files": phase2_files,
        "tags": manifest_tags,
    }
    manifest_path = batches_dir / "manifest_p2.json"
    manifest_path.write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    print(
        f"EXTRACTED Phase 2: {manifest['total_phase2_files']} files, "
        f"skipped_excluded_files={stats['skipped_excluded_files']}, "
        f"total_raw={manifest['total_phase2_strings']}, "
        f"skipped_empty_or_tagonly={stats['skipped_non_translatable']}, "
        f"translatable={len(entries)}"
    )
    for name, sz, files_in_batch in batch_info:
        print(f"  {name}: {sz} strings | {len(files_in_batch)} files: {', '.join(files_in_batch)}")
    print(f"  manifest_p2.json: {len(manifest_tags)} tagged entries")
    return 0


def cmd_build(args: argparse.Namespace) -> int:
    msg_src = args.romfs / "Message"
    msg_out = args.mods / "vn-mod" / "atmosphere" / "contents" / TITLE_ID / "romfs" / "Message"
    msg_out.mkdir(parents=True, exist_ok=True)
    batches_dir = args.mods / "vn-work" / "batches"
    translated_dir = args.mods / "vn-work" / "translated"
    p2_batches_dir = args.mods / "vn-work" / "phase2_batches"
    p2_translated_dir = args.mods / "vn-work" / "phase2_translated"

    manifest = json.loads((batches_dir / "manifest.json").read_text(encoding="utf-8"))
    manifest_tags: Dict[str, Dict[str, str]] = dict(manifest.get("tags", {}))

    p2_manifest_path = p2_batches_dir / "manifest_p2.json"
    if p2_manifest_path.exists():
        p2_manifest = json.loads(p2_manifest_path.read_text(encoding="utf-8"))
        manifest_tags.update(p2_manifest.get("tags", {}))

    translations: Dict[str, Tuple[str, str]] = {}  # id -> (en, vi)
    batch_files = sorted(translated_dir.glob("batch_*.json"))
    if not batch_files:
        print(f"WARNING: no translated batch_*.json found in {translated_dir}")
    for bf in batch_files:
        items = json.loads(bf.read_text(encoding="utf-8"))
        for item in items:
            vi = item.get("vi", "")
            if isinstance(vi, str) and vi.strip():
                translations[item["id"]] = (item["en"], vi)
    p1_loaded = len(translations)

    p2_batch_files = sorted(p2_translated_dir.glob("p2_batch_*.json")) if p2_translated_dir.exists() else []
    for bf in p2_batch_files:
        items = json.loads(bf.read_text(encoding="utf-8"))
        for item in items:
            vi = item.get("vi", "")
            if isinstance(vi, str) and vi.strip():
                translations[item["id"]] = (item["en"], vi)
    p2_loaded = len(translations) - p1_loaded
    print(
        f"LOADED translations: Phase1={p1_loaded} ({len(batch_files)} files), "
        f"Phase2={p2_loaded} ({len(p2_batch_files)} files)"
    )

    applied = 0
    fallback_tag = 0
    fallback_err = 0
    wrapped_pages = 0

    for arc_name in ARCHIVES:
        raw_szs = (msg_src / arc_name).read_bytes()
        sarc_in = oead.Sarc(oead.yaz0.decompress(raw_szs))
        out_files: Dict[str, bytes] = {}

        for f in sarc_in.get_files():
            orig = bytes(f.data)
            parsed = parse_msbt(orig)
            changed = False
            new_raw_strings = list(parsed["raw_strings"])
            wrap_mode = get_wrap_mode(f.name) if arc_name.startswith("CommonMsg_") else None

            for idx, raw_entry in enumerate(parsed["raw_strings"]):
                entry_id = f"{arc_name}::{f.name}::{idx}"
                if entry_id not in translations:
                    continue
                en_text, vi_text = translations[entry_id]
                # Enforce 100% tag preservation
                en_tags = Counter(TOKEN_RE.findall(en_text))
                vi_tags = Counter(TOKEN_RE.findall(vi_text))
                if en_tags != vi_tags:
                    print(
                        f"WARN tag mismatch in {entry_id}: "
                        f"en={dict(en_tags)} vi={dict(vi_tags)} -> fallback to EN"
                    )
                    fallback_tag += 1
                    continue
                tag_map = {k: bytes.fromhex(v) for k, v in manifest_tags.get(entry_id, {}).items()}
                fixed_ellipsis = fix_ellipsis_spacing(vi_text)
                if fixed_ellipsis != vi_text and Counter(TOKEN_RE.findall(fixed_ellipsis)) == en_tags:
                    vi_text = fixed_ellipsis
                if wrap_mode is not None:
                    wrapped_text, w_cnt = smart_wrap_dialogue(en_text, vi_text, tag_map, wrap_mode)
                    if w_cnt and Counter(TOKEN_RE.findall(wrapped_text)) == en_tags:
                        vi_text = wrapped_text
                        wrapped_pages += w_cnt
                try:
                    encoded = encode_utf16_entry(vi_text, tag_map)
                except ValueError as exc:
                    print(f"WARN encode error in {entry_id}: {exc} -> fallback to EN")
                    fallback_err += 1
                    continue
                new_raw_strings[idx] = encoded
                changed = True
                applied += 1

            out_files[f.name] = rebuild_msbt(parsed, new_raw_strings) if changed else orig

        szs_bytes = write_szs_from_files(out_files, sarc_in.get_endianness())
        out_path = msg_out / arc_name
        out_path.write_bytes(szs_bytes)
        print(f"BUILT {out_path} ({len(szs_bytes):,} bytes)")

    print(
        f"BUILD DONE: applied={applied}, wrapped_pages={wrapped_pages}, "
        f"fallback_tag_mismatch={fallback_tag}, fallback_encode_err={fallback_err}"
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Splatoon 2 v5.5.2 MSBT Vietnamese tool")
    parser.add_argument("--romfs", type=Path, default=DEFAULT_ROMFS)
    parser.add_argument("--mods", type=Path, default=DEFAULT_MODS)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("verify-roundtrip")
    sub.add_parser("extract")
    sub.add_parser("extract-phase2")
    sub.add_parser("build")
    args = parser.parse_args()

    if args.cmd == "verify-roundtrip":
        return cmd_verify_roundtrip(args)
    if args.cmd == "extract":
        return cmd_extract(args)
    if args.cmd == "extract-phase2":
        return cmd_extract_phase2(args)
    if args.cmd == "build":
        return cmd_build(args)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
