#!/usr/bin/env python3
"""Splatoon 2 v5.5.2 Vietnamese .bfotf font patcher (pure Python stdlib + oead).

Injects the missing Vietnamese Unicode codepoints into BlitzMain.bfotf,
BlitzBold.bfotf, and BlitzNeon.bfotf inside ScalableFont.szs while keeping
every existing Splatoon glyph, metric, and untouched archive member verbatim.

Note: Implemented without fontTools because PyPI was unreachable in the build
environment. Converts TrueType quadratic contours (including composite glyphs)
into exact cubic CFF Type2 charstrings (degree elevation).
"""

from __future__ import annotations

import argparse
import struct
import unicodedata
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import oead

DEFAULT_ROMFS = Path(r"D:\nintendo\hactool-1.4.0-win\s2_update_v552\romfs")
DEFAULT_MODS = Path(
    r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210\sp2recomp"
    r"\v552\build\mods\local-delivery-20261221"
)
TITLE_ID = "01003BC0000A0000"

XOR_KEY = bytes.fromhex("49621806")
BFOTF_MAGIC = bytes.fromhex("7f9a0218")

FONT_SOURCES = {
    "BlitzMain.bfotf": Path(r"C:\Windows\Fonts\segoeuib.ttf"),
    "BlitzBold.bfotf": Path(r"C:\Windows\Fonts\seguibl.ttf"),
    "BlitzNeon.bfotf": Path(r"C:\Windows\Fonts\seguibl.ttf"),
}

# Full Vietnamese Unicode set (134 codepoints: includes all 130 requested + Ĩ/ĩ/Ũ/ũ)
VIET_ALL = sorted(
    set(
        [
            0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C8, 0x00C9, 0x00CA, 0x00CC,
            0x00CD, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D9, 0x00DA, 0x00DD,
            0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E8, 0x00E9, 0x00EA, 0x00EC,
            0x00ED, 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F9, 0x00FA, 0x00FD,
            0x0102, 0x0103, 0x0110, 0x0111, 0x0128, 0x0129, 0x0168, 0x0169,
            0x01A0, 0x01A1, 0x01AF, 0x01B0,
        ]
        + list(range(0x1EA0, 0x1EFA))
    )
)


# ---------------------------------------------------------------------------
# SFNT / XOR helpers
# ---------------------------------------------------------------------------

