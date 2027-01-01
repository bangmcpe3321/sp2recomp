#!/usr/bin/env python3
"""Generate local Splatoon 2 v5.5.2 BCAT schedule BYAML v2 files (vsdata & coopdata).

All keys, version caps, date format, and rule strings were verified directly from
Splatoon 2 v5.5.2 (`code_054.cpp`, `code_055.cpp`, `code_056.cpp`, `code_012.cpp`)
and `bcat-us-4058/fesdata/Festival.byaml` (BYAML v2 little-endian "YB").
"""
from __future__ import annotations

import argparse
from datetime import datetime, timedelta, timezone
from pathlib import Path
import struct
from typing import Any

# Node types (Nintendo BYAML v2)
TYPE_STRING = 0xA0
TYPE_ARRAY = 0xC0
TYPE_HASH = 0xC1
TYPE_STR_TABLE = 0xC2
TYPE_BOOL = 0xD0
TYPE_INT = 0xD1
TYPE_FLOAT = 0xD2
TYPE_UINT = 0xD3
TYPE_NULL = 0xFF

# Real Splatoon 2 Versus stage IDs (Turf War / Ranked / League, 0..22)
VERSUS_STAGES = list(range(23))
RANKED_RULES = ["cVar", "cVlf", "cVgl", "cVcl"]  # Splat Zones, Tower Control, Rainmaker, Clam Blitz
COOP_STAGES = [5000, 5001, 5002, 5003, 5004]  # Spawning Grounds .. Ruins of Ark Polaris
COOP_WEAPONS = [0, 10, 20, 30]  # Splattershot, Splat Roller, Splat Charger, Slosher


def _align4(buf: bytearray) -> None:
    while len(buf) % 4:
        buf.append(0)


def _encode_str_table(strings: list[str]) -> bytes:
    out = bytearray()
    count = len(strings)
    out += struct.pack("<I", TYPE_STR_TABLE | (count << 8))
    encoded = [s.encode("utf-8") + b"\x00" for s in strings]
    header_size = 4 + (count + 1) * 4
    offsets = [header_size]
    for b in encoded:
        offsets.append(offsets[-1] + len(b))
    for off in offsets:
        out += struct.pack("<I", off)
    for b in encoded:
        out += b
    _align4(out)
    return bytes(out)


def encode_byaml_v2(root: dict | list) -> bytes:
    hash_keys: set[str] = set()
    str_vals: set[str] = set()

    def collect(node: Any) -> None:
        if isinstance(node, dict):
            for k, v in node.items():
                hash_keys.add(str(k))
                collect(v)
        elif isinstance(node, list):
            for v in node:
                collect(v)
        elif isinstance(node, str):
            str_vals.add(node)

    collect(root)
    sorted_keys = sorted(hash_keys, key=lambda s: s.encode("utf-8"))
    sorted_strs = sorted(str_vals, key=lambda s: s.encode("utf-8"))
    key_index = {k: i for i, k in enumerate(sorted_keys)}
    str_index = {s: i for i, s in enumerate(sorted_strs)}

    buf = bytearray(16)  # header placeholder
    hash_off = len(buf)
    buf += _encode_str_table(sorted_keys)
    str_off = len(buf)
    buf += _encode_str_table(sorted_strs)

    def write_value(node: Any) -> tuple[int, int]:
        if node is None:
            return TYPE_NULL, 0
        if isinstance(node, bool):
            return TYPE_BOOL, 1 if node else 0
        if isinstance(node, int):
            return TYPE_INT, node & 0xFFFFFFFF
        if isinstance(node, float):
            return TYPE_FLOAT, struct.unpack("<I", struct.pack("<f", node))[0]
        if isinstance(node, str):
            return TYPE_STRING, str_index[node]
        if isinstance(node, list):
            return TYPE_ARRAY, write_array(node)
        if isinstance(node, dict):
            return TYPE_HASH, write_hash(node)
        raise TypeError(f"Unsupported BYAML value type: {type(node)!r}")

    def write_array(arr: list[Any]) -> int:
        node_off = len(buf)
        count = len(arr)
        buf.extend(struct.pack("<I", TYPE_ARRAY | (count << 8)))
        types_pos = len(buf)
        buf.extend(bytes(count))
        _align4(buf)
        vals_pos = len(buf)
        buf.extend(bytes(count * 4))
        for i, item in enumerate(arr):
            t, v = write_value(item)
            buf[types_pos + i] = t
            struct.pack_into("<I", buf, vals_pos + i * 4, v)
        return node_off

    def write_hash(obj: dict[str, Any]) -> int:
        node_off = len(buf)
        items = sorted(obj.items(), key=lambda kv: key_index[str(kv[0])])
        count = len(items)
        buf.extend(struct.pack("<I", TYPE_HASH | (count << 8)))
        entries_pos = len(buf)
        buf.extend(bytes(count * 8))
        for i, (k, val) in enumerate(items):
            t, v = write_value(val)
            ki = key_index[str(k)]
            pos = entries_pos + i * 8
            buf[pos : pos + 3] = ki.to_bytes(3, "little")
            buf[pos + 3] = t
            struct.pack_into("<I", buf, pos + 4, v)
        return node_off

    if isinstance(root, dict):
        root_off = write_hash(root)
    elif isinstance(root, list):
        root_off = write_array(root)
    else:
        raise TypeError("BYAML root must be dict or list")

    struct.pack_into("<2sHIII", buf, 0, b"YB", 2, hash_off, str_off, root_off)
    return bytes(buf)


