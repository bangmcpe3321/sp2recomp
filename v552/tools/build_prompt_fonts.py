#!/usr/bin/env python3
# Copyright (C) 2026 sp2recomp contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Credits:
#   - Kenney Input Prompts 1.5A (CC0 1.0) — https://kenney.nl/assets/input-prompts
#   - Cell map reference: PintoBeanV/Splat2nRecomp (GPL-3.0)
#
# Builds KB+M, Xbox, and PlayStation BmpFont_US.szs prompt packs for sp2recomp v1.0.7
# by patching GambitPic.bffnt inside a copy of the source BmpFont_US.szs.
# Does not modify any original ROM files.

from __future__ import annotations

import hashlib
import shutil
import sys
from collections import deque
from pathlib import Path

import oead
from PIL import Image, ImageFilter

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_SRC_SZS = Path(r"D:\nintendo\hactool-1.4.0-win\s2_update_v552\romfs\Font\BmpFont_US.szs")
DEFAULT_KENNEY_DIR = Path(r"C:\Recomp Library\splat2nrecomp\build\splat2\bin\assets\kenney_input")
DEFAULT_OUT_DIR = REPO_ROOT / "v552" / "tools" / "windows" / "launcher" / "prompts"
DEFAULT_PREVIEW = Path(
    r"C:\Users\Hexa\.gemini\antigravity\brain\442e7730-7950-4ade-8d9c-84076cf3fed1\scratch\prompts_preview.png"
)

# GambitPic.bffnt Tegra X1 block-linear RGBA8 texture layout
TEX_BASE = 0x2000
TEX_WIDTH = 1024
TEX_HEIGHT = 1024
TEX_ROW_BYTES = TEX_WIDTH * 4  # 4096
TEX_BPP = 4
TEX_BH = 16  # block height in GOBs (8 * 16 = 128 rows per block)
EXPECTED_BFFNT_SIZE = 4_203_404

GRID_COLS = 10
PITCH = 102
CELL = 100
ICON = 84
ICON_OFFSET = (CELL - ICON) // 2  # 8
# KBM keycaps scaled to ~76% of ICON (48x48 opaque cap inside 100x100 cell),
# optically matching original Switch A/B/X/Y buttons (45x46, center y=58).
KBM_ICON = 64
KBM_OFFSET_X = (CELL - KBM_ICON) // 2  # 18
KBM_OFFSET_Y = 22  # places opaque 48px cap at y=30..78 (center y=54)

DARK_CAP = (0x1E, 0x1E, 0x1E)
LIGHT_GLYPH = (0xF4, 0xF4, 0xF4)


