#!/usr/bin/env python3
"""Pure-Python KCL v2 (0x00000202 LE) -> 3D NavGraph (.nav SP2N) baker for Splatoon 2 Versus stages."""

from collections import deque
import math
import os
import struct
import sys

ROOT = r"C:\Users\Hexa\.codex\worktrees\sp2-pipeline-prewarm-20261210\sp2recomp"
ROMFS_DIR = r"D:\nintendo\hactool-1.4.0-win\s2_update_v552\romfs"
MODEL_DIR = os.path.join(ROMFS_DIR, "Model")
MAP_PACK = os.path.join(ROMFS_DIR, "Pack", "Map.pack")
OUT_DIR = os.path.join(ROOT, "v552", "build", "mods", "local-delivery-20261221", "versus-nav")

MAX_NODES = 1024
MAX_EDGES = 32768
CELL_Y = 28.0
MIN_FLOOR_NY = 0.72
WALL_MAX_ABS_NY = 0.55
MIN_TRI_AREA = 25.0
MIN_WALL_AREA = 10.0
WALL_CELL_XZ = 120.0
MAX_CLIMB_DY = 58.0
KILLBOX_MARGIN_Y = 20.0
CLEARANCE_MIN_Y = 6.0
CLEARANCE_MAX_Y = 34.0
SUPPORT_OFFSET = 14.0
SUPPORT_TOL_Y = 14.0

EDGE_WALK = 0
EDGE_CLIMB = 1
EDGE_DROP = 2


def unyaz0(data: bytes) -> bytes:
    if data[:4] != b"Yaz0":
        raise ValueError(f"Expected Yaz0 magic, got {data[:4]!r}")
    out_len = struct.unpack_from(">I", data, 4)[0]
    out = bytearray()
    src = 16
    data_len = len(data)
    while len(out) < out_len and src < data_len:
        code = data[src]
        src += 1
        if code == 0xFF:
            out.extend(data[src : src + 8])
            src += 8
            continue
        for bit in range(7, -1, -1):
            if len(out) >= out_len:
                break
            if (code >> bit) & 1:
                out.append(data[src])
                src += 1
            else:
                b1 = data[src]
                b2 = data[src + 1]
                src += 2
                dist = ((b1 & 0x0F) << 8) | b2
                n = b1 >> 4
                if n == 0:
                    n = data[src] + 0x12
                    src += 1
                else:
                    n += 2
                start = len(out) - dist - 1
                if dist + 1 >= n:
                    out.extend(out[start : start + n])
                else:
                    chunk = out[start:]
                    while n > 0:
                        take = min(n, len(chunk))
                        out.extend(chunk[:take])
                        n -= take
    return bytes(out[:out_len])


def read_sarc(data: bytes) -> dict[str, bytes]:
    if data[:4] != b"SARC":
        raise ValueError(f"Expected SARC magic, got {data[:4]!r}")
    bom = struct.unpack_from("<H", data, 6)[0]
    endian = "<" if bom == 0xFEFF else ">"
    hdr_len = struct.unpack_from(f"{endian}H", data, 4)[0]
    _, data_off = struct.unpack_from(f"{endian}II", data, 8)
    if data[hdr_len : hdr_len + 4] != b"SFAT":
        raise ValueError("Missing SFAT section")
    sfat_hdr, node_cnt, _ = struct.unpack_from(f"{endian}HHI", data, hdr_len + 4)
    nodes_off = hdr_len + sfat_hdr
    sfnt_off = nodes_off + node_cnt * 16
    if data[sfnt_off : sfnt_off + 4] != b"SFNT":
        raise ValueError("Missing SFNT section")
    names_off = sfnt_off + 8
    entries = {}
    for i in range(node_cnt):
        _, attr, s, e = struct.unpack_from(f"{endian}IIII", data, nodes_off + i * 16)
        name_off = (attr & 0x00FFFFFF) * 4
        end = data.index(b"\x00", names_off + name_off)
        name = data[names_off + name_off : end].decode("utf-8", "replace")
        entries[name] = data[data_off + s : data_off + e]
    return entries


def get_versus_stages() -> list[str]:
    with open(MAP_PACK, "rb") as f:
        sarc = read_sarc(f.read())
    stages = []
    for key in sorted(sarc.keys()):
        if not key.endswith("_Vss.szs"):
            continue
        base = key.rsplit("/", 1)[-1][:-8]
        if base.startswith("Fld_Deli_Octa"):
            continue
        model_path = os.path.join(MODEL_DIR, f"{base}.Nin_NX_NVN.szs")
        if os.path.exists(model_path):
            stages.append(base)
    return stages