def decode_byaml_v2(data: bytes) -> Any:
    magic, ver, hash_off, str_off, root_off = struct.unpack_from("<2sHIII", data, 0)
    if magic != b"YB" or ver != 2:
        raise ValueError(f"Expected BYAML v2 LE ('YB', 2), got ({magic!r}, {ver})")

    def read_str_table(off: int) -> list[str]:
        if off == 0:
            return []
        header = struct.unpack_from("<I", data, off)[0]
        if (header & 0xFF) != TYPE_STR_TABLE:
            raise ValueError(f"Expected string table at 0x{off:x}, got 0x{header & 0xFF:02x}")
        count = header >> 8
        offs = struct.unpack_from(f"<{count + 1}I", data, off + 4)
        return [
            data[off + offs[i] : off + offs[i + 1]].split(b"\x00", 1)[0].decode("utf-8")
            for i in range(count)
        ]

    hash_keys = read_str_table(hash_off)
    str_vals = read_str_table(str_off)

    def read_val(ntype: int, raw: int) -> Any:
        if ntype == TYPE_NULL:
            return None
        if ntype == TYPE_BOOL:
            return raw != 0
        if ntype == TYPE_INT:
            return struct.unpack("<i", struct.pack("<I", raw))[0]
        if ntype == TYPE_UINT:
            return raw
        if ntype == TYPE_FLOAT:
            return struct.unpack("<f", struct.pack("<I", raw))[0]
        if ntype == TYPE_STRING:
            return str_vals[raw]
        if ntype in (TYPE_ARRAY, TYPE_HASH):
            return read_container(raw)
        raise ValueError(f"Unsupported BYAML node type: 0x{ntype:02x}")

    def read_container(off: int) -> Any:
        header = struct.unpack_from("<I", data, off)[0]
        ntype = header & 0xFF
        count = header >> 8
        if ntype == TYPE_ARRAY:
            types = data[off + 4 : off + 4 + count]
            vals_off = (off + 4 + count + 3) & ~3
            return [
                read_val(types[i], struct.unpack_from("<I", data, vals_off + i * 4)[0])
                for i in range(count)
            ]
        if ntype == TYPE_HASH:
            out: dict[str, Any] = {}
            for i in range(count):
                pos = off + 4 + i * 8
                ki = int.from_bytes(data[pos : pos + 3], "little")
                vtype = data[pos + 3]
                raw = struct.unpack_from("<I", data, pos + 4)[0]
                out[hash_keys[ki]] = read_val(vtype, raw)
            return out
        raise ValueError(f"Expected container node at 0x{off:x}, got 0x{ntype:02x}")

    return read_container(root_off)