def tegra_offset(x: int, y: int, row_bytes: int = TEX_ROW_BYTES, bpp: int = TEX_BPP, bh: int = TEX_BH) -> int:
    """Return byte offset within a Tegra X1 block-linear surface."""
    xb = x * bpp
    gobs_per_row = row_bytes // 64
    block_y = y // (8 * bh)
    gob_y = (y // 8) % bh
    gob_x = xb // 64
    in_y = y % 8
    in_x = xb % 64
    gob_idx = (block_y * gobs_per_row + gob_x) * bh + gob_y
    in_gob = (
        ((in_x & 0x20) << 3)
        + ((in_y & 0x06) << 5)
        + ((in_x & 0x10) << 1)
        + ((in_y & 0x01) << 4)
        + (in_x & 0x0F)
    )
    return gob_idx * 512 + in_gob


def load_rgba(path: Path) -> Image.Image:
    """Open an image (including paletted Kenney PNGs) and convert to RGBA."""
    return Image.open(path).convert("RGBA")


def find_exterior_mask(alpha_data: list[int], width: int, height: int, threshold: int = 128) -> bytearray:
    """Flood-fill from image borders to mark exterior transparent pixels (1 = exterior)."""
    exterior = bytearray(width * height)
    q: deque[tuple[int, int]] = deque()

    def try_push(x: int, y: int) -> None:
        idx = y * width + x
        if not exterior[idx] and alpha_data[idx] < threshold:
            exterior[idx] = 1
            q.append((x, y))

    for x in range(width):
        try_push(x, 0)
        try_push(x, height - 1)
    for y in range(height):
        try_push(0, y)
        try_push(width - 1, y)

    while q:
        x, y = q.popleft()
        if x > 0:
            try_push(x - 1, y)
        if x + 1 < width:
            try_push(x + 1, y)
        if y > 0:
            try_push(x, y - 1)
        if y + 1 < height:
            try_push(x, y + 1)

    return exterior


def style_monochrome_cap(img: Image.Image) -> Image.Image:
    """Turn white Kenney caps into dark charcoal #1e1e1e with bright #f4f4f4 cutout glyphs."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    pixels = list(rgba.get_flattened_data())
    alphas = [p[3] for p in pixels]
    exterior = find_exterior_mask(alphas, w, h, threshold=128)

    out: list[tuple[int, int, int, int]] = []
    for idx, (r, g, b, a) in enumerate(pixels):
        is_bright_white = r > 180 and g > 180 and b > 180
        if exterior[idx]:
            # Outside silhouette: keep anti-aliased outer edge darkened to DARK_CAP
            if a > 0 and is_bright_white:
                out.append((*DARK_CAP, a))
            else:
                out.append((r, g, b, a))
        else:
            # Inside silhouette: transparent/semi-transparent cutout becomes bright LIGHT_GLYPH
            if is_bright_white or a == 0:
                if a == 0:
                    out.append((*LIGHT_GLYPH, 255))
                elif is_bright_white:
                    # Blend between LIGHT_GLYPH (a=0) and DARK_CAP (a=255) for crisp AA edges
                    t = a / 255.0
                    nr = int(round(LIGHT_GLYPH[0] * (1.0 - t) + DARK_CAP[0] * t))
                    ng = int(round(LIGHT_GLYPH[1] * (1.0 - t) + DARK_CAP[1] * t))
                    nb = int(round(LIGHT_GLYPH[2] * (1.0 - t) + DARK_CAP[2] * t))
                    out.append((nr, ng, nb, 255))
                else:
                    out.append((r, g, b, a))
            else:
                out.append((r, g, b, a))

    res = Image.new("RGBA", (w, h))
    res.putdata(out)
    return res


def style_colored_button(img: Image.Image) -> Image.Image:
    """Keep colored Xbox/PS button face and fill enclosed symbol cutout with bright #f4f4f4."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    pixels = list(rgba.get_flattened_data())
    alphas = [p[3] for p in pixels]
    exterior = find_exterior_mask(alphas, w, h, threshold=128)

    out: list[tuple[int, int, int, int]] = []
    for idx, (r, g, b, a) in enumerate(pixels):
        if exterior[idx]:
            out.append((r, g, b, a))
        elif a < 255:
            # Composite original colored pixel over LIGHT_GLYPH for crisp white symbol + AA edge
            t = a / 255.0
            nr = int(round(LIGHT_GLYPH[0] * (1.0 - t) + r * t))
            ng = int(round(LIGHT_GLYPH[1] * (1.0 - t) + g * t))
            nb = int(round(LIGHT_GLYPH[2] * (1.0 - t) + b * t))
            out.append((nr, ng, nb, 255))
        else:
            out.append((r, g, b, a))

    res = Image.new("RGBA", (w, h))
    res.putdata(out)
    return res


def style_mouse_icon(img: Image.Image) -> Image.Image:
    """Dark charcoal mouse body, preserve colored highlight, add crisp white outline."""
    rgba = img.convert("RGBA")
    w, h = rgba.size
    pixels = list(rgba.get_flattened_data())
    alphas = [p[3] for p in pixels]
    exterior = find_exterior_mask(alphas, w, h, threshold=128)

    # Recolor white body to DARK_CAP while preserving colored highlight (e.g. red LMB)
    body_pixels: list[tuple[int, int, int, int]] = []
    for idx, (r, g, b, a) in enumerate(pixels):
        is_bright_white = r > 180 and g > 180 and b > 180
        is_colored = max(r, g, b) - min(r, g, b) > 30
        if is_colored:
            body_pixels.append((r, g, b, a))
        elif not exterior[idx] and a < 255:
            t = a / 255.0
            nr = int(round(LIGHT_GLYPH[0] * (1.0 - t) + DARK_CAP[0] * t))
            ng = int(round(LIGHT_GLYPH[1] * (1.0 - t) + DARK_CAP[1] * t))
            nb = int(round(LIGHT_GLYPH[2] * (1.0 - t) + DARK_CAP[2] * t))
            body_pixels.append((nr, ng, nb, 255))
        elif is_bright_white:
            body_pixels.append((*DARK_CAP, a))
        else:
            body_pixels.append((r, g, b, a))

    body = Image.new("RGBA", (w, h))
    body.putdata(body_pixels)

    # Create crisp white outline behind the mouse silhouette
    alpha_ch = body.getchannel("A")
    dilated = alpha_ch.filter(ImageFilter.MaxFilter(5))
    outline = Image.new("RGBA", (w, h), (*LIGHT_GLYPH, 0))
    outline.putalpha(dilated)
    outline.alpha_composite(body)
    return outline


def fit_to_cell(
    icon: Image.Image,
    size: int = ICON,
    offset_x: int | None = None,
    offset_y: int | None = None,
) -> Image.Image:
    """Resize icon to size x size with Lanczos and place it inside a CELL x CELL transparent canvas."""
    if offset_x is None:
        offset_x = (CELL - size) // 2
    if offset_y is None:
        offset_y = (CELL - size) // 2
    resized = icon.resize((size, size), Image.Resampling.LANCZOS)
    cell = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    cell.alpha_composite(resized, (offset_x, offset_y))
    return cell


def build_wasd_cell(kbm_dir: Path) -> Image.Image:
    """Compose a 4-key inverted-T W/A/S/D icon neatly inside a CELL x CELL canvas."""
    cell = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    # Scaled to ~75% of previous 30px caps so WASD matches Switch stick/dpad weight.
    # Tight bbox crop -> 22x22 keycaps with crisp 2px gaps (total 70x46, center 50,53).
    placements = [
        ("keyboard_w.png", (39, 30)),
        ("keyboard_a.png", (15, 54)),
        ("keyboard_s.png", (39, 54)),
        ("keyboard_d.png", (63, 54)),
    ]
    cap_size = 22
    for filename, pos in placements:
        raw = load_rgba(kbm_dir / filename)
        bbox = raw.getbbox()
        if bbox:
            raw = raw.crop(bbox)
        styled = style_monochrome_cap(raw)
        resized = styled.resize((cap_size, cap_size), Image.Resampling.LANCZOS)
        cell.alpha_composite(resized, pos)
    return cell


def resolve_first(directory: Path, candidates: list[str]) -> Path:
    for name in candidates:
        p = directory / name
        if p.exists():
            return p
    raise FileNotFoundError(f"None of {candidates} found in {directory}")


def make_icon_cell(
    path: Path,
    kind: str = "mono",
    size: int = ICON,
    offset_x: int | None = None,
    offset_y: int | None = None,
) -> Image.Image:
    raw = load_rgba(path)
    if kind == "color":
        styled = style_colored_button(raw)
    elif kind == "mouse":
        styled = style_mouse_icon(raw)
    else:
        styled = style_monochrome_cap(raw)
    return fit_to_cell(styled, size=size, offset_x=offset_x, offset_y=offset_y)


def build_cell_maps(kenney_dir: Path) -> dict[str, dict[int, Image.Image]]:
    kbm_dir = kenney_dir / "Keyboard & Mouse" / "Double"
    xbox_dir = kenney_dir / "Xbox Series" / "Double"
    ps_dir = kenney_dir / "PlayStation Series" / "Double"

    def assign(target: dict[int, Image.Image], indices: list[int], cell_img: Image.Image) -> None:
        for idx in indices:
            target[idx] = cell_img

    # --- KB+M (sp2recomp defaults; leave unbound 4, 82, 86 untouched) ---
    def kbm_cap(filename: str, kind: str = "mono") -> Image.Image:
        return make_icon_cell(
            kbm_dir / filename,
            kind=kind,
            size=KBM_ICON,
            offset_x=KBM_OFFSET_X,
            offset_y=KBM_OFFSET_Y,
        )

    kbm: dict[int, Image.Image] = {}
    assign(kbm, [0, 68], kbm_cap("keyboard_f.png"))
    assign(kbm, [1, 69], kbm_cap("keyboard_space.png"))
    assign(kbm, [2, 70], kbm_cap("keyboard_j.png"))
    assign(kbm, [3, 71], kbm_cap("keyboard_k.png"))
    assign(kbm, [6, 73], kbm_cap("keyboard_enter.png"))
    assign(kbm, [7, 74], kbm_cap("keyboard_escape.png"))
    assign(kbm, [9, 81, 83, 84], build_wasd_cell(kbm_dir))
    assign(kbm, [10, 85, 87, 88], kbm_cap("mouse_move.png", kind="mouse"))
    assign(kbm, [11, 76], kbm_cap("keyboard_q.png"))
    assign(kbm, [12, 77], kbm_cap("keyboard_e.png"))
    assign(kbm, [13, 78], kbm_cap("keyboard_shift.png"))
    assign(kbm, [14, 79], kbm_cap("mouse_left.png", kind="mouse"))

    # --- Xbox (Switch positions) ---
    xbox: dict[int, Image.Image] = {}

    def xbox_btn(name: str) -> Image.Image:
        color_path = xbox_dir / f"xbox_button_color_{name}.png"
        if color_path.exists():
            return make_icon_cell(color_path, kind="color")
        return make_icon_cell(xbox_dir / f"xbox_button_{name}.png", kind="mono")

    assign(xbox, [0, 68], xbox_btn("b"))
    assign(xbox, [1, 69], xbox_btn("a"))
    assign(xbox, [2, 70], xbox_btn("y"))
    assign(xbox, [3, 71], xbox_btn("x"))
    assign(xbox, [4], make_icon_cell(xbox_dir / "xbox_dpad.png"))
    assign(xbox, [6, 73], make_icon_cell(xbox_dir / "xbox_button_menu.png"))
    assign(xbox, [7, 74], make_icon_cell(xbox_dir / "xbox_button_view.png"))
    assign(xbox, [9, 81, 83, 84], make_icon_cell(xbox_dir / "xbox_stick_l.png"))
    assign(xbox, [82], make_icon_cell(xbox_dir / "xbox_stick_l_press.png"))
    assign(xbox, [10, 85, 87, 88], make_icon_cell(xbox_dir / "xbox_stick_r.png"))
    assign(xbox, [86], make_icon_cell(xbox_dir / "xbox_stick_r_press.png"))
    assign(xbox, [11, 76], make_icon_cell(xbox_dir / "xbox_lb.png"))
    assign(xbox, [12, 77], make_icon_cell(xbox_dir / "xbox_rb.png"))
    assign(xbox, [13, 78], make_icon_cell(xbox_dir / "xbox_lt.png"))
    assign(xbox, [14, 79], make_icon_cell(xbox_dir / "xbox_rt.png"))

    # --- PlayStation (Switch positions) ---
    ps: dict[int, Image.Image] = {}

    def ps_btn(name: str) -> Image.Image:
        color_path = ps_dir / f"playstation_button_color_{name}.png"
        if color_path.exists():
            return make_icon_cell(color_path, kind="color")
        return make_icon_cell(ps_dir / f"playstation_button_{name}.png", kind="mono")

    assign(ps, [0, 68], ps_btn("circle"))
    assign(ps, [1, 69], ps_btn("cross"))
    assign(ps, [2, 70], ps_btn("triangle"))
    assign(ps, [3, 71], ps_btn("square"))
    assign(ps, [4], make_icon_cell(ps_dir / "playstation_dpad.png"))
    assign(
        ps,
        [6, 73],
        make_icon_cell(
            resolve_first(ps_dir, ["playstation4_button_options.png", "playstation5_button_options.png"])
        ),
    )
    assign(
        ps,
        [7, 74],
        make_icon_cell(resolve_first(ps_dir, ["playstation4_button_share.png", "playstation5_button_create.png"])),
    )
    assign(ps, [9, 81, 83, 84], make_icon_cell(ps_dir / "playstation_stick_l.png"))
    assign(ps, [82], make_icon_cell(ps_dir / "playstation_stick_l_press.png"))
    assign(ps, [10, 85, 87, 88], make_icon_cell(ps_dir / "playstation_stick_r.png"))
    assign(ps, [86], make_icon_cell(ps_dir / "playstation_stick_r_press.png"))
    assign(ps, [11, 76], make_icon_cell(ps_dir / "playstation_trigger_l1.png"))
    assign(ps, [12, 77], make_icon_cell(ps_dir / "playstation_trigger_r1.png"))
    assign(ps, [13, 78], make_icon_cell(ps_dir / "playstation_trigger_l2.png"))
    assign(ps, [14, 79], make_icon_cell(ps_dir / "playstation_trigger_r2.png"))

    return {"kbm": kbm, "xbox": xbox, "ps": ps}


def write_cell(buf: bytearray, cell_idx: int, cell_img: Image.Image) -> None:
    """Write a CELL x CELL RGBA image into GambitPic.bffnt and clear the 2px border."""
    cx = (cell_idx % GRID_COLS) * PITCH
    cy = (cell_idx // GRID_COLS) * PITCH
    rgba = cell_img.convert("RGBA")
    px = rgba.load()

    for dy in range(PITCH):
        y_up = cy + dy
        if y_up >= TEX_HEIGHT:
            continue
        y_bl = (TEX_HEIGHT - 1) - y_up
        for dx in range(PITCH):
            x = cx + dx
            if x >= TEX_WIDTH:
                continue
            off = TEX_BASE + tegra_offset(x, y_bl)
            if dx < CELL and dy < CELL:
                r, g, b, a = px[dx, dy]
                buf[off] = r
                buf[off + 1] = g
                buf[off + 2] = b
                buf[off + 3] = a
            else:
                buf[off] = 0
                buf[off + 1] = 0
                buf[off + 2] = 0
                buf[off + 3] = 0


def read_cell(data: bytes, cell_idx: int) -> Image.Image:
    """Unswizzle a CELL x CELL RGBA image directly back from GambitPic.bffnt."""
    cx = (cell_idx % GRID_COLS) * PITCH
    cy = (cell_idx // GRID_COLS) * PITCH
    img = Image.new("RGBA", (CELL, CELL), (0, 0, 0, 0))
    px = img.load()

    for dy in range(CELL):
        y_up = cy + dy
        y_bl = (TEX_HEIGHT - 1) - y_up
        for dx in range(CELL):
            off = TEX_BASE + tegra_offset(cx + dx, y_bl)
            px[dx, dy] = (data[off], data[off + 1], data[off + 2], data[off + 3])
    return img


def count_opaque(img: Image.Image, threshold: int = 128) -> int:
    return sum(1 for _, _, _, a in img.get_flattened_data() if a > threshold)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def pack_sarc_yaz0(files: list[tuple[str, bytes]]) -> bytes:
    writer = oead.SarcWriter(endian=oead.Endianness.Little)
    for name, data in files:
        writer.files[name] = data
    _, sarc_bytes = writer.write()
    return bytes(oead.yaz0.compress(sarc_bytes))


def build_and_verify(
    src_szs: Path,
    kenney_dir: Path,
    out_dir: Path,
    preview_path: Path,
) -> int:
    raw_src = src_szs.read_bytes()
    src_sarc = oead.Sarc(oead.yaz0.decompress(raw_src))
    src_files = [(f.name, bytes(f.data)) for f in src_sarc.get_files()]

    orig_gambit = next(d for n, d in src_files if n == "GambitPic.bffnt")
    orig_lp = next(d for n, d in src_files if n == "LP_Sample_Font.bffnt")
    orig_lp_sha = sha256_bytes(orig_lp)

    if len(orig_gambit) != EXPECTED_BFFNT_SIZE:
        raise ValueError(f"Unexpected source GambitPic.bffnt size: {len(orig_gambit)} != {EXPECTED_BFFNT_SIZE}")

    # Copy Kenney CC0 license for attribution
    out_dir.mkdir(parents=True, exist_ok=True)
    lic_src = kenney_dir / "License.txt"
    if lic_src.exists():
        shutil.copy2(lic_src, out_dir / "KENNEY-CC0-LICENSE.txt")

    cell_maps = build_cell_maps(kenney_dir)
    preview_cells = [0, 1, 2, 3, 4, 6, 7, 9, 82, 10, 86, 11, 12, 13, 14]
    preview_rows: dict[str, list[Image.Image]] = {}

    all_ok = True
    for style in ("kbm", "xbox", "ps"):
        cells = cell_maps[style]
        buf = bytearray(orig_gambit)
        for idx, cell_img in cells.items():
            write_cell(buf, idx, cell_img)

        out_files = [(n, bytes(buf) if n == "GambitPic.bffnt" else d) for n, d in src_files]
        packed = pack_sarc_yaz0(out_files)

        out_szs = out_dir / style / "romfs" / "Font" / "BmpFont_US.szs"
        out_szs.parent.mkdir(parents=True, exist_ok=True)
        out_szs.write_bytes(packed)

        # Reload from disk and verify
        reloaded = oead.Sarc(oead.yaz0.decompress(out_szs.read_bytes()))
        r_gambit = bytes(reloaded.get_file("GambitPic.bffnt").data)
        r_lp = bytes(reloaded.get_file("LP_Sample_Font.bffnt").data)
        r_lp_sha = sha256_bytes(r_lp)

        assert len(r_gambit) == EXPECTED_BFFNT_SIZE, f"{style}: GambitPic.bffnt size mismatch {len(r_gambit)}"
        assert r_lp_sha == orig_lp_sha, f"{style}: LP_Sample_Font.bffnt SHA-256 changed!"

        passed = 0
        failed: list[str] = []
        for idx in sorted(cells.keys()):
            cell_back = read_cell(r_gambit, idx)
            opaq = count_opaque(cell_back)
            if opaq > 200:
                passed += 1
            else:
                failed.append(f"cell {idx}={opaq}")
                all_ok = False

        cell99 = read_cell(r_gambit, 99)
        opaq99 = count_opaque(cell99)
        if opaq99 != 0:
            failed.append(f"cell 99={opaq99} (expected 0)")
            all_ok = False

        szs_bytes = out_szs.read_bytes()
        print(
            f"[{style}] {out_szs}\n"
            f"  size={len(szs_bytes):,} B  sha256={sha256_bytes(szs_bytes)}\n"
            f"  GambitPic.bffnt={len(r_gambit):,} B  LP_Sample_Font.bffnt unchanged={r_lp_sha == orig_lp_sha}\n"
            f"  cells passed={passed}/{len(cells)}  cell99_opaque={opaq99}"
            + (f"  FAILED: {', '.join(failed)}" if failed else "")
        )

        # Unswizzle directly back from final repacked archive for preview
        preview_rows[style] = [read_cell(r_gambit, idx) for idx in preview_cells]

    # Render 3-row contact sheet on a mid-slate checkerboard so dark caps and white cutouts both show clearly
    tile = CELL
    pad = 8
    label_w = 64
    cols = len(preview_cells)
    sheet_w = label_w + cols * (tile + pad) + pad
    sheet_h = 3 * (tile + pad) + pad
    sheet = Image.new("RGBA", (sheet_w, sheet_h), (0x4A, 0x55, 0x68, 255))

    # Subtle checkerboard behind cells to verify transparency
    checker_px = sheet.load()
    for y in range(sheet_h):
        for x in range(sheet_w):
            if ((x // 10) + (y // 10)) % 2 == 0:
                checker_px[x, y] = (0x5A, 0x66, 0x7A, 255)
            else:
                checker_px[x, y] = (0x4A, 0x55, 0x68, 255)

    for r_idx, style in enumerate(("kbm", "xbox", "ps")):
        y = pad + r_idx * (tile + pad)
        for c_idx, cell_img in enumerate(preview_rows[style]):
            x = label_w + pad + c_idx * (tile + pad)
            sheet.alpha_composite(cell_img, (x, y))

    preview_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(preview_path)
    print(f"Preview saved: {preview_path}")
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(build_and_verify(DEFAULT_SRC_SZS, DEFAULT_KENNEY_DIR, DEFAULT_OUT_DIR, DEFAULT_PREVIEW))