def parse_byaml(data: bytes):
    magic = data[:2]
    if magic == b"BY":
        endian = ">"
    elif magic == b"YB":
        endian = "<"
    else:
        raise ValueError(f"Bad BYAML magic: {magic!r}")
    _ver, hash_off, str_off, root_off = struct.unpack_from(f"{endian}HIII", data, 2)

    def read_str_table(off):
        if off == 0:
            return []
        raw_hdr = struct.unpack_from(f"{endian}I", data, off)[0]
        cnt = (raw_hdr & 0x00FFFFFF) if endian == ">" else (raw_hdr >> 8)
        res = []
        for i in range(cnt):
            rel = struct.unpack_from(f"{endian}I", data, off + 4 + i * 4)[0]
            end = data.index(b"\x00", off + rel)
            res.append(data[off + rel : end].decode("utf-8", "replace"))
        return res

    keys = read_str_table(hash_off)
    strs = read_str_table(str_off)

    def read_node(ntype, val):
        if ntype == 0xA0:
            return strs[val]
        elif ntype == 0xC0:
            if val == 0:
                return []
            raw_hdr = struct.unpack_from(f"{endian}I", data, val)[0]
            cnt = (raw_hdr & 0x00FFFFFF) if endian == ">" else (raw_hdr >> 8)
            types_off = val + 4
            vals_off = types_off + ((cnt + 3) & ~3)
            out = []
            for i in range(cnt):
                t = data[types_off + i]
                v = struct.unpack_from(f"{endian}I", data, vals_off + i * 4)[0]
                out.append(read_node(t, v))
            return out
        elif ntype == 0xC1:
            if val == 0:
                return {}
            raw_hdr = struct.unpack_from(f"{endian}I", data, val)[0]
            cnt = (raw_hdr & 0x00FFFFFF) if endian == ">" else (raw_hdr >> 8)
            out = {}
            for i in range(cnt):
                eo = val + 4 + i * 8
                raw = struct.unpack_from(f"{endian}I", data, eo)[0]
                if endian == ">":
                    kidx, t = raw >> 8, raw & 0xFF
                else:
                    kidx, t = raw & 0x00FFFFFF, raw >> 24
                v = struct.unpack_from(f"{endian}I", data, eo + 4)[0]
                out[keys[kidx]] = read_node(t, v)
            return out
        elif ntype == 0xD0:
            return val != 0
        elif ntype == 0xD1:
            return struct.unpack(f"{endian}i", struct.pack(f"{endian}I", val))[0]
        elif ntype == 0xD2:
            return struct.unpack(f"{endian}f", struct.pack(f"{endian}I", val))[0]
        elif ntype == 0xD3:
            return val
        elif ntype == 0xFF:
            return None
        return None

    return read_node(data[root_off], root_off)


OBJ_EXACT_NAMES = {
    "RespawnPos",
    "PaintTargetArea",
    "Obj_VictoryClamSpawnPoint",
    "PatchArea",
    "Obj_VictoryClamBankEmitArea",
}


def _is_playable_obj_name(name: str) -> bool:
    if not name or name.startswith("Camera") or name.startswith("Spectator"):
        return False
    return name in OBJ_EXACT_NAMES or name.startswith("Gachihoko") or name.startswith("Area_")


def load_stage_meta(map_pack_sarc: dict[str, bytes]):
    spawns_by_stage = {}
    bounds_by_stage = {}
    for key, val in map_pack_sarc.items():
        if not key.endswith("_Vss.szs"):
            continue
        stage = key.rsplit("/", 1)[-1][:-8]
        if stage.startswith("Fld_Deli_Octa"):
            continue
        try:
            sarc = read_sarc(unyaz0(val))
            byaml_keys = [k for k in sarc if k.endswith(".byaml")]
            if not byaml_keys:
                continue
            root = parse_byaml(sarc[byaml_keys[0]])
            objs = root.get("Objs", []) if isinstance(root, dict) else []
            team_pos = {}
            obj_pts = []
            for obj in objs:
                if not isinstance(obj, dict):
                    continue
                uname = str(obj.get("UnitConfigName", ""))
                t = obj.get("Translate")
                if not isinstance(t, dict):
                    continue
                pt = (float(t["X"]), float(t["Y"]), float(t["Z"]))
                if uname == "RespawnPos":
                    team = obj.get("Team")
                    if team in (0, 1) and team not in team_pos:
                        team_pos[team] = pt
                if _is_playable_obj_name(uname):
                    obj_pts.append(pt)
            if 0 in team_pos and 1 in team_pos:
                spawns_by_stage[stage] = (team_pos[0], team_pos[1])
            if obj_pts:
                xs = [p[0] for p in obj_pts]
                ys = [p[1] for p in obj_pts]
                zs = [p[2] for p in obj_pts]
                bounds_by_stage[stage] = (
                    min(xs) - 260.0, max(xs) + 260.0,
                    min(ys) - 45.0, max(ys),
                    min(zs) - 260.0, max(zs) + 260.0,
                )
        except Exception as e:
            print(f"WARNING: failed to parse BYAML meta for {stage}: {e}", file=sys.stderr)
    return spawns_by_stage, bounds_by_stage