def xor_bytes(data: bytes, key: bytes = XOR_KEY) -> bytes:
    # Fast repeating 4-byte XOR
    k = (key * ((len(data) // 4) + 1))[: len(data)]
    return (int.from_bytes(data, "big") ^ int.from_bytes(k, "big")).to_bytes(
        len(data), "big"
    )


def decode_bfotf(raw: bytes) -> bytes:
    dec = xor_bytes(raw)
    if dec[:4] != BFOTF_MAGIC:
        raise ValueError(f"Bad BFOTF header magic: {dec[:4].hex()}")
    declared = struct.unpack_from(">I", dec, 4)[0]
    otf = dec[8:]
    if declared != len(otf):
        raise ValueError(f"BFOTF length mismatch: header={declared} actual={len(otf)}")
    if otf[:4] != b"OTTO":
        raise ValueError(f"Expected OTTO sfnt magic at offset 8, got {otf[:4]!r}")
    return otf


def encode_bfotf(otf: bytes) -> bytes:
    wrapped = BFOTF_MAGIC + struct.pack(">I", len(otf)) + otf
    return xor_bytes(wrapped)


def parse_sfnt(data: bytes) -> Tuple[bytes, Dict[str, bytes]]:
    sfnt_ver = data[:4]
    num_tables = struct.unpack_from(">H", data, 4)[0]
    tables: Dict[str, bytes] = {}
    for i in range(num_tables):
        tag, _chk, off, length = struct.unpack_from(">4sIII", data, 12 + i * 16)
        tables[tag.decode("ascii")] = data[off : off + length]
    return sfnt_ver, tables


def calc_table_checksum(data: bytes) -> int:
    pad = (4 - (len(data) % 4)) % 4
    if pad:
        data = data + b"\x00" * pad
    if not data:
        return 0
    vals = struct.unpack(f">{len(data) // 4}I", data)
    return sum(vals) & 0xFFFFFFFF


def build_sfnt(sfnt_ver: bytes, tables: Dict[str, bytes]) -> bytes:
    tags = sorted(tables.keys())
    num_tables = len(tags)
    search_range = 1
    entry_selector = 0
    while search_range * 2 <= num_tables:
        search_range *= 2
        entry_selector += 1
    search_range *= 16
    range_shift = num_tables * 16 - search_range

    # Zero head.checkSumAdjustment before computing checksums
    head = bytearray(tables["head"])
    head[8:12] = b"\x00\x00\x00\x00"
    tables = dict(tables)
    tables["head"] = bytes(head)

    header = bytearray(12 + num_tables * 16)
    header[0:4] = sfnt_ver
    struct.pack_into(">HHHH", header, 4, num_tables, search_range, entry_selector, range_shift)

    body = bytearray()
    cur_off = len(header)
    head_offset_in_file = 0

    for idx, tag in enumerate(tags):
        tdata = tables[tag]
        chk = calc_table_checksum(tdata)
        tlen = len(tdata)
        struct.pack_into(">4sIII", header, 12 + idx * 16, tag.encode("ascii"), chk, cur_off, tlen)
        if tag == "head":
            head_offset_in_file = cur_off
        body.extend(tdata)
        pad = (4 - (tlen % 4)) % 4
        if pad:
            body.extend(b"\x00" * pad)
        cur_off += tlen + pad

    full = bytearray(header) + body
    total_chk = calc_table_checksum(bytes(full))
    adj = (0xB1B0AFBA - total_chk) & 0xFFFFFFFF
    struct.pack_into(">I", full, head_offset_in_file + 8, adj)
    return bytes(full)


# ---------------------------------------------------------------------------
# cmap format 4 reader / writer
# ---------------------------------------------------------------------------

def read_cmap_fmt4(data: bytes) -> Dict[int, int]:
    fmt, _length, _lang, seg_count_x2 = struct.unpack_from(">HHHH", data, 0)
    if fmt != 4:
        raise ValueError(f"Expected cmap format 4, got {fmt}")
    seg_count = seg_count_x2 // 2
    end_codes = struct.unpack_from(f">{seg_count}H", data, 14)
    start_codes = struct.unpack_from(f">{seg_count}H", data, 16 + seg_count * 2)
    id_deltas = struct.unpack_from(f">{seg_count}h", data, 16 + seg_count * 4)
    ro_pos = 16 + seg_count * 6
    id_range_offs = struct.unpack_from(f">{seg_count}H", data, ro_pos)
    mapping: Dict[int, int] = {}
    for i in range(seg_count):
        sc, ec, delta, ro = start_codes[i], end_codes[i], id_deltas[i], id_range_offs[i]
        if sc == 0xFFFF and ec == 0xFFFF:
            break
        for cp in range(sc, ec + 1):
            if ro == 0:
                gid = (cp + delta) & 0xFFFF
            else:
                gpos = ro_pos + i * 2 + ro + (cp - sc) * 2
                gid = struct.unpack_from(">H", data, gpos)[0]
                if gid != 0:
                    gid = (gid + delta) & 0xFFFF
            if gid != 0:
                mapping[cp] = gid
    return mapping


def build_cmap_fmt4(mapping: Dict[int, int]) -> bytes:
    """Build a valid cmap format 4 subtable from {codepoint: gid} (BMP only)."""
    items = sorted((cp, gid) for cp, gid in mapping.items() if 0 <= cp <= 0xFFFE and gid != 0)
    segments: List[Tuple[int, int, int, List[int]]] = []  # (start, end, delta, glyph_array)

    i = 0
    while i < len(items):
        start_cp, start_gid = items[i]
        run = [(start_cp, start_gid)]
        i += 1
        while i < len(items) and items[i][0] == run[-1][0] + 1:
            run.append(items[i])
            i += 1
        # Split into contiguous constant-delta runs where possible
        j = 0
        while j < len(run):
            base_cp, base_gid = run[j]
            delta = (base_gid - base_cp) & 0xFFFF
            k = j + 1
            while k < len(run) and ((run[k][1] - run[k][0]) & 0xFFFF) == delta:
                k += 1
            # Use delta segment
            signed_delta = delta if delta < 0x8000 else delta - 0x10000
            segments.append((base_cp, run[k - 1][0], signed_delta, []))
            j = k

    # Sentinel segment
    segments.append((0xFFFF, 0xFFFF, 1, []))

    seg_count = len(segments)
    seg_count_x2 = seg_count * 2
    search_range = 1
    entry_selector = 0
    while search_range * 2 <= seg_count:
        search_range *= 2
        entry_selector += 1
    search_range *= 2
    range_shift = seg_count_x2 - search_range

    out = bytearray()
    out.extend(struct.pack(">HHHHHHH", 4, 0, 0, seg_count_x2, search_range, entry_selector, range_shift))
    out.extend(struct.pack(f">{seg_count}H", *(s[1] for s in segments)))
    out.extend(struct.pack(">H", 0))  # reservedPad
    out.extend(struct.pack(f">{seg_count}H", *(s[0] for s in segments)))
    out.extend(struct.pack(f">{seg_count}h", *(s[2] for s in segments)))
    out.extend(struct.pack(f">{seg_count}H", *([0] * seg_count)))
    struct.pack_into(">H", out, 2, len(out))
    return bytes(out)


def parse_cmap_table(data: bytes) -> List[Tuple[int, int, bytes]]:
    _ver, num = struct.unpack_from(">HH", data, 0)
    entries = []
    for i in range(num):
        pid, eid, off = struct.unpack_from(">HHI", data, 4 + i * 8)
        entries.append((pid, eid, off))
    # Determine lengths from sorted offsets
    sorted_offs = sorted(set(e[2] for e in entries))
    off_to_end = {}
    for idx, off in enumerate(sorted_offs):
        off_to_end[off] = sorted_offs[idx + 1] if idx + 1 < len(sorted_offs) else len(data)
    result = []
    for pid, eid, off in entries:
        result.append((pid, eid, data[off : off_to_end[off]]))
    return result


def build_cmap_table(subtables: List[Tuple[int, int, bytes]]) -> bytes:
    """Build cmap table deduplicating identical subtable payloads."""
    subtables = sorted(subtables, key=lambda x: (x[0], x[1]))
    header = bytearray(4 + 8 * len(subtables))
    struct.pack_into(">HH", header, 0, 0, len(subtables))
    body = bytearray()
    payload_to_off: Dict[bytes, int] = {}
    for idx, (pid, eid, payload) in enumerate(subtables):
        if payload not in payload_to_off:
            payload_to_off[payload] = len(header) + len(body)
            body.extend(payload)
        struct.pack_into(">HHI", header, 4 + idx * 8, pid, eid, payload_to_off[payload])
    return bytes(header + body)


# ---------------------------------------------------------------------------
# TrueType source font reader (glyf + composite decomposition -> cubic paths)
# ---------------------------------------------------------------------------

Point = Tuple[float, float]
# Path command: ('M', p) | ('L', p) | ('C', c1, c2, p) | ('Z',)


class TrueTypeFont:
    def __init__(self, path: Path) -> None:
        raw = path.read_bytes()
        _, self.tables = parse_sfnt(raw)
        head = self.tables["head"]
        self.upm = struct.unpack_from(">H", head, 18)[0]
        self.loca_fmt = struct.unpack_from(">h", head, 50)[0]
        self.num_glyphs = struct.unpack_from(">H", self.tables["maxp"], 4)[0]
        self.num_hmetrics = struct.unpack_from(">H", self.tables["hhea"], 34)[0]
        self.hmtx = self.tables["hmtx"]
        self.glyf = self.tables["glyf"]
        loca = self.tables["loca"]
        if self.loca_fmt == 0:
            self.loca = [
                struct.unpack_from(">H", loca, i * 2)[0] * 2
                for i in range(self.num_glyphs + 1)
            ]
        else:
            self.loca = [
                struct.unpack_from(">I", loca, i * 4)[0]
                for i in range(self.num_glyphs + 1)
            ]
        self.cmap: Dict[int, int] = {}
        for pid, eid, payload in parse_cmap_table(self.tables["cmap"]):
            if pid == 3 and eid == 1 and struct.unpack_from(">H", payload, 0)[0] == 4:
                self.cmap = read_cmap_fmt4(payload)
                break

    def get_metrics(self, gid: int) -> Tuple[int, int]:
        if gid < self.num_hmetrics:
            adv, lsb = struct.unpack_from(">Hh", self.hmtx, gid * 4)
        else:
            adv = struct.unpack_from(">H", self.hmtx, (self.num_hmetrics - 1) * 4)[0]
            lsb = struct.unpack_from(
                ">h", self.hmtx, self.num_hmetrics * 4 + (gid - self.num_hmetrics) * 2
            )[0]
        return adv, lsb

    def get_glyph_contours_cubic(
        self,
        gid: int,
        matrix: Tuple[float, float, float, float, float, float] = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0),
    ) -> List[tuple]:
        """Return list of cubic path commands for glyph `gid` transformed by 2x3 affine matrix."""
        start, end = self.loca[gid], self.loca[gid + 1]
        if start == end:
            return []
        data = self.glyf[start:end]
        num_contours = struct.unpack_from(">h", data, 0)[0]
        if num_contours >= 0:
            return self._parse_simple(data, num_contours, matrix)
        return self._parse_composite(data, matrix)

    def _transform(self, x: float, y: float, m: Tuple[float, float, float, float, float, float]) -> Point:
        a, b, c, d, tx, ty = m
        return (a * x + c * y + tx, b * x + d * y + ty)

    def _parse_simple(
        self,
        data: bytes,
        num_contours: int,
        matrix: Tuple[float, float, float, float, float, float],
    ) -> List[tuple]:
        if num_contours == 0:
            return []
        end_pts = struct.unpack_from(f">{num_contours}H", data, 10)
        n_pts = end_pts[-1] + 1
        pos = 10 + num_contours * 2
        instr_len = struct.unpack_from(">H", data, pos)[0]
        pos += 2 + instr_len

        flags: List[int] = []
        while len(flags) < n_pts:
            f = data[pos]
            pos += 1
            flags.append(f)
            if f & 0x08:  # REPEAT_FLAG
                rep = data[pos]
                pos += 1
                flags.extend([f] * rep)

        xs: List[int] = []
        x = 0
        for f in flags:
            if f & 0x02:  # X_SHORT_VECTOR
                dx = data[pos]
                pos += 1
                x += dx if (f & 0x10) else -dx
            elif not (f & 0x10):
                dx = struct.unpack_from(">h", data, pos)[0]
                pos += 2
                x += dx
            xs.append(x)

        ys: List[int] = []
        y = 0
        for f in flags:
            if f & 0x04:  # Y_SHORT_VECTOR
                dy = data[pos]
                pos += 1
                y += dy if (f & 0x20) else -dy
            elif not (f & 0x20):
                dy = struct.unpack_from(">h", data, pos)[0]
                pos += 2
                y += dy
            ys.append(y)

        cmds: List[tuple] = []
        start_idx = 0
        for end_idx in end_pts:
            pts = [
                (self._transform(xs[i], ys[i], matrix), bool(flags[i] & 0x01))
                for i in range(start_idx, end_idx + 1)
            ]
            start_idx = end_idx + 1
            if not pts:
                continue
            cmds.extend(quad_contour_to_cubic(pts))
        return cmds

    def _parse_composite(
        self,
        data: bytes,
        parent_m: Tuple[float, float, float, float, float, float],
    ) -> List[tuple]:
        pa, pb, pc, pd, ptx, pty = parent_m
        pos = 10
        cmds: List[tuple] = []
        while True:
            flags, sub_gid = struct.unpack_from(">HH", data, pos)
            pos += 4
            if flags & 0x0001:  # ARG_1_AND_2_ARE_WORDS
                arg1, arg2 = struct.unpack_from(">hh", data, pos)
                pos += 4
            else:
                arg1, arg2 = struct.unpack_from(">bb", data, pos)
                pos += 2

            if flags & 0x0002:  # ARGS_ARE_XY_VALUES
                tx, ty = float(arg1), float(arg2)
            else:
                tx, ty = 0.0, 0.0

            a, b, c, d = 1.0, 0.0, 0.0, 1.0
            if flags & 0x0008:  # WE_HAVE_A_SCALE
                s = struct.unpack_from(">h", data, pos)[0] / 16384.0
                pos += 2
                a = d = s
            elif flags & 0x0040:  # WE_HAVE_AN_X_AND_Y_SCALE
                sx, sy = struct.unpack_from(">hh", data, pos)
                pos += 4
                a, d = sx / 16384.0, sy / 16384.0
            elif flags & 0x0080:  # WE_HAVE_A_TWO_BY_TWO
                ra, rb, rc, rd = struct.unpack_from(">hhhh", data, pos)
                pos += 8
                a, b, c, d = ra / 16384.0, rb / 16384.0, rc / 16384.0, rd / 16384.0

            # Compose parent_m * local_m
            na = pa * a + pc * b
            nb = pb * a + pd * b
            nc = pa * c + pc * d
            nd = pb * c + pd * d
            ntx = pa * tx + pc * ty + ptx
            nty = pb * tx + pd * ty + pty
            cmds.extend(self.get_glyph_contours_cubic(sub_gid, (na, nb, nc, nd, ntx, nty)))
            if not (flags & 0x0020):  # MORE_COMPONENTS
                break
        return cmds


def _mid(p1: Point, p2: Point) -> Point:
    return ((p1[0] + p2[0]) * 0.5, (p1[1] + p2[1]) * 0.5)


def _quad_to_cubic(p0: Point, q: Point, p2: Point) -> Tuple[Point, Point, Point]:
    # Exact degree elevation from quadratic Bezier to cubic Bezier
    c1 = (p0[0] + (2.0 / 3.0) * (q[0] - p0[0]), p0[1] + (2.0 / 3.0) * (q[1] - p0[1]))
    c2 = (p2[0] + (2.0 / 3.0) * (q[0] - p2[0]), p2[1] + (2.0 / 3.0) * (q[1] - p2[1]))
    return (c1, c2, p2)


def quad_contour_to_cubic(pts: List[Tuple[Point, bool]]) -> List[tuple]:
    """Convert a closed TrueType contour [(point, on_curve), ...] to cubic commands."""
    n = len(pts)
    if n == 0:
        return []
    # Find starting on-curve point
    first_on = next((i for i, (_, on) in enumerate(pts) if on), -1)
    if first_on >= 0:
        ordered = pts[first_on:] + pts[:first_on]
        start_pt = ordered[0][0]
        seq = ordered[1:] + [(start_pt, True)]
    else:
        start_pt = _mid(pts[-1][0], pts[0][0])
        seq = pts + [(start_pt, True)]

    cmds: List[tuple] = [("M", start_pt)]
    cur = start_pt
    pending_off: Optional[Point] = None
    for p, on in seq:
        if on:
            if pending_off is None:
                cmds.append(("L", p))
            else:
                c1, c2, p2 = _quad_to_cubic(cur, pending_off, p)
                cmds.append(("C", c1, c2, p2))
                pending_off = None
            cur = p
        else:
            if pending_off is None:
                pending_off = p
            else:
                mp = _mid(pending_off, p)
                c1, c2, p2 = _quad_to_cubic(cur, pending_off, mp)
                cmds.append(("C", c1, c2, p2))
                cur = mp
                pending_off = p
    return cmds


def bbox_from_cmds(cmds: List[tuple]) -> Optional[Tuple[float, float, float, float]]:
    xs, ys = [], []
    for c in cmds:
        for p in c[1:]:
            xs.append(p[0])
            ys.append(p[1])
    if not xs:
        return None
    return (min(xs), min(ys), max(xs), max(ys))


# ---------------------------------------------------------------------------
# CFF parser / Type2 encoder / CFF rebuilder (name-keyed CFF)
# ---------------------------------------------------------------------------

def read_cff_index(data: bytes, off: int) -> Tuple[List[bytes], int]:
    count = struct.unpack_from(">H", data, off)[0]
    off += 2
    if count == 0:
        return [], off
    off_size = data[off]
    off += 1
    offs = [
        int.from_bytes(data[off + i * off_size : off + (i + 1) * off_size], "big")
        for i in range(count + 1)
    ]
    base = off + (count + 1) * off_size - 1
    items = [data[base + offs[i] : base + offs[i + 1]] for i in range(count)]
    return items, base + offs[-1]


def write_cff_index(items: List[bytes]) -> bytes:
    count = len(items)
    if count == 0:
        return b"\x00\x00"
    total = sum(len(x) for x in items) + 1
    if total <= 0xFF:
        off_size = 1
    elif total <= 0xFFFF:
        off_size = 2
    elif total <= 0xFFFFFF:
        off_size = 3
    else:
        off_size = 4
    out = bytearray(struct.pack(">HB", count, off_size))
    cur = 1
    for x in items:
        out.extend(cur.to_bytes(off_size, "big"))
        cur += len(x)
    out.extend(cur.to_bytes(off_size, "big"))
    for x in items:
        out.extend(x)
    return bytes(out)


def parse_cff_dict(data: bytes) -> List[Tuple[int | Tuple[int, int], List[bytes]]]:
    """Parse CFF DICT preserving exact operand token bytes and order."""
    entries: List[Tuple[int | Tuple[int, int], List[bytes]]] = []
    stack: List[bytes] = []
    i = 0
    while i < len(data):
        b = data[i]
        if b == 12:
            op: int | Tuple[int, int] = (12, data[i + 1])
            i += 2
            entries.append((op, stack))
            stack = []
        elif b <= 21:
            entries.append((b, stack))
            stack = []
            i += 1
        elif b == 28:
            stack.append(data[i : i + 3])
            i += 3
        elif b == 29:
            stack.append(data[i : i + 5])
            i += 5
        elif b == 30:
            j = i + 1
            while True:
                nb = data[j]
                j += 1
                if (nb >> 4) == 0xF or (nb & 0xF) == 0xF:
                    break
            stack.append(data[i:j])
            i = j
        elif 32 <= b <= 246:
            stack.append(data[i : i + 1])
            i += 1
        elif 247 <= b <= 254:
            stack.append(data[i : i + 2])
            i += 2
        else:
            raise ValueError(f"Unexpected CFF DICT byte {b} at {i}")
    return entries


def decode_cff_num(tok: bytes) -> float | int:
    b = tok[0]
    if b == 28:
        return struct.unpack_from(">h", tok, 1)[0]
    if b == 29:
        return struct.unpack_from(">i", tok, 1)[0]
    if b == 30:
        s = ""
        nibble_map = "0123456789.E E-?"
        for nb in tok[1:]:
            for nib in (nb >> 4, nb & 0xF):
                if nib == 0xF:
                    return float(s)
                s += "E-" if nib == 0xC else nibble_map[nib]
        return float(s)
    if 32 <= b <= 246:
        return b - 139
    if 247 <= b <= 250:
        return (b - 247) * 256 + tok[1] + 108
    if 251 <= b <= 254:
        return -(b - 251) * 256 - tok[1] - 108
    raise ValueError(f"Bad CFF operand token: {tok.hex()}")


def encode_cff_int32(val: int) -> bytes:
    return b"\x1d" + struct.pack(">i", val)


def encode_cff_op(op: int | Tuple[int, int]) -> bytes:
    if isinstance(op, tuple):
        return bytes(op)
    return bytes([op])


def parse_cff_charset(data: bytes, off: int, num_glyphs: int) -> List[int]:
    """Return list of SIDs for glyphs 1..num_glyphs-1."""
    fmt = data[off]
    pos = off + 1
    sids: List[int] = []
    need = num_glyphs - 1
    if fmt == 0:
        sids = list(struct.unpack_from(f">{need}H", data, pos))
    elif fmt == 1:
        while len(sids) < need:
            first, n_left = struct.unpack_from(">HB", data, pos)
            pos += 3
            sids.extend(range(first, first + n_left + 1))
    elif fmt == 2:
        while len(sids) < need:
            first, n_left = struct.unpack_from(">HH", data, pos)
            pos += 4
            sids.extend(range(first, first + n_left + 1))
    else:
        raise ValueError(f"Unsupported CFF charset format {fmt}")
    return sids[:need]


def encode_t2_int(val: int) -> bytes:
    if -107 <= val <= 107:
        return bytes([val + 139])
    if 108 <= val <= 1131:
        v = val - 108
        return bytes([(v >> 8) + 247, v & 0xFF])
    if -1131 <= val <= -108:
        v = -val - 108
        return bytes([(v >> 8) + 251, v & 0xFF])
    if -32768 <= val <= 32767:
        return b"\x1c" + struct.pack(">h", val)
    # 16.16 fixed
    return b"\xff" + struct.pack(">i", val << 16)


def encode_t2_charstring(
    cmds: List[tuple], advance_width: int, default_w: int, nominal_w: int
) -> bytes:
    """Encode cubic path commands into a valid CFF Type2 charstring."""
    out = bytearray()
    if advance_width != default_w:
        out.extend(encode_t2_int(advance_width - nominal_w))

    cx, cy = 0, 0
    for c in cmds:
        kind = c[0]
        if kind == "M":
            tx, ty = round(c[1][0]), round(c[1][1])
            out.extend(encode_t2_int(tx - cx))
            out.extend(encode_t2_int(ty - cy))
            out.append(21)  # rmoveto
            cx, cy = tx, ty
        elif kind == "L":
            tx, ty = round(c[1][0]), round(c[1][1])
            dx, dy = tx - cx, ty - cy
            if dx or dy:
                out.extend(encode_t2_int(dx))
                out.extend(encode_t2_int(dy))
                out.append(5)  # rlineto
                cx, cy = tx, ty
        elif kind == "C":
            c1x, c1y = round(c[1][0]), round(c[1][1])
            c2x, c2y = round(c[2][0]), round(c[2][1])
            px, py = round(c[3][0]), round(c[3][1])
            dxa, dya = c1x - cx, c1y - cy
            dxb, dyb = c2x - c1x, c2y - c1y
            dxc, dyc = px - c2x, py - c2y
            out.extend(encode_t2_int(dxa))
            out.extend(encode_t2_int(dya))
            out.extend(encode_t2_int(dxb))
            out.extend(encode_t2_int(dyb))
            out.extend(encode_t2_int(dxc))
            out.extend(encode_t2_int(dyc))
            out.append(8)  # rrcurveto
            cx, cy = px, py
    out.append(14)  # endchar
    return bytes(out)


def get_t2_glyph_ymax(
    cs_bytes: bytes, gsubrs: List[bytes], lsubrs: List[bytes]
) -> Optional[float]:
    """Minimal Type2 charstring interpreter to compute exact y_max of a glyph bbox."""
    stack: List[float] = []
    cx, cy = 0.0, 0.0
    max_y: Optional[float] = None
    n_hints = 0
    have_width = False

    def rec_y(y: float) -> None:
        nonlocal max_y
        if max_y is None or y > max_y:
            max_y = y

    def subr_bias(n: int) -> int:
        if n < 1240:
            return 107
        if n < 33900:
            return 1131
        return 32768

    def clear_stack(expected_odd_has_w: bool) -> None:
        nonlocal have_width
        if not have_width and expected_odd_has_w and len(stack) % 2 == 1:
            stack.pop(0)
            have_width = True

    def run(code: bytes) -> None:
        nonlocal cx, cy, n_hints, have_width
        i = 0
        while i < len(code):
            b = code[i]
            if b == 12:
                i += 2
                stack.clear()
            elif b in (1, 3, 18, 23):  # hstem/vstem/hstemhm/vstemhm
                clear_stack(True)
                n_hints += len(stack) // 2
                stack.clear()
                i += 1
            elif b in (19, 20):  # hintmask/cntrmask
                clear_stack(True)
                n_hints += len(stack) // 2
                stack.clear()
                i += 1 + ((n_hints + 7) // 8)
            elif b == 10:  # callsubr
                idx = int(stack.pop()) + subr_bias(len(lsubrs))
                i += 1
                run(lsubrs[idx])
            elif b == 29:  # callgsubr
                idx = int(stack.pop()) + subr_bias(len(gsubrs))
                i += 1
                run(gsubrs[idx])
            elif b == 11:  # return
                return
            elif b == 14:  # endchar
                return
            elif b == 21:  # rmoveto
                if not have_width and len(stack) > 2:
                    stack.pop(0)
                    have_width = True
                cy += stack[-1]
                cx += stack[-2]
                rec_y(cy)
                stack.clear()
                i += 1
            elif b == 22:  # hmoveto
                if not have_width and len(stack) > 1:
                    stack.pop(0)
                    have_width = True
                cx += stack[-1]
                rec_y(cy)
                stack.clear()
                i += 1
            elif b == 4:  # vmoveto
                if not have_width and len(stack) > 1:
                    stack.pop(0)
                    have_width = True
                cy += stack[-1]
                rec_y(cy)
                stack.clear()
                i += 1
            elif b == 5:  # rlineto
                for j in range(0, len(stack) - 1, 2):
                    cx += stack[j]
                    cy += stack[j + 1]
                    rec_y(cy)
                stack.clear()
                i += 1
            elif b == 6:  # hlineto
                for j, v in enumerate(stack):
                    if j % 2 == 0:
                        cx += v
                    else:
                        cy += v
                    rec_y(cy)
                stack.clear()
                i += 1
            elif b == 7:  # vlineto
                for j, v in enumerate(stack):
                    if j % 2 == 0:
                        cy += v
                    else:
                        cx += v
                    rec_y(cy)
                stack.clear()
                i += 1
            elif b == 8:  # rrcurveto
                for j in range(0, len(stack) - 5, 6):
                    for k in range(3):
                        cx += stack[j + k * 2]
                        cy += stack[j + k * 2 + 1]
                        rec_y(cy)
                stack.clear()
                i += 1
            elif b == 27:  # hhcurveto
                j = 0
                if len(stack) % 4 == 1:
                    cy += stack[0]
                    j = 1
                while j + 3 < len(stack):
                    cx += stack[j]; rec_y(cy)
                    cx += stack[j + 1]; cy += stack[j + 2]; rec_y(cy)
                    cx += stack[j + 3]; rec_y(cy)
                    j += 4
                stack.clear()
                i += 1
            elif b == 26:  # vvcurveto
                j = 0
                if len(stack) % 4 == 1:
                    cx += stack[0]
                    j = 1
                while j + 3 < len(stack):
                    cy += stack[j]; rec_y(cy)
                    cx += stack[j + 1]; cy += stack[j + 2]; rec_y(cy)
                    cy += stack[j + 3]; rec_y(cy)
                    j += 4
                stack.clear()
                i += 1
            elif b == 30:  # vhcurveto
                j = 0
                alt = True
                while j + 3 < len(stack):
                    if alt:
                        cy += stack[j]; rec_y(cy)
                        cx += stack[j + 1]; cy += stack[j + 2]; rec_y(cy)
                        cx += stack[j + 3]
                        if j + 5 == len(stack):
                            cy += stack[j + 4]
                        rec_y(cy)
                    else:
                        cx += stack[j]; rec_y(cy)
                        cx += stack[j + 1]; cy += stack[j + 2]; rec_y(cy)
                        cy += stack[j + 3]
                        if j + 5 == len(stack):
                            cx += stack[j + 4]
                        rec_y(cy)
                    alt = not alt
                    j += 4
                stack.clear()
                i += 1
            elif b == 31:  # hvcurveto
                j = 0
                alt = True
                while j + 3 < len(stack):
                    if alt:
                        cx += stack[j]; rec_y(cy)
                        cx += stack[j + 1]; cy += stack[j + 2]; rec_y(cy)
                        cy += stack[j + 3]
                        if j + 5 == len(stack):
                            cx += stack[j + 4]
                        rec_y(cy)
                    else:
                        cy += stack[j]; rec_y(cy)
                        cx += stack[j + 1]; cy += stack[j + 2]; rec_y(cy)
                        cx += stack[j + 3]
                        if j + 5 == len(stack):
                            cy += stack[j + 4]
                        rec_y(cy)
                    alt = not alt
                    j += 4
                stack.clear()
                i += 1
            elif b == 28:
                stack.append(float(struct.unpack_from(">h", code, i + 1)[0]))
                i += 3
            elif b == 255:
                stack.append(struct.unpack_from(">i", code, i + 1)[0] / 65536.0)
                i += 5
            elif 32 <= b <= 246:
                stack.append(float(b - 139))
                i += 1
            elif 247 <= b <= 250:
                stack.append(float((b - 247) * 256 + code[i + 1] + 108))
                i += 2
            elif 251 <= b <= 254:
                stack.append(float(-(b - 251) * 256 - code[i + 1] - 108))
                i += 2
            else:
                i += 1

    run(cs_bytes)
    return max_y


def parse_t2_contours(
    cs_bytes: bytes, gsubrs: List[bytes], lsubrs: List[bytes]
) -> List[List[tuple]]:
    """Full Type2 charstring interpreter returning closed contours of cubic path commands."""
    stack: List[float] = []
    cx, cy = 0.0, 0.0
    n_hints = 0
    have_width = False
    contours: List[List[tuple]] = []
    cur: List[tuple] = []

    def subr_bias(n: int) -> int:
        if n < 1240:
            return 107
        if n < 33900:
            return 1131
        return 32768

    def clear_stack(expected_odd_has_w: bool) -> None:
        nonlocal have_width
        if not have_width and expected_odd_has_w and len(stack) % 2 == 1:
            stack.pop(0)
            have_width = True

    def flush() -> None:
        nonlocal cur
        if cur:
            contours.append(cur)
            cur = []

    def run(code: bytes) -> None:
        nonlocal cx, cy, n_hints, have_width
        i = 0
        while i < len(code):
            b = code[i]
            if b == 12:
                op2 = code[i + 1]
                i += 2
                if op2 == 34:  # hflex
                    dx1, dx2, dy2, dx3, dx4, dx5, dx6 = stack[:7]
                    c1 = (cx + dx1, cy)
                    c2 = (c1[0] + dx2, c1[1] + dy2)
                    p1 = (c2[0] + dx3, c2[1])
                    cur.append(("C", c1, c2, p1))
                    c3 = (p1[0] + dx4, p1[1])
                    c4 = (c3[0] + dx5, c3[1] - dy2)
                    p2 = (c4[0] + dx6, c4[1])
                    cur.append(("C", c3, c4, p2))
                    cx, cy = p2
                elif op2 == 35:  # flex
                    d = stack
                    p0 = (cx + d[0], cy + d[1])
                    p1 = (p0[0] + d[2], p0[1] + d[3])
                    p2 = (p1[0] + d[4], p1[1] + d[5])
                    cur.append(("C", p0, p1, p2))
                    p3 = (p2[0] + d[6], p2[1] + d[7])
                    p4 = (p3[0] + d[8], p3[1] + d[9])
                    p5 = (p4[0] + d[10], p4[1] + d[11])
                    cur.append(("C", p3, p4, p5))
                    cx, cy = p5
                elif op2 == 36:  # hflex1
                    dx1, dy1, dx2, dy2, dx3, dx4, dx5, dy5, dx6 = stack[:9]
                    c1 = (cx + dx1, cy + dy1)
                    c2 = (c1[0] + dx2, c1[1] + dy2)
                    p1 = (c2[0] + dx3, c2[1])
                    cur.append(("C", c1, c2, p1))
                    c3 = (p1[0] + dx4, p1[1])
                    c4 = (c3[0] + dx5, c3[1] + dy5)
                    p2 = (c4[0] + dx6, cy)
                    cur.append(("C", c3, c4, p2))
                    cx, cy = p2
                elif op2 == 37:  # flex1
                    d = stack
                    sx, sy = cx, cy
                    p0 = (cx + d[0], cy + d[1])
                    p1 = (p0[0] + d[2], p0[1] + d[3])
                    p2 = (p1[0] + d[4], p1[1] + d[5])
                    cur.append(("C", p0, p1, p2))
                    p3 = (p2[0] + d[6], p2[1] + d[7])
                    p4 = (p3[0] + d[8], p3[1] + d[9])
                    p5 = (
                        (p4[0] + d[10], sy)
                        if abs(p4[0] - sx) > abs(p4[1] - sy)
                        else (sx, p4[1] + d[10])
                    )
                    cur.append(("C", p3, p4, p5))
                    cx, cy = p5
                stack.clear()
            elif b in (1, 3, 18, 23):  # hstem/vstem/hstemhm/vstemhm
                clear_stack(True)
                n_hints += len(stack) // 2
                stack.clear()
                i += 1
            elif b in (19, 20):  # hintmask/cntrmask
                clear_stack(True)
                n_hints += len(stack) // 2
                stack.clear()
                i += 1 + ((n_hints + 7) // 8)
            elif b == 10:  # callsubr
                idx = int(stack.pop()) + subr_bias(len(lsubrs))
                i += 1
                run(lsubrs[idx])
            elif b == 29:  # callgsubr
                idx = int(stack.pop()) + subr_bias(len(gsubrs))
                i += 1
                run(gsubrs[idx])
            elif b in (11, 14):  # return / endchar
                return
            elif b == 21:  # rmoveto
                if not have_width and len(stack) > 2:
                    stack.pop(0)
                    have_width = True
                flush()
                cy += stack[-1]
                cx += stack[-2]
                cur.append(("M", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 22:  # hmoveto
                if not have_width and len(stack) > 1:
                    stack.pop(0)
                    have_width = True
                flush()
                cx += stack[-1]
                cur.append(("M", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 4:  # vmoveto
                if not have_width and len(stack) > 1:
                    stack.pop(0)
                    have_width = True
                flush()
                cy += stack[-1]
                cur.append(("M", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 5:  # rlineto
                for j in range(0, len(stack) - 1, 2):
                    cx += stack[j]
                    cy += stack[j + 1]
                    cur.append(("L", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 6:  # hlineto
                for j, v in enumerate(stack):
                    if j % 2 == 0:
                        cx += v
                    else:
                        cy += v
                    cur.append(("L", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 7:  # vlineto
                for j, v in enumerate(stack):
                    if j % 2 == 0:
                        cy += v
                    else:
                        cx += v
                    cur.append(("L", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 8:  # rrcurveto
                for j in range(0, len(stack) - 5, 6):
                    c1 = (cx + stack[j], cy + stack[j + 1])
                    c2 = (c1[0] + stack[j + 2], c1[1] + stack[j + 3])
                    p = (c2[0] + stack[j + 4], c2[1] + stack[j + 5])
                    cur.append(("C", c1, c2, p))
                    cx, cy = p
                stack.clear()
                i += 1
            elif b == 24:  # rcurveline
                n = len(stack)
                for j in range(0, n - 2, 6):
                    c1 = (cx + stack[j], cy + stack[j + 1])
                    c2 = (c1[0] + stack[j + 2], c1[1] + stack[j + 3])
                    p = (c2[0] + stack[j + 4], c2[1] + stack[j + 5])
                    cur.append(("C", c1, c2, p))
                    cx, cy = p
                cx += stack[n - 2]
                cy += stack[n - 1]
                cur.append(("L", (cx, cy)))
                stack.clear()
                i += 1
            elif b == 25:  # rlinecurve
                n = len(stack)
                for j in range(0, n - 6, 2):
                    cx += stack[j]
                    cy += stack[j + 1]
                    cur.append(("L", (cx, cy)))
                j = n - 6
                c1 = (cx + stack[j], cy + stack[j + 1])
                c2 = (c1[0] + stack[j + 2], c1[1] + stack[j + 3])
                p = (c2[0] + stack[j + 4], c2[1] + stack[j + 5])
                cur.append(("C", c1, c2, p))
                cx, cy = p
                stack.clear()
                i += 1
            elif b == 27:  # hhcurveto
                j = 0
                dy1 = stack[0] if len(stack) % 4 == 1 else 0.0
                if len(stack) % 4 == 1:
                    j = 1
                while j + 3 < len(stack):
                    c1 = (cx + stack[j], cy + dy1)
                    dy1 = 0.0
                    c2 = (c1[0] + stack[j + 1], c1[1] + stack[j + 2])
                    p = (c2[0] + stack[j + 3], c2[1])
                    cur.append(("C", c1, c2, p))
                    cx, cy = p
                    j += 4
                stack.clear()
                i += 1
            elif b == 26:  # vvcurveto
                j = 0
                dx1 = stack[0] if len(stack) % 4 == 1 else 0.0
                if len(stack) % 4 == 1:
                    j = 1
                while j + 3 < len(stack):
                    c1 = (cx + dx1, cy + stack[j])
                    dx1 = 0.0
                    c2 = (c1[0] + stack[j + 1], c1[1] + stack[j + 2])
                    p = (c2[0], c2[1] + stack[j + 3])
                    cur.append(("C", c1, c2, p))
                    cx, cy = p
                    j += 4
                stack.clear()
                i += 1
            elif b == 30:  # vhcurveto
                j = 0
                alt = True
                while j + 3 < len(stack):
                    if alt:
                        c1 = (cx, cy + stack[j])
                        c2 = (c1[0] + stack[j + 1], c1[1] + stack[j + 2])
                        dyf = stack[j + 4] if j + 5 == len(stack) else 0.0
                        p = (c2[0] + stack[j + 3], c2[1] + dyf)
                    else:
                        c1 = (cx + stack[j], cy)
                        c2 = (c1[0] + stack[j + 1], c1[1] + stack[j + 2])
                        dxf = stack[j + 4] if j + 5 == len(stack) else 0.0
                        p = (c2[0] + dxf, c2[1] + stack[j + 3])
                    cur.append(("C", c1, c2, p))
                    cx, cy = p
                    alt = not alt
                    j += 4
                stack.clear()
                i += 1
            elif b == 31:  # hvcurveto
                j = 0
                alt = True
                while j + 3 < len(stack):
                    if alt:
                        c1 = (cx + stack[j], cy)
                        c2 = (c1[0] + stack[j + 1], c1[1] + stack[j + 2])
                        dxf = stack[j + 4] if j + 5 == len(stack) else 0.0
                        p = (c2[0] + dxf, c2[1] + stack[j + 3])
                    else:
                        c1 = (cx, cy + stack[j])
                        c2 = (c1[0] + stack[j + 1], c1[1] + stack[j + 2])
                        dyf = stack[j + 4] if j + 5 == len(stack) else 0.0
                        p = (c2[0] + stack[j + 3], c2[1] + dyf)
                    cur.append(("C", c1, c2, p))
                    cx, cy = p
                    alt = not alt
                    j += 4
                stack.clear()
                i += 1
            elif b == 28:
                stack.append(float(struct.unpack_from(">h", code, i + 1)[0]))
                i += 3
            elif b == 255:
                stack.append(struct.unpack_from(">i", code, i + 1)[0] / 65536.0)
                i += 5
            elif 32 <= b <= 246:
                stack.append(float(b - 139))
                i += 1
            elif 247 <= b <= 250:
                stack.append(float((b - 247) * 256 + code[i + 1] + 108))
                i += 2
            elif 251 <= b <= 254:
                stack.append(float(-(b - 251) * 256 - code[i + 1] - 108))
                i += 2
            else:
                raise ValueError(f"Unsupported Type2 opcode {b}")

    run(cs_bytes)
    flush()
    return contours


def flatten_contours(contours: List[List[tuple]]) -> List[tuple]:
    out: List[tuple] = []
    for c in contours:
        out.extend(c)
    return out


def transform_contours(
    contours: List[List[tuple]],
    sx: float = 1.0,
    sy: float = 1.0,
    tx: float = 0.0,
    ty: float = 0.0,
) -> List[List[tuple]]:
    def tp(p: Point) -> Point:
        return (p[0] * sx + tx, p[1] * sy + ty)

    res: List[List[tuple]] = []
    for c in contours:
        nc: List[tuple] = []
        for cmd in c:
            if cmd[0] == "M":
                nc.append(("M", tp(cmd[1])))
            elif cmd[0] == "L":
                nc.append(("L", tp(cmd[1])))
            elif cmd[0] == "C":
                nc.append(("C", tp(cmd[1]), tp(cmd[2]), tp(cmd[3])))
        res.append(nc)
    return res


def contour_bbox(c: List[tuple]) -> Tuple[float, float, float, float]:
    xs = [p[0] for cmd in c for p in cmd[1:]]
    ys = [p[1] for cmd in c for p in cmd[1:]]
    return (min(xs), min(ys), max(xs), max(ys))


def measure_slant_skew_x(
    unicode_cmap: Dict[int, int],
    cs_items: List[bytes],
    gsubrs: List[bytes],
    lsubrs: List[bytes],
) -> float:
    """Measure native slant (dx/dy) from straight-stem glyphs ('I', 'l', 'H')."""
    slopes: List[float] = []
    for ch in ("I", "l", "H"):
        g = unicode_cmap.get(ord(ch))
        if g is None:
            continue
        cnts = parse_t2_contours(cs_items[g], gsubrs, lsubrs)
        for c in cnts:
            prev: Optional[Point] = None
            for cmd in c:
                pt = cmd[-1]
                if prev is not None:
                    dx = pt[0] - prev[0]
                    dy = pt[1] - prev[1]
                    if abs(dy) > 300 and abs(dx) < abs(dy) * 0.5:
                        slopes.append(dx / dy)
                prev = pt
    if not slopes:
        return 0.0
    avg = sum(slopes) / len(slopes)
    # Treat tiny hand-drawn irregularity (< ~1.7 deg) as upright
    return 0.0 if abs(avg) < 0.03 else avg


def _make_rounded_rect_contour(x0: float, y0: float, x1: float, y1: float) -> List[tuple]:
    return [
        ("M", (x0, y0)),
        ("L", (x1, y0)),
        ("L", (x1, y1)),
        ("L", (x0, y1)),
        ("L", (x0, y0)),
    ]


def _make_hook_above_contour() -> List[tuple]:
    """Crisp thin hollow-style Vietnamese hook above (dấu hỏi), normalized at (0,0)-(110,165)."""
    # Closed outer stroke of a '?' curve without dot, stroke width ~32 units matching BlitzNeon
    return [
        ("M", (12.0, 122.0)),
        ("C", (12.0, 152.0), (36.0, 168.0), (66.0, 168.0)),
        ("C", (102.0, 168.0), (122.0, 146.0), (122.0, 114.0)),
        ("C", (122.0, 86.0), (104.0, 68.0), (78.0, 58.0)),
        ("C", (68.0, 54.0), (64.0, 44.0), (64.0, 28.0)),
        ("L", (64.0, 0.0)),
        ("L", (34.0, 0.0)),
        ("L", (34.0, 32.0)),
        ("C", (34.0, 60.0), (48.0, 74.0), (70.0, 84.0)),
        ("C", (84.0, 90.0), (92.0, 100.0), (92.0, 114.0)),
        ("C", (92.0, 130.0), (80.0, 138.0), (64.0, 138.0)),
        ("C", (48.0, 138.0), (40.0, 130.0), (40.0, 116.0)),
        ("L", (12.0, 122.0)),
    ]


def _make_horn_contour() -> List[tuple]:
    """Crisp Vietnamese horn (móc) matching BlitzNeon stroke weight, normalized around (0,0)-(130,175)."""
    return [
        ("M", (0.0, 22.0)),
        ("C", (34.0, 38.0), (54.0, 72.0), (56.0, 122.0)),
        ("C", (57.0, 148.0), (74.0, 168.0), (98.0, 168.0)),
        ("C", (118.0, 168.0), (132.0, 152.0), (132.0, 130.0)),
        ("C", (132.0, 84.0), (94.0, 30.0), (30.0, 0.0)),
        ("L", (0.0, 22.0)),
    ]


def build_blitz_neon_composer(
    unicode_cmap: Dict[int, int],
    cs_items: List[bytes],
    full_hmtx: List[Tuple[int, int]],
):
    """Build native-contour composer for BlitzNeon.bfotf's hollow CFF outlines."""
    def get_cnts(ch: str) -> List[List[tuple]]:
        g = unicode_cmap[ord(ch)]
        return parse_t2_contours(cs_items[g], [], [])

    def get_adv(ch: str) -> Tuple[int, int]:
        return full_hmtx[unicode_cmap[ord(ch)]]

    def extract_top_mark(ch: str, ymin_thresh: float) -> List[List[tuple]]:
        out = []
        for c in get_cnts(ch):
            x0, y0, x1, y1 = contour_bbox(c)
            if y0 > ymin_thresh and (x1 - x0 > 5.0 or y1 - y0 > 5.0):
                out.append(c)
        return out

    def normalize_origin(cnts: List[List[tuple]]) -> Tuple[List[List[tuple]], Tuple[float, float, float, float]]:
        bb = bbox_from_cmds(flatten_contours(cnts))
        assert bb is not None
        x0, y0, x1, y1 = bb
        return transform_contours(cnts, 1.0, 1.0, -x0, -y0), (0.0, 0.0, x1 - x0, y1 - y0)

    # Extract REAL hollow diacritic contours straight from BlitzNeon's own glyphs
    marks_raw: Dict[str, List[List[tuple]]] = {
        "\u0300": extract_top_mark("À", 804),  # grave (ymin=808)
        "\u0301": extract_top_mark("Á", 804),  # acute (ymin=808)
        "\u0302": extract_top_mark("Â", 804),  # circumflex (ymin=814)
        "\u0303": extract_top_mark("Ã", 804),  # tilde (ymin=834)
        "\u0306": extract_top_mark("Ă", 804),  # breve (ymin=823)
        "\u0323": [c for c in get_cnts("i") if contour_bbox(c)[1] > 580],  # dot from 'i'
        "\u0309": [_make_hook_above_contour()],  # hook above (dấu hỏi)
        "\u031B": [_make_horn_contour()],  # horn (móc)
    }
    marks: Dict[str, Tuple[List[List[tuple]], float, float]] = {}
    for k, cnts in marks_raw.items():
        if not cnts:
            raise ValueError(f"BlitzNeon failed to extract mark U+{ord(k):04X}")
        norm, (_x0, _y0, w, h) = normalize_origin(cnts)
        marks[k] = (norm, w, h)

    # Extract native hyphen '-' contour for Đ/đ crossbar
    hyphen_norm, (_hx0, _hy0, hyphen_w, hyphen_h) = normalize_origin(get_cnts("-"))

    # Pre-composed native BlitzNeon bases for cleanest hollow geometry
    precomposed = {
        ("A", "\u0302"): "Â",
        ("E", "\u0302"): "Ê",
        ("O", "\u0302"): "Ô",
        ("A", "\u0306"): "Ă",
        ("a", "\u0302"): "â",
        ("e", "\u0302"): "ê",
        ("o", "\u0302"): "ô",
        ("a", "\u0306"): "ă",
    }

    def compose(cp: int) -> Tuple[List[tuple], int, int]:
        ch = chr(cp)
        if cp in (0x0110, 0x0111):  # Đ / đ
            base_ch = "D" if cp == 0x0110 else "d"
            base_cnts = get_cnts(base_ch)
            adv, lsb = get_adv(base_ch)
            if cp == 0x0110:
                bar_sx = 250.0 / max(1.0, hyphen_w)
                bar_sy = 0.72
                bar_tx, bar_ty = -35.0, 345.0
            else:
                bar_sx = 240.0 / max(1.0, hyphen_w)
                bar_sy = 0.65
                bar_tx, bar_ty = 215.0, 565.0
            bar = transform_contours(hyphen_norm, bar_sx, bar_sy, bar_tx, bar_ty)
            return flatten_contours(base_cnts + bar), adv, lsb

        nfd = unicodedata.normalize("NFD", ch)
        base_ch = nfd[0]
        comb = [c for c in nfd[1:]]

        # Use native precomposed BlitzNeon glyph (Â, Ê, Ô, Ă, â, ê, ô, ă) when matching shape mark exists
        shape_mark = next((m for m in comb if m in ("\u0302", "\u0306")), None)
        if shape_mark and (base_ch, shape_mark) in precomposed:
            pc = precomposed[(base_ch, shape_mark)]
            base_cnts = get_cnts(pc)
            adv, lsb = get_adv(pc)
            comb = [m for m in comb if m != shape_mark]
        else:
            base_cnts = get_cnts(base_ch)
            adv, lsb = get_adv(base_ch)
            # Strip dot from lowercase 'i' when adding any upper diacritic
            if base_ch == "i" and any(m in ("\u0300", "\u0301", "\u0302", "\u0303", "\u0306", "\u0309") for m in comb):
                base_cnts = [c for c in base_cnts if contour_bbox(c)[1] <= 580]

        base_bb = bbox_from_cmds(flatten_contours(base_cnts))
        assert base_bb is not None
        bx0, by0, bx1, by1 = base_bb
        bcx = (bx0 + bx1) * 0.5
        out_cnts = list(base_cnts)

        has_horn = "\u031B" in comb
        has_dot = "\u0323" in comb
        upper_marks = [m for m in comb if m not in ("\u031B", "\u0323")]

        if has_horn:
            mc, mw, mh = marks["\u031B"]
            is_upper = base_ch.isupper()
            ms = 1.05 if is_upper else 0.92
            hx = bx1 - mw * ms * 0.35 + (15.0 if base_ch in ("O", "o") else 8.0)
            hy = by1 - mh * ms * 0.72
            out_cnts.extend(transform_contours(mc, ms, ms, hx, hy))
            adv += int(round(mw * ms * 0.48))

        if has_dot:
            mc, mw, mh = marks["\u0323"]
            ds = 0.72
            dx = bcx - (mw * ds) * 0.5
            dy = by0 - mh * ds - 42.0
            out_cnts.extend(transform_contours(mc, ds, ds, dx, dy))

        # Place upper marks (if base already had Â/Ê/Ô/Ă, place secondary tone mark neatly above-right)
        cur_top = by1
        for m in upper_marks:
            mc, mw, mh = marks[m]
            is_stacked = shape_mark is not None
            ms = 0.80 if is_stacked else (0.95 if base_ch.isupper() else 0.90)
            if is_stacked:
                if m == "\u0300":  # grave slightly left
                    mx = bcx - mw * ms * 0.90
                elif m == "\u0301":  # acute slightly right
                    mx = bcx - mw * ms * 0.10
                else:
                    mx = bcx - mw * ms * 0.50
                my = cur_top + 18.0
            else:
                mx = bcx - (mw * ms) * 0.5
                my = cur_top + (38.0 if base_ch.isupper() else 42.0)
            out_cnts.extend(transform_contours(mc, ms, ms, mx, my))
            cur_top = my + mh * ms

        return flatten_contours(out_cnts), max(1, adv), lsb

    return compose


# ---------------------------------------------------------------------------
# Font patching pipeline
# ---------------------------------------------------------------------------

def patch_single_bfotf(raw_bfotf: bytes, src_ttf: TrueTypeFont, font_name: str) -> Tuple[bytes, dict]:
    otf = decode_bfotf(raw_bfotf)
    sfnt_ver, tables = parse_sfnt(otf)

    upm = struct.unpack_from(">H", tables["head"], 18)[0]
    old_num_glyphs = struct.unpack_from(">H", tables["maxp"], 4)[0]
    old_num_hmetrics = struct.unpack_from(">H", tables["hhea"], 34)[0]

    # Parse cmap subtables
    cmap_subs = parse_cmap_table(tables["cmap"])
    unicode_cmap: Dict[int, int] = {}
    for pid, eid, payload in cmap_subs:
        if pid == 3 and eid == 1 and struct.unpack_from(">H", payload, 0)[0] == 4:
            unicode_cmap = read_cmap_fmt4(payload)
            break

    missing_cps = [cp for cp in VIET_ALL if cp not in unicode_cmap]

    # Parse CFF table
    cff = tables["CFF "]
    cff_hdr = cff[: cff[2]]
    name_items, pos = read_cff_index(cff, cff[2])
    top_dict_items, pos = read_cff_index(cff, pos)
    string_items, pos = read_cff_index(cff, pos)
    gsubr_items, _ = read_cff_index(cff, pos)

    top_dict = parse_cff_dict(top_dict_items[0])
    td_map = {op: vals for op, vals in top_dict}
    if (12, 30) in td_map:
        raise ValueError(f"{font_name}: CID-keyed CFF is not expected")

    charset_off = int(decode_cff_num(td_map[15][0]))
    cs_off = int(decode_cff_num(td_map[17][0]))
    priv_size = int(decode_cff_num(td_map[18][0]))
    priv_off = int(decode_cff_num(td_map[18][1]))

    existing_sids = parse_cff_charset(cff, charset_off, old_num_glyphs)
    cs_items, _ = read_cff_index(cff, cs_off)
    if len(cs_items) != old_num_glyphs:
        raise ValueError(
            f"{font_name}: maxp.numGlyphs={old_num_glyphs} != CFF CharStrings={len(cs_items)}"
        )

    # Read Private DICT for defaultWidthX / nominalWidthX / LocalSubrs
    priv_dict_bytes = cff[priv_off : priv_off + priv_size]
    priv_entries = parse_cff_dict(priv_dict_bytes)
    pmap = {op: vals for op, vals in priv_entries}
    default_w = int(decode_cff_num(pmap[20][0])) if 20 in pmap else 0
    nominal_w = int(decode_cff_num(pmap[21][0])) if 21 in pmap else 0
    lsubr_items: List[bytes] = []
    lsubr_blob = b""
    if 19 in pmap:
        lsubr_rel = int(decode_cff_num(pmap[19][0]))
        lsubr_abs = priv_off + lsubr_rel
        lsubr_items, lsubr_end = read_cff_index(cff, lsubr_abs)
        lsubr_blob = cff[priv_off + priv_size : lsubr_end]

    # Expand existing hmtx to full old_num_glyphs (preserving every existing metric verbatim)
    hmtx_raw = tables["hmtx"]
    full_hmtx: List[Tuple[int, int]] = []
    last_adv = 0
    for g in range(old_num_glyphs):
        if g < old_num_hmetrics:
            adv, lsb = struct.unpack_from(">Hh", hmtx_raw, g * 4)
            last_adv = adv
        else:
            adv = last_adv
            lsb = struct.unpack_from(">h", hmtx_raw, old_num_hmetrics * 4 + (g - old_num_hmetrics) * 2)[0]
        full_hmtx.append((adv, lsb))

    # Measure target font's native vertical height, condensation (scale_x), and slant (skew_x)
    base_scale = upm / src_ttf.upm
    target_A_gid = unicode_cmap.get(ord("A"))
    src_A_gid = src_ttf.cmap.get(ord("A"))
    target_o_gid = unicode_cmap.get(ord("o"))
    src_o_gid = src_ttf.cmap.get(ord("o"))

    target_A_ymax = (
        get_t2_glyph_ymax(cs_items[target_A_gid], gsubr_items, lsubr_items)
        if target_A_gid is not None
        else None
    )
    src_A_bbox = (
        bbox_from_cmds(src_ttf.get_glyph_contours_cubic(src_A_gid))
        if src_A_gid is not None
        else None
    )
    if target_A_ymax and src_A_bbox and src_A_bbox[3] > 0:
        scale_y = target_A_ymax / src_A_bbox[3]
    else:
        scale_y = base_scale

    if target_o_gid is not None and src_o_gid is not None:
        target_o_adv = full_hmtx[target_o_gid][0]
        src_o_adv = src_ttf.get_metrics(src_o_gid)[0]
        scale_x = target_o_adv / src_o_adv
    else:
        target_o_adv = None
        src_o_adv = None
        scale_x = scale_y

    skew_x = measure_slant_skew_x(unicode_cmap, cs_items, gsubr_items, lsubr_items)
    is_neon = font_name == "BlitzNeon.bfotf"

    new_string_items = list(string_items)
    new_sids = list(existing_sids)
    new_cs_items = list(cs_items)
    new_cmap = dict(unicode_cmap)
    new_hmtx = list(full_hmtx)

    injected_gids: List[Tuple[int, int]] = []
    if is_neon:
        neon_compose = build_blitz_neon_composer(unicode_cmap, cs_items, full_hmtx)
        for cp in missing_cps:
            cmds, adv, lsb = neon_compose(cp)
            t2_cs = encode_t2_charstring(cmds, adv, default_w, nominal_w)
            if not t2_cs or t2_cs[-1] != 14:
                raise ValueError(f"Invalid generated Type2 charstring for U+{cp:04X}")
            new_gid = len(new_cs_items)
            gname = f"uni{cp:04X}".encode("ascii")
            sid = 391 + len(new_string_items)
            new_string_items.append(gname)
            new_sids.append(sid)
            new_cs_items.append(t2_cs)
            new_hmtx.append((adv, lsb))
            new_cmap[cp] = new_gid
            injected_gids.append((cp, new_gid))
    else:
        # Affine matrix (a, b, c, d, tx, ty): x' = scale_x*x + skew_x*(scale_y*y), y' = scale_y*y
        affine = (scale_x, 0.0, skew_x * scale_y, scale_y, 0.0, 0.0)
        for cp in missing_cps:
            src_gid = src_ttf.cmap.get(cp)
            if src_gid is None:
                raise ValueError(f"Source font missing U+{cp:04X}")
            src_adv, src_lsb = src_ttf.get_metrics(src_gid)
            cmds = src_ttf.get_glyph_contours_cubic(src_gid, affine)
            if not cmds:
                raise ValueError(f"Source font U+{cp:04X} has empty contours")
            adv = max(1, round(src_adv * scale_x))
            lsb = round(src_lsb * scale_x)
            t2_cs = encode_t2_charstring(cmds, adv, default_w, nominal_w)
            if not t2_cs or t2_cs[-1] != 14:
                raise ValueError(f"Invalid generated Type2 charstring for U+{cp:04X}")

            new_gid = len(new_cs_items)
            gname = f"uni{cp:04X}".encode("ascii")
            sid = 391 + len(new_string_items)
            new_string_items.append(gname)
            new_sids.append(sid)
            new_cs_items.append(t2_cs)
            new_hmtx.append((adv, lsb))
            new_cmap[cp] = new_gid
            injected_gids.append((cp, new_gid))

    new_num_glyphs = len(new_cs_items)

    # Rebuild CFF table with fixed 5-byte offsets in Top DICT
    def build_top_dict(c_off: int, cs_o: int, p_sz: int, p_o: int) -> bytes:
        buf = bytearray()
        for op, vals in top_dict:
            if op == 15:
                buf.extend(encode_cff_int32(c_off))
            elif op == 17:
                buf.extend(encode_cff_int32(cs_o))
            elif op == 18:
                buf.extend(encode_cff_int32(p_sz))
                buf.extend(encode_cff_int32(p_o))
            else:
                for v in vals:
                    buf.extend(v)
            buf.extend(encode_cff_op(op))
        return bytes(buf)

    name_idx_b = write_cff_index(name_items)
    str_idx_b = write_cff_index(new_string_items)
    gsubr_idx_b = write_cff_index(gsubr_items)
    charset_b = b"\x00" + struct.pack(f">{len(new_sids)}H", *new_sids)
    cs_idx_b = write_cff_index(new_cs_items)
    priv_tail_b = priv_dict_bytes + lsubr_blob

    dummy_td = write_cff_index([build_top_dict(0, 0, priv_size, 0)])
    prefix_len = len(cff_hdr) + len(name_idx_b) + len(dummy_td) + len(str_idx_b) + len(gsubr_idx_b)
    new_charset_off = prefix_len
    new_cs_off = new_charset_off + len(charset_b)
    new_priv_off = new_cs_off + len(cs_idx_b)
    real_td = write_cff_index([build_top_dict(new_charset_off, new_cs_off, priv_size, new_priv_off)])
    assert len(real_td) == len(dummy_td)

    new_cff = (
        cff_hdr
        + name_idx_b
        + real_td
        + str_idx_b
        + gsubr_idx_b
        + charset_b
        + cs_idx_b
        + priv_tail_b
    )

    # Rebuild SFNT tables
    new_tables = dict(tables)
    new_tables["CFF "] = new_cff

    maxp = bytearray(tables["maxp"])
    struct.pack_into(">H", maxp, 4, new_num_glyphs)
    new_tables["maxp"] = bytes(maxp)

    hhea = bytearray(tables["hhea"])
    struct.pack_into(">H", hhea, 34, new_num_glyphs)
    new_tables["hhea"] = bytes(hhea)

    hmtx_out = bytearray()
    for adv, lsb in new_hmtx:
        hmtx_out.extend(struct.pack(">Hh", adv, lsb))
    new_tables["hmtx"] = bytes(hmtx_out)

    new_fmt4 = build_cmap_fmt4(new_cmap)
    new_cmap_subs = []
    for pid, eid, payload in cmap_subs:
        if (pid, eid) in ((0, 3), (0, 4), (3, 1)):
            new_cmap_subs.append((pid, eid, new_fmt4))
        else:
            new_cmap_subs.append((pid, eid, payload))
    new_tables["cmap"] = build_cmap_table(new_cmap_subs)

    new_otf = build_sfnt(sfnt_ver, new_tables)
    new_bfotf = encode_bfotf(new_otf)

    info = {
        "old_glyphs": old_num_glyphs,
        "new_glyphs": new_num_glyphs,
        "injected": len(injected_gids),
        "injected_gids": injected_gids,
        "target_A_ymax": target_A_ymax,
        "src_A_ymax": src_A_bbox[3] if src_A_bbox else None,
        "target_o_adv": target_o_adv,
        "src_o_adv": src_o_adv,
        "scale_x": scale_x,
        "scale_y": scale_y,
        "skew_x": skew_x,
        "is_neon_native": is_neon,
        "base_scale": base_scale,
    }
    return new_bfotf, info


def verify_patched_bfotf(raw_bfotf: bytes, injected_gids: List[Tuple[int, int]], name: str) -> None:
    otf = decode_bfotf(raw_bfotf)
    _, tables = parse_sfnt(otf)

    # Verify head.checkSumAdjustment
    head = bytearray(tables["head"])
    saved_adj = struct.unpack_from(">I", head, 8)[0]
    head[8:12] = b"\x00\x00\x00\x00"
    test_tables = dict(tables)
    test_tables["head"] = bytes(head)
    rebuilt = build_sfnt(otf[:4], test_tables)
    _, rtables = parse_sfnt(rebuilt)
    assert struct.unpack_from(">I", rtables["head"], 8)[0] == saved_adj, (
        f"{name}: head checkSumAdjustment mismatch"
    )

    num_glyphs = struct.unpack_from(">H", tables["maxp"], 4)[0]
    num_hmetrics = struct.unpack_from(">H", tables["hhea"], 34)[0]
    assert num_glyphs == num_hmetrics, f"{name}: maxp={num_glyphs} != hhea={num_hmetrics}"

    cff = tables["CFF "]
    _, pos = read_cff_index(cff, cff[2])
    top_dict_items, pos = read_cff_index(cff, pos)
    td = {op: vals for op, vals in parse_cff_dict(top_dict_items[0])}
    cs_off = int(decode_cff_num(td[17][0]))
    cs_items, _ = read_cff_index(cff, cs_off)
    assert len(cs_items) == num_glyphs, f"{name}: CFF CharStrings={len(cs_items)} != maxp={num_glyphs}"

    # Verify all Unicode cmap subtables contain 100% of VIET_ALL (134/134)
    checked_subs = 0
    for pid, eid, payload in parse_cmap_table(tables["cmap"]):
        if (pid, eid) in ((0, 3), (3, 1)):
            mp = read_cmap_fmt4(payload)
            missing = [cp for cp in VIET_ALL if cp not in mp]
            assert not missing, f"{name} cmap ({pid},{eid}) missing {len(missing)} codepoints"
            checked_subs += 1
    assert checked_subs == 2, f"{name}: expected 2 Unicode cmap subtables, checked {checked_subs}"

    # Verify every injected glyph has non-empty charstring ending in endchar & positive advanceWidth
    hmtx = tables["hmtx"]
    for cp, gid in injected_gids:
        cs = cs_items[gid]
        assert len(cs) >= 2 and cs[-1] == 14, f"{name}: bad charstring for U+{cp:04X} gid={gid}"
        adv, _lsb = struct.unpack_from(">Hh", hmtx, gid * 4)
        assert adv > 0, f"{name}: non-positive advanceWidth for U+{cp:04X} gid={gid}: {adv}"


def main() -> int:
    parser = argparse.ArgumentParser(description="Patch Blitz*.bfotf fonts with Vietnamese glyphs")
    parser.add_argument("--romfs", type=Path, default=DEFAULT_ROMFS)
    parser.add_argument("--mods", type=Path, default=DEFAULT_MODS)
    args = parser.parse_args()

    src_szs_path = args.romfs / "Font" / "ScalableFont.szs"
    out_szs_path = (
        args.mods / "vn-mod" / "atmosphere" / "contents" / TITLE_ID / "romfs" / "Font" / "ScalableFont.szs"
    )
    out_szs_path.parent.mkdir(parents=True, exist_ok=True)

    raw_szs = src_szs_path.read_bytes()
    sarc_in = oead.Sarc(oead.yaz0.decompress(raw_szs))
    orig_files = {f.name: bytes(f.data) for f in sarc_in.get_files()}

    # Cache loaded source TrueType fonts
    ttf_cache: Dict[Path, TrueTypeFont] = {}
    out_files = dict(orig_files)
    infos: Dict[str, dict] = {}

    for bfotf_name, ttf_path in FONT_SOURCES.items():
        if ttf_path not in ttf_cache:
            ttf_cache[ttf_path] = TrueTypeFont(ttf_path)
        patched_bytes, info = patch_single_bfotf(orig_files[bfotf_name], ttf_cache[ttf_path], bfotf_name)
        out_files[bfotf_name] = patched_bytes
        infos[bfotf_name] = info
        if info["is_neon_native"]:
            print(
                f"PATCHED {bfotf_name}: {info['old_glyphs']} -> {info['new_glyphs']} glyphs "
                f"(+{info['injected']} Vietnamese, NATIVE hollow CFF composition from BlitzNeon contours, "
                f"size={len(orig_files[bfotf_name]):,} -> {len(patched_bytes):,}B)"
            )
        else:
            print(
                f"PATCHED {bfotf_name}: {info['old_glyphs']} -> {info['new_glyphs']} glyphs "
                f"(+{info['injected']} Vietnamese, src={ttf_path.name}, "
                f"A_ymax={info['target_A_ymax']}/{info['src_A_ymax']}, "
                f"o_adv={info['target_o_adv']}/{info['src_o_adv']}, "
                f"scale_x={info['scale_x']:.5f}, scale_y={info['scale_y']:.5f}, "
                f"ratio={info['scale_x']/info['scale_y']:.4f}, skew_x={info['skew_x']:.4f}, "
                f"size={len(orig_files[bfotf_name]):,} -> {len(patched_bytes):,}B)"
            )

    # Pack ScalableFont.szs keeping untouched files verbatim
    writer = oead.SarcWriter(sarc_in.get_endianness())
    writer.set_min_alignment(0x100)
    for k, v in out_files.items():
        writer.files[k] = v
    _align, sarc_bytes = writer.write()
    szs_bytes = bytes(oead.yaz0.compress(sarc_bytes, 0x100, 7))
    out_szs_path.write_bytes(szs_bytes)

    # Reload from disk and verify everything end-to-end
    reloaded_sarc = oead.Sarc(oead.yaz0.decompress(out_szs_path.read_bytes()))
    reloaded_files = {f.name: bytes(f.data) for f in reloaded_sarc.get_files()}
    assert set(reloaded_files.keys()) == set(orig_files.keys())

    for bfotf_name, info in infos.items():
        verify_patched_bfotf(reloaded_files[bfotf_name], info["injected_gids"], bfotf_name)
        print(
            f"VERIFIED {bfotf_name}: {len(VIET_ALL)}/{len(VIET_ALL)} Vietnamese cmap OK, "
            f"{info['injected']} injected charstrings OK, maxp==CFF==hhea={info['new_glyphs']}, "
            f"checksums OK"
        )

    for untouched in ("FOT-KurokaneStd-EB.bfotf", "FOT-RowdyStd-EB.bfotf", "BlitzNeon.bfcpx"):
        assert reloaded_files[untouched] == orig_files[untouched], f"{untouched} was modified!"
        print(f"UNTOUCHED {untouched}: byte-identical ({len(orig_files[untouched]):,}B)")

    print(f"WROTE {out_szs_path} ({len(szs_bytes):,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
