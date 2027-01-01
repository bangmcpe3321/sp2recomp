// Copyright (C) 2026 sp2recomp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

//! Nintendo Yaz0 (`Yaz0`) decompressor and fast hash-chain LZSS compressor.

pub const MAGIC: &[u8; 4] = b"Yaz0";

pub fn is_yaz0(data: &[u8]) -> bool {
    data.len() >= 16 && &data[0..4] == MAGIC
}

pub fn decompress(src: &[u8]) -> Result<Vec<u8>, String> {
    if src.len() < 16 || &src[0..4] != MAGIC {
        return Err("invalid Yaz0 header".to_string());
    }
    let out_len = u32::from_be_bytes([src[4], src[5], src[6], src[7]]) as usize;
    let mut dst = Vec::with_capacity(out_len);
    let mut s = 16usize;
    let mut mask = 0u8;
    let mut flags = 0u8;

    while dst.len() < out_len {
        if mask == 0 {
            if s >= src.len() {
                return Err("truncated Yaz0 stream (missing flags byte)".to_string());
            }
            flags = src[s];
            s += 1;
            mask = 0x80;
        }

        if (flags & mask) != 0 {
            // Literal byte
            if s >= src.len() {
                return Err("truncated Yaz0 stream (missing literal byte)".to_string());
            }
            dst.push(src[s]);
            s += 1;
        } else {
            // Backreference
            if s + 1 >= src.len() {
                return Err("truncated Yaz0 stream (missing backref header)".to_string());
            }
            let b1 = src[s] as usize;
            let b2 = src[s + 1] as usize;
            s += 2;
            let dist = (((b1 & 0x0F) << 8) | b2) + 1;
            let nib = b1 >> 4;
            let len = if nib == 0 {
                if s >= src.len() {
                    return Err("truncated Yaz0 stream (missing extended length)".to_string());
                }
                let l = src[s] as usize + 0x12;
                s += 1;
                l
            } else {
                nib + 2
            };

            if dist > dst.len() {
                return Err(format!("invalid Yaz0 backref dist={dist} > out_pos={}", dst.len()));
            }
            for _ in 0..len {
                if dst.len() >= out_len {
                    break;
                }
                let b = dst[dst.len() - dist];
                dst.push(b);
            }
        }
        mask >>= 1;
    }

    Ok(dst)
}

/// Fast hash-chain Yaz0 compressor (window = 4096, min match = 3, max match = 0x111).
pub fn compress(src: &[u8], data_alignment: u32) -> Vec<u8> {
    const WINDOW: usize = 0x1000;
    const MIN_MATCH: usize = 3;
    const MAX_MATCH: usize = 0x111;
    const HASH_BITS: usize = 15;
    const HASH_SIZE: usize = 1 << HASH_BITS;
    const MAX_CHAIN: usize = 32;

    let hash3 = |pos: usize| -> usize {
        let a = src[pos] as usize;
        let b = src[pos + 1] as usize;
        let c = src[pos + 2] as usize;
        ((a << 10) ^ (b << 5) ^ c) & (HASH_SIZE - 1)
    };

    let mut head = vec![usize::MAX; HASH_SIZE];
    let mut prev = vec![usize::MAX; src.len()];

    let mut out = Vec::with_capacity(16 + src.len() + src.len() / 8 + 16);
    out.extend_from_slice(MAGIC);
    out.extend_from_slice(&(src.len() as u32).to_be_bytes());
    out.extend_from_slice(&data_alignment.to_be_bytes());
    out.extend_from_slice(&0u32.to_be_bytes());

    let mut pos = 0usize;
    let mut group_buf = Vec::with_capacity(24);
    let mut flags = 0u8;
    let mut bit = 0u8;

    let flush_group = |out: &mut Vec<u8>, flags: &mut u8, bit: &mut u8, group_buf: &mut Vec<u8>| {
        if *bit > 0 {
            out.push(*flags);
            out.extend_from_slice(group_buf);
            *flags = 0;
            *bit = 0;
            group_buf.clear();
        }
    };

    while pos < src.len() {
        let mut best_len = 0usize;
        let mut best_dist = 0usize;

        if pos + MIN_MATCH <= src.len() {
            let h = hash3(pos);
            let mut cand = head[h];
            let mut steps = 0usize;
            while cand != usize::MAX && pos - cand <= WINDOW && steps < MAX_CHAIN {
                if src[cand] == src[pos] && src[cand + 1] == src[pos + 1] && src[cand + 2] == src[pos + 2] {
                    let max_l = MAX_MATCH.min(src.len() - pos);
                    let mut l = 3usize;
                    while l < max_l && src[cand + l] == src[pos + l] {
                        l += 1;
                    }
                    if l > best_len {
                        best_len = l;
                        best_dist = pos - cand;
                        if l == max_l {
                            break;
                        }
                    }
                }
                cand = prev[cand];
                steps += 1;
            }
            prev[pos] = head[h];
            head[h] = pos;
        }

        if best_len >= MIN_MATCH {
            let d = best_dist - 1;
            if best_len >= 0x12 {
                group_buf.push(((d >> 8) & 0x0F) as u8);
                group_buf.push((d & 0xFF) as u8);
                group_buf.push((best_len - 0x12) as u8);
            } else {
                group_buf.push((((best_len - 2) << 4) | ((d >> 8) & 0x0F)) as u8);
                group_buf.push((d & 0xFF) as u8);
            }
            // Insert skipped positions into hash chain for better ratios
            for k in 1..best_len {
                let p = pos + k;
                if p + MIN_MATCH <= src.len() {
                    let h = hash3(p);
                    prev[p] = head[h];
                    head[h] = p;
                }
            }
            pos += best_len;
        } else {
            flags |= 0x80 >> bit;
            group_buf.push(src[pos]);
            pos += 1;
        }

        bit += 1;
        if bit == 8 {
            flush_group(&mut out, &mut flags, &mut bit, &mut group_buf);
        }
    }

    flush_group(&mut out, &mut flags, &mut bit, &mut group_buf);
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn yaz0_roundtrip_repetitive_and_randomish() {
        let mut data = Vec::new();
        for i in 0..2000u32 {
            data.extend_from_slice(b"Splatoon2_Yaz0_Test_");
            data.extend_from_slice(&i.to_le_bytes());
        }
        data.extend(vec![0xAB; 600]);
        let compressed = compress(&data, 0x100);
        assert!(is_yaz0(&compressed));
        assert!(compressed.len() < data.len());
        let decompressed = decompress(&compressed).unwrap();
        assert_eq!(decompressed, data);
    }

    #[test]
    fn yaz0_roundtrip_empty() {
        let compressed = compress(b"", 0);
        assert_eq!(decompress(&compressed).unwrap(), b"");
    }
}