def _cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def parse_kcl_walkable_tris(kcl: bytes, obj_bounds=None, walls_only: bool = False):
    ver, _, mod_arr_off, mod_cnt = struct.unpack_from("<IIII", kcl, 0)
    if ver != 0x00000202:
        raise ValueError(f"Unsupported KCL version: 0x{ver:08x}")
    min_x, min_y, min_z = struct.unpack_from("<fff", kcl, 0x10)
    max_x, max_y, max_z = struct.unpack_from("<fff", kcl, 0x1C)
    eps = 1.0
    if obj_bounds is not None:
        bmin_x, bmax_x, bmin_y, _bmax_y, bmin_z, bmax_z = obj_bounds
        floor_min_y = max(min_y, bmin_y)
    else:
        bmin_x, bmax_x = min_x - eps, max_x + eps
        bmin_z, bmax_z = min_z - eps, max_z + eps
        floor_min_y = min_y + KILLBOX_MARGIN_Y

    walkable = []
    walls = []
    solids = []
    for mi in range(mod_cnt):
        moff = struct.unpack_from("<I", kcl, mod_arr_off + mi * 4)[0]
        pos_off, norm_off, prism_off, block_off = struct.unpack_from("<IIII", kcl, moff)

        pos_abs = moff + pos_off
        norm_abs = moff + norm_off
        prism_abs = moff + prism_off
        block_abs = moff + block_off

        n_pos = (norm_abs - pos_abs) // 12
        n_norm = (prism_abs - norm_abs) // 12
        n_prism = (block_abs - prism_abs) // 20

        pos = list(struct.iter_unpack("<fff", kcl[pos_abs : pos_abs + n_pos * 12]))
        norms = list(struct.iter_unpack("<fff", kcl[norm_abs : norm_abs + n_norm * 12]))

        for pi in range(n_prism):
            length, p_i, d_i, na_i, nb_i, nc_i, flag, _gidx = struct.unpack_from(
                "<fHHHHHHI", kcl, prism_abs + pi * 20
            )
            if p_i >= n_pos or d_i >= n_norm or na_i >= n_norm or nb_i >= n_norm or nc_i >= n_norm:
                continue
            fn = norms[d_i]
            is_floor = (not walls_only) and (fn[1] >= MIN_FLOOR_NY)
            is_wall = abs(fn[1]) < WALL_MAX_ABS_NY
            v0 = pos[p_i]
            nA = norms[na_i]
            nB = norms[nb_i]
            nC = norms[nc_i]

            crossA = _cross(nA, fn)
            crossB = _cross(nB, fn)
            d1 = _dot(crossB, nC)
            d2 = _dot(crossA, nC)
            if abs(d1) < 1e-6 or abs(d2) < 1e-6:
                continue
            s1 = length / d1
            s2 = length / d2
            v1 = (v0[0] + crossB[0] * s1, v0[1] + crossB[1] * s1, v0[2] + crossB[2] * s1)
            v2 = (v0[0] + crossA[0] * s2, v0[1] + crossA[1] * s2, v0[2] + crossA[2] * s2)

            cx = (v0[0] + v1[0] + v2[0]) / 3.0
            cy = (v0[1] + v1[1] + v2[1]) / 3.0
            cz = (v0[2] + v1[2] + v2[2]) / 3.0
            if not (min_x - eps <= cx <= max_x + eps and min_y - eps <= cy <= max_y + eps and min_z - eps <= cz <= max_z + eps):
                continue

            e1 = (v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2])
            e2 = (v2[0] - v0[0], v2[1] - v0[1], v2[2] - v0[2])
            cr = _cross(e1, e2)
            area = 0.5 * math.sqrt(cr[0] * cr[0] + cr[1] * cr[1] + cr[2] * cr[2])
            if area >= MIN_WALL_AREA and (walls_only or (bmin_x <= cx <= bmax_x and bmin_z <= cz <= bmax_z)):
                solids.append((v0, v1, v2, (cx, cy, cz), area))
            if is_floor:
                if (
                    cy >= floor_min_y
                    and bmin_x <= cx <= bmax_x
                    and bmin_z <= cz <= bmax_z
                    and area >= MIN_TRI_AREA
                ):
                    walkable.append((v0, v1, v2, (cx, cy, cz), area))
            elif is_wall and area >= MIN_WALL_AREA:
                wmin_x = min(v0[0], v1[0], v2[0])
                wmax_x = max(v0[0], v1[0], v2[0])
                wmin_y = min(v0[1], v1[1], v2[1])
                wmax_y = max(v0[1], v1[1], v2[1])
                wmin_z = min(v0[2], v1[2], v2[2])
                wmax_z = max(v0[2], v1[2], v2[2])
                walls.append((v0, v1, v2, wmin_x, wmax_x, wmin_y, wmax_y, wmin_z, wmax_z, flag))
    return walkable, walls, solids, (min_x, min_y, min_z), (max_x, max_y, max_z)


def build_wall_grid(walls, cell_xz: float = WALL_CELL_XZ):
    grid = {}
    inv = 1.0 / cell_xz
    for idx, w in enumerate(walls):
        gx0 = math.floor(w[3] * inv)
        gx1 = math.floor(w[4] * inv)
        gz0 = math.floor(w[7] * inv)
        gz1 = math.floor(w[8] * inv)
        for gx in range(gx0, gx1 + 1):
            for gz in range(gz0, gz1 + 1):
                grid.setdefault((gx, gz), []).append(idx)
    return grid