def fmt_iso(dt: datetime) -> str:
    return dt.astimezone(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S+00:00")


def build_vs_setting(
    start_year: int = 2017,
    end_year: int = 2030,
    fine_start: datetime | None = None,
    fine_end: datetime | None = None,
) -> dict[str, Any]:
    if fine_start is None:
        fine_start = datetime(2026, 12, 1, 0, 0, tzinfo=timezone.utc)
    if fine_end is None:
        fine_end = datetime(2027, 2, 1, 0, 0, tzinfo=timezone.utc)

    phases: list[dict[str, Any]] = []
    # Exact 2-hour rotations across active window (current + next month)
    cur = fine_start
    idx = 0
    seen_dt: set[str] = set()
    while cur < fine_end:
        s0 = VERSUS_STAGES[idx % len(VERSUS_STAGES)]
        s1 = VERSUS_STAGES[(idx + 1) % len(VERSUS_STAGES)]
        g0 = VERSUS_STAGES[(idx + 2) % len(VERSUS_STAGES)]
        g1 = VERSUS_STAGES[(idx + 3) % len(VERSUS_STAGES)]
        l0 = VERSUS_STAGES[(idx + 4) % len(VERSUS_STAGES)]
        l1 = VERSUS_STAGES[(idx + 5) % len(VERSUS_STAGES)]
        ts = fmt_iso(cur)
        seen_dt.add(ts)
        phases.append({
            "DateTime": ts,
            "Regular": {"Rule": "cPnt", "MapID0": s0, "MapID1": s1},
            "Gachi": {"Rule": RANKED_RULES[idx % len(RANKED_RULES)], "MapID0": g0, "MapID1": g1},
            "League": {"Rule": RANKED_RULES[(idx + 1) % len(RANKED_RULES)], "MapID0": l0, "MapID1": l1},
        })
        cur += timedelta(hours=2)
        idx += 1

    # Also emit daily 00:00:00 UTC anchors spanning start_year..end_year
    day = datetime(start_year, 1, 1, 0, 0, tzinfo=timezone.utc)
    end_dt = datetime(end_year, 12, 31, 0, 0, tzinfo=timezone.utc)
    while day <= end_dt:
        ts = fmt_iso(day)
        if ts not in seen_dt:
            s0 = VERSUS_STAGES[idx % len(VERSUS_STAGES)]
            s1 = VERSUS_STAGES[(idx + 1) % len(VERSUS_STAGES)]
            phases.append({
                "DateTime": ts,
                "Regular": {"Rule": "cPnt", "MapID0": s0, "MapID1": s1},
                "Gachi": {"Rule": RANKED_RULES[idx % len(RANKED_RULES)], "MapID0": s0, "MapID1": s1},
                "League": {"Rule": RANKED_RULES[(idx + 1) % len(RANKED_RULES)], "MapID0": s0, "MapID1": s1},
            })
            idx += 1
        day += timedelta(days=1)

    phases.sort(key=lambda p: p["DateTime"])

    all_rules = ("cPnt", "cVgl", "cVar", "cVlf", "cVcl")
    rule_weights = {r: 1 for r in all_rules}

    def make_stage_pool() -> dict[str, list[int]]:
        return {"Like": list(VERSUS_STAGES), "Dislike": [], "Forbidden": []}

    def make_seed(extra: dict[str, Any]) -> dict[str, Any]:
        seed: dict[str, Any] = {
            "MaxNonAppearanceRate": 50,
            "UnappearRuleWeight": 1,
            "GachiRuleWeight": dict(rule_weights),
            "LeagueRuleWeight": dict(rule_weights),
            "HeavyRotationStages": [VERSUS_STAGES[0], VERSUS_STAGES[1]],
            "RegularStage": make_stage_pool(),
            "GachiRuleStage": {r: make_stage_pool() for r in all_rules},
            "LeagueRuleStage": {r: make_stage_pool() for r in all_rules},
        }
        seed.update(extra)
        return seed

    phases_seeds = [
        make_seed({"DateTime": f"{start_year}-01-01T00:00:00+00:00"}),
        make_seed({"DateTime": f"{end_year}-12-31T00:00:00+00:00"}),
    ]
    loop_seeds = [
        make_seed({"LoopMonth": 1}),
    ]

    return {
        "Version": 26,
        "StartDateTime": f"{start_year}-01-01T00:00:00+00:00",
        "ExtEdgeStagesStartMonth": f"{start_year}-01-01T00:00:00+00:00",
        "IsCalicoUnavailable": False,
        "RuleFirstAppear": [
            {"DateTime": f"{start_year}-01-01T00:00:00+00:00", "Rule": r}
            for r in all_rules
        ],
        "MapFirstAppear": [
            {"DateTime": f"{start_year}-01-01T00:00:00+00:00", "MapID": m}
            for m in VERSUS_STAGES
        ],
        "WeaponUnlock": [],
        "PhasesSeeds": phases_seeds,
        "LoopSeeds": loop_seeds,
        "Phases": phases,
    }


def build_coop_setting(start_year: int = 2017, end_year: int = 2030) -> dict[str, Any]:
    phases: list[dict[str, Any]] = []
    cur = datetime(start_year, 1, 1, 0, 0, tzinfo=timezone.utc)
    end_dt = datetime(end_year + 1, 1, 1, 0, 0, tzinfo=timezone.utc)
    idx = 0
    while cur < end_dt:
        nxt = min(cur + timedelta(days=30), end_dt)
        phases.append({
            "StartDateTime": fmt_iso(cur),
            "EndDateTime": fmt_iso(nxt),
            "StageID": COOP_STAGES[idx % len(COOP_STAGES)],
            "WeaponSets": list(COOP_WEAPONS),
            "RareWeaponID": -1,
        })
        cur = nxt
        idx += 1
    return {
        "Version": 26,
        "MonthlyRewardGears": [],
        "Phases": phases,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out-dir", type=Path, required=True, help="Output BCAT root directory (will create vsdata/ and coopdata/)")
    ap.add_argument("--verify-festival", type=Path, default=None, help="Optional Festival.byaml path to sanity-check decoder")
    args = ap.parse_args()

    out_dir: Path = args.out_dir
    vs_dir = out_dir / "vsdata"
    coop_dir = out_dir / "coopdata"
    vs_dir.mkdir(parents=True, exist_ok=True)
    coop_dir.mkdir(parents=True, exist_ok=True)

    vs_doc = build_vs_setting()
    vs_bytes = encode_byaml_v2(vs_doc)
    vs_path = vs_dir / "VSSetting_0.byaml"
    vs_path.write_bytes(vs_bytes)
    vs_rt = decode_byaml_v2(vs_bytes)
    assert vs_rt == vs_doc, "VSSetting_0.byaml round-trip mismatch"
    assert vs_rt["Version"] <= 0x1A
    assert len(vs_rt["Phases"]) > 0
    assert len(vs_rt["PhasesSeeds"]) >= 2
    assert len(vs_rt["LoopSeeds"]) >= 1
    assert all(len(s["RegularStage"]["Like"]) > 0 for s in vs_rt["PhasesSeeds"])
    assert all(len(s["RegularStage"]["Like"]) > 0 for s in vs_rt["LoopSeeds"])

    coop_doc = build_coop_setting()
    coop_bytes = encode_byaml_v2(coop_doc)
    coop_path = coop_dir / "CoopSetting.byaml"
    coop_path.write_bytes(coop_bytes)
    coop_rt = decode_byaml_v2(coop_bytes)
    assert coop_rt == coop_doc, "CoopSetting.byaml round-trip mismatch"
    assert coop_rt["Version"] < 0x1B
    assert all(len(p["WeaponSets"]) == 4 for p in coop_rt["Phases"])

    print(
        f"OK vsdata/VSSetting_0.byaml: {len(vs_bytes)} bytes, "
        f"{len(vs_rt['Phases'])} phases, "
        f"{len(vs_rt['PhasesSeeds'])} PhasesSeeds, "
        f"{len(vs_rt['LoopSeeds'])} LoopSeeds"
    )
    print(f"OK coopdata/CoopSetting.byaml: {len(coop_bytes)} bytes, {len(coop_rt['Phases'])} phases")

    if args.verify_festival:
        fes = decode_byaml_v2(args.verify_festival.read_bytes())
        print(f"OK verified Festival.byaml: keys={sorted(fes.keys())[:8]}... FestivalId={fes.get('FestivalId')}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
