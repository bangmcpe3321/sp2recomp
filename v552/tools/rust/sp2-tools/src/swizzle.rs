// Copyright (C) 2026 sp2recomp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

//! Tegra X1 block-linear surface swizzle/deswizzle (`GOB 64x8`).
//!
//! 1:1 port of `tegra_offset` from `v552/tools/build_prompt_fonts.py`.

pub const GOB_WIDTH_BYTES: usize = 64;
pub const GOB_HEIGHT: usize = 8;
pub const GOB_BYTES: usize = 512;

/// Return byte offset within a Tegra X1 block-linear surface.
pub fn tegra_offset(x: usize, y: usize, row_bytes: usize, bpp: usize, block_height: usize) -> usize {
    let xb = x * bpp;
    let gobs_per_row = row_bytes / GOB_WIDTH_BYTES;
    let block_y = y / (GOB_HEIGHT * block_height);
    let gob_y = (y / GOB_HEIGHT) % block_height;
    let gob_x = xb / GOB_WIDTH_BYTES;
    let in_y = y % GOB_HEIGHT;
    let in_x = xb % GOB_WIDTH_BYTES;
    let gob_idx = (block_y * gobs_per_row + gob_x) * block_height + gob_y;
    let in_gob = ((in_x & 0x20) << 3)
        + ((in_y & 0x06) << 5)
        + ((in_x & 0x10) << 1)
        + ((in_y & 0x01) << 4)
        + (in_x & 0x0F);
    gob_idx * GOB_BYTES + in_gob
}

pub fn swizzle(linear: &[u8], width: usize, height: usize, bpp: usize, block_height: usize) -> Vec<u8> {
    let row_bytes = width * bpp;
    let gobs_x = (row_bytes + GOB_WIDTH_BYTES - 1) / GOB_WIDTH_BYTES;
    let blocks_y = (height + GOB_HEIGHT * block_height - 1) / (GOB_HEIGHT * block_height);
    let out_size = gobs_x * blocks_y * block_height * GOB_BYTES;
    let mut out = vec![0u8; out_size];
    let stride = gobs_x * GOB_WIDTH_BYTES;

    for y in 0..height {
        for x in 0..width {
            let src = y * row_bytes + x * bpp;
            let dst = tegra_offset(x, y, stride, bpp, block_height);
            out[dst..dst + bpp].copy_from_slice(&linear[src..src + bpp]);
        }
    }
    out
}

pub fn deswizzle(swizzled: &[u8], width: usize, height: usize, bpp: usize, block_height: usize) -> Vec<u8> {
    let row_bytes = width * bpp;
    let gobs_x = (row_bytes + GOB_WIDTH_BYTES - 1) / GOB_WIDTH_BYTES;
    let stride = gobs_x * GOB_WIDTH_BYTES;
    let mut out = vec![0u8; width * height * bpp];

    for y in 0..height {
        for x in 0..width {
            let dst = y * row_bytes + x * bpp;
            let src = tegra_offset(x, y, stride, bpp, block_height);
            out[dst..dst + bpp].copy_from_slice(&swizzled[src..src + bpp]);
        }
    }
    out
}

pub fn run_self_test() -> Result<(), String> {
    let cases = [(64usize, 64usize, 4usize, 8usize), (128, 128, 4, 16), (32, 16, 4, 2)];
    for (w, h, bpp, bh) in cases {
        let mut linear = Vec::with_capacity(w * h * bpp);
        for i in 0..(w * h * bpp) {
            linear.push(((i * 31) ^ (i >> 3)) as u8);
        }
        let sw = swizzle(&linear, w, h, bpp, bh);
        let rt = deswizzle(&sw, w, h, bpp, bh);
        if rt != linear {
            return Err(format!("swizzle round-trip failed for {w}x{h} bpp={bpp} bh={bh}"));
        }
    }
    // Spot-check offset calculation matching build_prompt_fonts.py (1024x1024 RGBA8, bh=16)
    let o0 = tegra_offset(0, 0, 4096, 4, 16);
    let o1 = tegra_offset(1, 0, 4096, 4, 16);
    let o_row1 = tegra_offset(0, 1, 4096, 4, 16);
    if o0 != 0 || o1 != 4 || o_row1 != 16 {
        return Err(format!("unexpected GOB offsets: o0={o0} o1={o1} o_row1={o_row1}"));
    }
    println!("SWIZZLE TEST: PASS (3 round-trip surfaces + GambitPic GOB 64x8 offset check)");
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tegra_x1_swizzle_roundtrip() {
        run_self_test().unwrap();
    }
}