def _seg_hits_tri(ox, oy, oz, dx, dy, dz, v0, v1, v2) -> bool:
    e1x = v1[0] - v0[0]
    e1y = v1[1] - v0[1]
    e1z = v1[2] - v0[2]
    e2x = v2[0] - v0[0]
    e2y = v2[1] - v0[1]
    e2z = v2[2] - v0[2]

    hx = dy * e2z - dz * e2y
    hy = dz * e2x - dx * e2z
    hz = dx * e2y - dy * e2x
    a = e1x * hx + e1y * hy + e1z * hz
    if -1e-7 < a < 1e-7:
        return False
    f = 1.0 / a
    sx = ox - v0[0]
    sy = oy - v0[1]
    sz = oz - v0[2]
    u = f * (sx * hx + sy * hy + sz * hz)
    if u < -1e-4 or u > 1.0 + 1e-4:
        return False

    qx = sy * e1z - sz * e1y
    qy = sz * e1x - sx * e1z
    qz = sx * e1y - sy * e1x
    v = f * (dx * qx + dy * qy + dz * qz)
    if v < -1e-4 or u + v > 1.0 + 1e-4:
        return False

    t = f * (e2x * qx + e2y * qy + e2z * qz)
    return 0.08 < t < 0.92


def segment_hit_wall_flags(ax, ay, az, bx, by, bz, walls, wall_grid, cell_xz: float = WALL_CELL_XZ):
    sx0 = ax if ax < bx else bx
    sx1 = bx if ax < bx else ax
    sy0 = ay if ay < by else by
    sy1 = by if ay < by else ay
    sz0 = az if az < bz else bz
    sz1 = bz if az < bz else az

    inv = 1.0 / cell_xz
    gx0 = math.floor(sx0 * inv)
    gx1 = math.floor(sx1 * inv)
    gz0 = math.floor(sz0 * inv)
    gz1 = math.floor(sz1 * inv)

    dx = bx - ax
    dy = by - ay
    dz = bz - az

    single_cell = (gx0 == gx1 and gz0 == gz1)
    seen = None if single_cell else set()
    hits = []
    for gx in range(gx0, gx1 + 1):
        for gz in range(gz0, gz1 + 1):
            cand = wall_grid.get((gx, gz))
            if not cand:
                continue
            for idx in cand:
                if seen is not None:
                    if idx in seen:
                        continue
                    seen.add(idx)
                w = walls[idx]
                if w[4] < sx0 or w[3] > sx1 or w[6] < sy0 or w[5] > sy1 or w[8] < sz0 or w[7] > sz1:
                    continue
                if _seg_hits_tri(ax, ay, az, dx, dy, dz, w[0], w[1], w[2]):
                    hits.append(w[9])
    return hits


def segment_blocked_by_wall(ax, ay, az, bx, by, bz, walls, wall_grid, cell_xz: float = WALL_CELL_XZ) -> bool:
    sx0 = ax if ax < bx else bx
    sx1 = bx if ax < bx else ax
    sy0 = ay if ay < by else by
    sy1 = by if ay < by else ay
    sz0 = az if az < bz else bz
    sz1 = bz if az < bz else az

    inv = 1.0 / cell_xz
    gx0 = math.floor(sx0 * inv)
    gx1 = math.floor(sx1 * inv)
    gz0 = math.floor(sz0 * inv)
    gz1 = math.floor(sz1 * inv)

    dx = bx - ax
    dy = by - ay
    dz = bz - az

    single_cell = (gx0 == gx1 and gz0 == gz1)
    seen = None if single_cell else set()
    for gx in range(gx0, gx1 + 1):
        for gz in range(gz0, gz1 + 1):
            cand = wall_grid.get((gx, gz))
            if not cand:
                continue
            for idx in cand:
                if seen is not None:
                    if idx in seen:
                        continue
                    seen.add(idx)
                w = walls[idx]
                if w[4] < sx0 or w[3] > sx1 or w[6] < sy0 or w[5] > sy1 or w[8] < sz0 or w[7] > sz1:
                    continue
                if _seg_hits_tri(ax, ay, az, dx, dy, dz, w[0], w[1], w[2]):
                    return True
    return False


def build_floor_grid(walkable_tris, cell_xz: float = WALL_CELL_XZ):
    tris = []
    grid = {}
    inv = 1.0 / cell_xz
    for v0, v1, v2, _c, _area in walkable_tris:
        d00 = v1[0] - v0[0]
        d01 = v2[0] - v0[0]
        d10 = v1[2] - v0[2]
        d11 = v2[2] - v0[2]
        denom = d00 * d11 - d01 * d10
        if abs(denom) < 1e-6:
            continue
        inv_d = 1.0 / denom
        fmin_x = min(v0[0], v1[0], v2[0])
        fmax_x = max(v0[0], v1[0], v2[0])
        fmin_y = min(v0[1], v1[1], v2[1])
        fmax_y = max(v0[1], v1[1], v2[1])
        fmin_z = min(v0[2], v1[2], v2[2])
        fmax_z = max(v0[2], v1[2], v2[2])
        idx = len(tris)
        tris.append((
            v0[0], v0[1], v0[2],
            v1[1] - v0[1], v2[1] - v0[1],
            fmin_x, fmax_x, fmin_y, fmax_y, fmin_z, fmax_z,
            d00, d01, d10, d11, inv_d,
        ))
        gx0 = math.floor(fmin_x * inv)
        gx1 = math.floor(fmax_x * inv)
        gz0 = math.floor(fmin_z * inv)
        gz1 = math.floor(fmax_z * inv)
        for gx in range(gx0, gx1 + 1):
            for gz in range(gz0, gz1 + 1):
                grid.setdefault((gx, gz), []).append(idx)
    return tris, grid


def has_floor_at(x: float, z: float, y_min: float, y_max: float, floor_tris, floor_grid, cell_xz: float = WALL_CELL_XZ) -> bool:
    inv = 1.0 / cell_xz
    cand = floor_grid.get((math.floor(x * inv), math.floor(z * inv)))
    if not cand:
        return False
    for idx in cand:
        t = floor_tris[idx]
        if x < t[5] - 1.0 or x > t[6] + 1.0 or z < t[9] - 1.0 or z > t[10] + 1.0:
            continue
        if t[8] < y_min or t[7] > y_max:
            continue
        rx = x - t[0]
        rz = z - t[2]
        inv_d = t[15]
        u = (rx * t[14] - t[12] * rz) * inv_d
        if u < -0.02 or u > 1.02:
            continue
        v = (t[11] * rz - rx * t[13]) * inv_d
        if v < -0.02 or u + v > 1.02:
            continue
        y = t[1] + u * t[3] + v * t[4]
        if y_min <= y <= y_max:
            return True
    return False


def collect_hits_at(x: float, z: float, y_min: float, tris, grid, cell_xz: float = WALL_CELL_XZ):
    inv = 1.0 / cell_xz
    cand = grid.get((math.floor(x * inv), math.floor(z * inv)))
    if not cand:
        return []
    hits = []
    for idx in cand:
        t = tris[idx]
        if x < t[5] - 0.5 or x > t[6] + 0.5 or z < t[9] - 0.5 or z > t[10] + 0.5:
            continue
        if t[8] < y_min:
            continue
        rx = x - t[0]
        rz = z - t[2]
        inv_d = t[15]
        u = (rx * t[14] - t[12] * rz) * inv_d
        if u < -0.01 or u > 1.01:
            continue
        v = (t[11] * rz - rx * t[13]) * inv_d
        if v < -0.01 or u + v > 1.01:
            continue
        y = t[1] + u * t[3] + v * t[4]
        if y >= y_min:
            hits.append(y)
    return hits


def has_overhead_blocker(x: float, z: float, y: float, solid_tris, solid_grid, cell_xz: float = WALL_CELL_XZ) -> bool:
    y_lo = y + CLEARANCE_MIN_Y
    y_hi = y + CLEARANCE_MAX_Y
    inv = 1.0 / cell_xz
    cand = solid_grid.get((math.floor(x * inv), math.floor(z * inv)))
    if not cand:
        return False
    for idx in cand:
        t = solid_tris[idx]
        if x < t[5] - 0.5 or x > t[6] + 0.5 or z < t[9] - 0.5 or z > t[10] + 0.5:
            continue
        if t[8] <= y_lo or t[7] >= y_hi:
            continue
        rx = x - t[0]
        rz = z - t[2]
        inv_d = t[15]
        u = (rx * t[14] - t[12] * rz) * inv_d
        if u < -0.01 or u > 1.01:
            continue
        v = (t[11] * rz - rx * t[13]) * inv_d
        if v < -0.01 or u + v > 1.01:
            continue
        hy = t[1] + u * t[3] + v * t[4]
        if y_lo < hy < y_hi:
            return True
    return False


def build_grid_nodes(step: float, floor_tris, floor_grid, solid_tris, solid_grid, floor_min_y: float):
    if not floor_tris:
        return [], []
    min_x = min(t[5] for t in floor_tris)
    max_x = max(t[6] for t in floor_tris)
    min_z = min(t[9] for t in floor_tris)
    max_z = max(t[10] for t in floor_tris)

    gx0 = math.floor(min_x / step)
    gx1 = math.ceil(max_x / step)
    gz0 = math.floor(min_z / step)
    gz1 = math.ceil(max_z / step)

    nodes = []
    coords = []
    for ix in range(gx0, gx1 + 1):
        x = (ix + 0.5) * step
        for iz in range(gz0, gz1 + 1):
            z = (iz + 0.5) * step
            ys = collect_hits_at(x, z, floor_min_y, floor_tris, floor_grid)
            if not ys:
                continue
            ys.sort()
            # Merge hits within CELL_Y (28.0), keeping the highest hit per vertical layer.
            layers = []
            cur_top = ys[0]
            for hy in ys[1:]:
                if hy - cur_top <= CELL_Y:
                    cur_top = hy
                else:
                    layers.append(cur_top)
                    cur_top = hy
            layers.append(cur_top)

            for ly in layers:
                # 1. Overhead clearance check (removes nodes under containers / inside pillars).
                if has_overhead_blocker(x, z, ly, solid_tris, solid_grid):
                    continue
                # 2. Anti-railing support check: require walkable floor on >= 2 of 4 cardinal offsets.
                sup = 0
                y_lo = ly - SUPPORT_TOL_Y
                y_hi = ly + SUPPORT_TOL_Y
                if has_floor_at(x + SUPPORT_OFFSET, z, y_lo, y_hi, floor_tris, floor_grid):
                    sup += 1
                if has_floor_at(x - SUPPORT_OFFSET, z, y_lo, y_hi, floor_tris, floor_grid):
                    sup += 1
                if sup < 2 and has_floor_at(x, z + SUPPORT_OFFSET, y_lo, y_hi, floor_tris, floor_grid):
                    sup += 1
                if sup < 2 and has_floor_at(x, z - SUPPORT_OFFSET, y_lo, y_hi, floor_tris, floor_grid):
                    sup += 1
                if sup < 2:
                    continue
                nodes.append((x, ly, z))
                coords.append((ix, iz))
    return nodes, coords


def build_grid_edges(nodes, coords, walls, wall_grid, floor_tris, floor_grid):
    cell_map = {}
    for i, c in enumerate(coords):
        cell_map.setdefault(c, []).append(i)

    edges = []
    pruned_wall = 0
    pruned_gap = 0
    for i, (ax, ay, az) in enumerate(nodes):
        ix, iz = coords[i]
        for di in (-1, 0, 1):
            for dj in (-1, 0, 1):
                if di == 0 and dj == 0:
                    continue
                cand = cell_map.get((ix + di, iz + dj))
                if not cand:
                    continue
                is_cardinal = (abs(di) + abs(dj) == 1)
                for j in cand:
                    bx, by, bz = nodes[j]
                    dx = bx - ax
                    dz = bz - az
                    dy = by - ay
                    if -24.0 <= dy <= 24.0:
                        ymin = min(ay, by) - 24.0
                        ymax = max(ay, by) + 16.0
                        if not (
                            has_floor_at(ax + dx * 0.25, az + dz * 0.25, ymin, ymax, floor_tris, floor_grid)
                            and has_floor_at(ax + dx * 0.50, az + dz * 0.50, ymin, ymax, floor_tris, floor_grid)
                            and has_floor_at(ax + dx * 0.75, az + dz * 0.75, ymin, ymax, floor_tris, floor_grid)
                        ):
                            pruned_gap += 1
                        elif segment_blocked_by_wall(ax, ay + 18.0, az, bx, by + 18.0, bz, walls, wall_grid) or segment_blocked_by_wall(ax, ay + 36.0, az, bx, by + 36.0, bz, walls, wall_grid):
                            pruned_wall += 1
                        else:
                            edges.append((i, j, EDGE_WALK))
                    elif is_cardinal and -200.0 <= dy < -24.0:
                        if not (
                            has_floor_at(ax + dx * 0.75, az + dz * 0.75, by - 20.0, by + 20.0, floor_tris, floor_grid)
                            or has_floor_at(ax + dx * 0.88, az + dz * 0.88, by - 20.0, by + 20.0, floor_tris, floor_grid)
                        ):
                            pruned_gap += 1
                        elif segment_blocked_by_wall(ax, ay + 18.0, az, bx, ay + 18.0, bz, walls, wall_grid):
                            pruned_wall += 1
                        else:
                            edges.append((i, j, EDGE_DROP))
                    elif is_cardinal and 24.0 < dy <= MAX_CLIMB_DY:
                        if segment_blocked_by_wall(ax, by + 18.0, az, bx, by + 18.0, bz, walls, wall_grid):
                            pruned_wall += 1
                        else:
                            edges.append((i, j, EDGE_CLIMB))
    return edges, pruned_wall, pruned_gap


def prune_to_spawn_or_largest_component(nodes, edges, spawns=None, stage=""):
    n = len(nodes)
    if n == 0:
        return nodes, edges
    adj = [[] for _ in range(n)]
    for u, v, _ in edges:
        adj[u].append(v)
        adj[v].append(u)

    def bfs_comp(start):
        q = deque([start])
        seen = {start}
        comp = [start]
        while q:
            u = q.popleft()
            for v in adj[u]:
                if v not in seen:
                    seen.add(v)
                    q.append(v)
                    comp.append(v)
        return comp, seen

    chosen_comp = None
    if spawns is not None:
        s0, s1 = spawns
        i0, _ = nearest_node(nodes, s0)
        i1, _ = nearest_node(nodes, s1)
        if i0 >= 0 and i1 >= 0:
            comp0, seen0 = bfs_comp(i0)
            if i1 in seen0:
                chosen_comp = comp0
            else:
                print(
                    f"WARNING: {stage}: RespawnPos[1] (node {i1}) not reachable from RespawnPos[0] (node {i0}, comp={len(comp0)}), falling back to largest component",
                    file=sys.stderr,
                )

    if chosen_comp is None:
        visited = [False] * n
        best_comp = []
        for start in range(n):
            if visited[start]:
                continue
            comp, _ = bfs_comp(start)
            for idx in comp:
                visited[idx] = True
            if len(comp) > len(best_comp):
                best_comp = comp
        chosen_comp = best_comp

    remap = {old: new for new, old in enumerate(chosen_comp)}
    new_nodes = [nodes[old] for old in chosen_comp]
    new_edges = [(remap[u], remap[v], f) for u, v, f in edges if u in remap and v in remap]
    return new_nodes, new_edges


def build_navgraph(walkable_tris, walls, solid_tris_raw, floor_min_y: float, spawns=None, stage=""):
    wall_grid = build_wall_grid(walls, WALL_CELL_XZ)
    floor_tris, floor_grid = build_floor_grid(walkable_tris, WALL_CELL_XZ)
    solid_tris, solid_grid = build_floor_grid(solid_tris_raw, WALL_CELL_XZ)
    candidates = [50.0, 55.0, 60.0, 65.0, 70.0, 75.0, 80.0, 85.0, 90.0, 100.0, 110.0, 120.0, 130.0]
    chosen_nodes = []
    chosen_edges = []
    chosen_cell = candidates[-1]
    chosen_pw = 0
    chosen_pg = 0
    for step in candidates:
        raw_nodes, raw_coords = build_grid_nodes(step, floor_tris, floor_grid, solid_tris, solid_grid, floor_min_y)
        raw_edges, pw, pg = build_grid_edges(raw_nodes, raw_coords, walls, wall_grid, floor_tris, floor_grid)
        nodes, edges = prune_to_spawn_or_largest_component(raw_nodes, raw_edges, spawns=spawns, stage=stage)
        chosen_nodes = nodes
        chosen_edges = edges
        chosen_cell = step
        chosen_pw = pw
        chosen_pg = pg
        if len(nodes) <= MAX_NODES and len(edges) <= MAX_EDGES:
            break
    return chosen_nodes, chosen_edges, chosen_cell, chosen_pw, chosen_pg


def write_nav(path: str, nodes, edges) -> int:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    buf = bytearray()
    buf.extend(struct.pack("<4sII", b"SP2N", len(nodes), len(edges)))
    for x, y, z in nodes:
        buf.extend(struct.pack("<fff", x, y, z))
    for u, v, f in edges:
        buf.extend(struct.pack("<HHBB", u, v, f, 0))
    with open(path, "wb") as fp:
        fp.write(buf)
    return len(buf)


def nearest_node(nodes, pos):
    px, py, pz = pos
    best_i = -1
    best_d2 = float("inf")
    for i, (x, y, z) in enumerate(nodes):
        d2 = (x - px) ** 2 + (y - py) ** 2 + (z - pz) ** 2
        if d2 < best_d2:
            best_d2 = d2
            best_i = i
    return best_i, math.sqrt(best_d2)


def bfs_path(nodes, edges, src_idx: int, dst_idx: int):
    adj = [[] for _ in range(len(nodes))]
    for u, v, f in edges:
        adj[u].append((v, f))
    prev = {src_idx: (None, None)}
    q = deque([src_idx])
    while q:
        u = q.popleft()
        if u == dst_idx:
            break
        for v, f in adj[u]:
            if v not in prev:
                prev[v] = (u, f)
                q.append(v)
    if dst_idx not in prev:
        return None
    hops = []
    cur = dst_idx
    while prev[cur][0] is not None:
        p, f = prev[cur]
        hops.append(f)
        cur = p
    hops.reverse()
    return hops


def bake_stage(stage: str, spawns=None, obj_bounds=None):
    szs_path = os.path.join(MODEL_DIR, f"{stage}.Nin_NX_NVN.szs")
    with open(szs_path, "rb") as f:
        sarc = read_sarc(unyaz0(f.read()))
    kcl_name = None
    nofld_kcls = []
    for k in sorted(sarc.keys()):
        if not k.endswith(".kcl"):
            continue
        if "_NoFld" in k:
            nofld_kcls.append(k)
        elif kcl_name is None:
            kcl_name = k
    if kcl_name is None:
        raise FileNotFoundError(f"No primary .kcl in {szs_path}")
    walkable, walls, solids, kmin, _kmax = parse_kcl_walkable_tris(sarc[kcl_name], obj_bounds=obj_bounds, walls_only=False)
    for nk in nofld_kcls:
        _, nw, ns, _, _ = parse_kcl_walkable_tris(sarc[nk], obj_bounds=None, walls_only=True)
        walls.extend(nw)
        solids.extend(ns)
    floor_min_y = max(kmin[1], obj_bounds[2]) if obj_bounds is not None else (kmin[1] + KILLBOX_MARGIN_Y)
    nodes, edges, cell_xz, pruned_wall, pruned_gap = build_navgraph(walkable, walls, solids, floor_min_y, spawns=spawns, stage=stage)
    out_path = os.path.join(OUT_DIR, f"{stage}.nav")
    size = write_nav(out_path, nodes, edges)
    walk = sum(1 for _, _, f in edges if f == EDGE_WALK)
    climb = sum(1 for _, _, f in edges if f == EDGE_CLIMB)
    drop = sum(1 for _, _, f in edges if f == EDGE_DROP)
    ys = [p[1] for p in nodes]
    zs = [p[2] for p in nodes]
    connected = False
    ab_hops = None
    ba_hops = None
    a_info = None
    b_info = None
    if spawns is not None and nodes:
        ai, ad = nearest_node(nodes, spawns[0])
        bi, bd = nearest_node(nodes, spawns[1])
        a_info = (ai, ad)
        b_info = (bi, bd)
        ab_hops = bfs_path(nodes, edges, ai, bi)
        ba_hops = bfs_path(nodes, edges, bi, ai)
        connected = (ab_hops is not None and ba_hops is not None)
    return {
        "stage": stage,
        "nodes": len(nodes),
        "edges": len(edges),
        "walk": walk,
        "climb": climb,
        "drop": drop,
        "pruned_wall": pruned_wall,
        "pruned_gap": pruned_gap,
        "walls": len(walls),
        "nofld_kcls": len(nofld_kcls),
        "cell_xz": cell_xz,
        "bytes": size,
        "min_y": min(ys) if ys else 0.0,
        "max_y": max(ys) if ys else 0.0,
        "min_z": min(zs) if zs else 0.0,
        "max_z": max(zs) if zs else 0.0,
        "connected": connected,
        "ab_hops": ab_hops,
        "ba_hops": ba_hops,
        "a_info": a_info,
        "b_info": b_info,
        "_nodes": nodes,
        "_edges": edges,
    }


def main():
    with open(MAP_PACK, "rb") as f:
        map_pack_sarc = read_sarc(f.read())
    spawns_by_stage, bounds_by_stage = load_stage_meta(map_pack_sarc)
    stages = get_versus_stages()
    if len(stages) != 29:
        print(f"WARNING: expected 29 stages, found {len(stages)}", file=sys.stderr)

    print(f"Loaded BYAML RespawnPos for {sum(1 for st in stages if st in spawns_by_stage)}/{len(stages)} stages; obj bounds for {sum(1 for st in stages if st in bounds_by_stage)}/{len(stages)}.")
    print(f"{'Stage':<20} {'Nodes':>5} {'Walk':>6} {'Climb':>6} {'Drop':>6} {'WallP':>6} {'GapP':>6} {'NoF':>3} {'Cell':>5} {'Bytes':>8} {'Conn':>5}")
    print("-" * 88)
    total_bytes = 0
    total_pruned_wall = 0
    total_pruned_gap = 0
    conn_count = 0
    results = {}
    for st in stages:
        r = bake_stage(st, spawns=spawns_by_stage.get(st), obj_bounds=bounds_by_stage.get(st))
        results[st] = r
        if r["connected"]:
            conn_count += 1
        total_bytes += r["bytes"]
        total_pruned_wall += r["pruned_wall"]
        total_pruned_gap += r["pruned_gap"]
        conn_str = "PASS" if r["connected"] else "FAIL"
        print(
            f"{r['stage']:<20} {r['nodes']:>5} {r['walk']:>6} {r['climb']:>6} {r['drop']:>6} {r['pruned_wall']:>6} {r['pruned_gap']:>6} {r['nofld_kcls']:>3} {r['cell_xz']:>5.0f} {r['bytes']:>8} {conn_str:>5}",
            flush=True,
        )
    print("-" * 88)
    print(f"Baked {len(stages)} stages ({conn_count}/{len(stages)} bidirectional spawn-to-spawn connected), total {total_bytes} bytes, wall_pruned={total_pruned_wall}, gap_pruned={total_pruned_gap} -> {OUT_DIR}")

    key_stages = ["Fld_Pillar00", "Fld_Upland00", "Fld_Amida01", "Fld_Maze01", "Fld_Tuzura00", "Fld_UpDown01"]
    print("\nKey stage BFS verification:")
    for st in key_stages:
        if st not in results:
            print(f"  MISSING {st}")
            continue
        r = results[st]
        ab = r["ab_hops"]
        ba = r["ba_hops"]
        if ab is not None and ba is not None:
            w = ab.count(EDGE_WALK)
            c = ab.count(EDGE_CLIMB)
            d = ab.count(EDGE_DROP)
            ai, ad = r["a_info"]
            bi, bd = r["b_info"]
            print(
                f"  PASS {st}: nodes={r['nodes']} edges={r['edges']} nofld={r['nofld_kcls']} "
                f"minY={r['min_y']:.1f} maxY={r['max_y']:.1f} Z=[{r['min_z']:.1f}, {r['max_z']:.1f}] "
                f"A->B {len(ab)} hops (w={w}, c={c}, d={d}) A={ai}(d={ad:.1f}) B={bi}(d={bd:.1f}) B->A=PASS({len(ba)})"
            )
        else:
            print(
                f"  FAIL {st}: nodes={r['nodes']} edges={r['edges']} nofld={r['nofld_kcls']} "
                f"minY={r['min_y']:.1f} maxY={r['max_y']:.1f} Z=[{r['min_z']:.1f}, {r['max_z']:.1f}] NO BIDIR PATH"
            )
    if conn_count != len(stages):
        failed = [st for st in stages if not results[st]["connected"]]
        print(f"FAIL: disconnected stages ({len(failed)}): {failed}", file=sys.stderr)
        sys.exit(1)

    if "Fld_Amida01" in results:
        am = results["Fld_Amida01"]
        mid_nodes = [p for p in am["_nodes"] if abs(p[0]) <= 200.0 and abs(p[2]) <= 400.0]
        print(
            f"\nFld_Amida01 center gate (|x|<=200, |z|<=400): {len(mid_nodes)} nodes "
            f"(walk={am['walk']}, climb={am['climb']}, drop={am['drop']})"
        )
        assert len(mid_nodes) >= 30, f"Fld_Amida01 center node count too low: {len(mid_nodes)} < 30"

    if "Fld_Pillar00" in results:
        pl = results["Fld_Pillar00"]
        pillar_core = [p for p in pl["_nodes"] if abs(p[0]) <= 60.0 and abs(p[2]) <= 60.0]
        print(
            f"Fld_Pillar00 gate: nodes={pl['nodes']} walk={pl['walk']} climb={pl['climb']} drop={pl['drop']} "
            f"minY={pl['min_y']:.1f} maxY={pl['max_y']:.1f} Z=[{pl['min_z']:.1f}, {pl['max_z']:.1f}] "
            f"core(|x|<=60,|z|<=60)={len(pillar_core)} {[(round(p[0],1), round(p[1],1), round(p[2],1)) for p in pillar_core]}"
        )


if __name__ == "__main__":
    main()
