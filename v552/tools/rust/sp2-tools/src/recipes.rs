// Copyright (C) 2026 sp2recomp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

//! SP2PIPE1 pipeline recipe cache (`known-pipelines-v1.bin`) verifier and merger.
//!
//! 1:1 port of `v552/tools/merge_pipeline_recipes.py` using only Rust stdlib.

use std::collections::BTreeSet;
use std::fs::{self, File};
use std::io::Write;
use std::path::{Path, PathBuf};

pub const MAGIC: &[u8; 8] = b"SP2PIPE1";
pub const VERSION: u32 = 1;
pub const STATE_BYTES: u32 = 704;
pub const RECORD_BYTES: usize = 816;
pub const HEADER_BYTES: usize = 72;
pub const DEFAULT_LIMIT: usize = 8192;
pub const DEFAULT_SETTINGS: &str = "14d4a06de4831929a277897e3c67392ee171cec9";

const FNV1A_OFFSET: u64 = 1_469_598_103_934_665_603;
const FNV1A_PRIME: u64 = 1_099_511_628_211;

pub fn fnv1a_64(data: &[u8]) -> u64 {
    let mut checksum = FNV1A_OFFSET;
    for &byte in data {
        checksum = (checksum ^ byte as u64).wrapping_mul(FNV1A_PRIME);
    }
    checksum
}

/// Minimal FIPS 180-4 SHA-256 (stdlib-only, zero external crates).
pub fn sha256_hex(data: &[u8]) -> String {
    const K: [u32; 64] = [
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    ];

    let mut h: [u32; 8] = [
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    ];

    let bit_len = (data.len() as u64) * 8;
    let mut padded = Vec::with_capacity((data.len() + 9 + 63) & !63);
    padded.extend_from_slice(data);
    padded.push(0x80);
    while (padded.len() + 8) % 64 != 0 {
        padded.push(0);
    }
    padded.extend_from_slice(&bit_len.to_be_bytes());

    let mut w = [0u32; 64];
    for chunk in padded.chunks_exact(64) {
        for i in 0..16 {
            w[i] = u32::from_be_bytes([
                chunk[i * 4],
                chunk[i * 4 + 1],
                chunk[i * 4 + 2],
                chunk[i * 4 + 3],
            ]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }

        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh] = h;
        for i in 0..64 {
            let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
            let ch = (e & f) ^ ((!e) & g);
            let t1 = hh.wrapping_add(s1).wrapping_add(ch).wrapping_add(K[i]).wrapping_add(w[i]);
            let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
            let maj = (a & b) ^ (a & c) ^ (b & c);
            let t2 = s0.wrapping_add(maj);

            hh = g;
            g = f;
            f = e;
            e = d.wrapping_add(t1);
            d = c;
            c = b;
            b = a;
            a = t1.wrapping_add(t2);
        }

        h[0] = h[0].wrapping_add(a);
        h[1] = h[1].wrapping_add(b);
        h[2] = h[2].wrapping_add(c);
        h[3] = h[3].wrapping_add(d);
        h[4] = h[4].wrapping_add(e);
        h[5] = h[5].wrapping_add(f);
        h[6] = h[6].wrapping_add(g);
        h[7] = h[7].wrapping_add(hh);
    }

    let mut out = String::with_capacity(64);
    for word in h {
        use std::fmt::Write as _;
        let _ = write!(out, "{word:08x}");
    }
    out
}

fn is_lower_hex(bytes: &[u8]) -> bool {
    bytes.iter().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

#[derive(Debug, Clone)]
pub struct RecipeFile {
    pub settings_sha1: String,
    pub records: Vec<Vec<u8>>,
    pub checksum: u64,
    pub raw_len: usize,
}

fn read_u32_le(data: &[u8], off: usize) -> u32 {
    u32::from_le_bytes([data[off], data[off + 1], data[off + 2], data[off + 3]])
}

fn read_u64_le(data: &[u8], off: usize) -> u64 {
    u64::from_le_bytes([
        data[off],
        data[off + 1],
        data[off + 2],
        data[off + 3],
        data[off + 4],
        data[off + 5],
        data[off + 6],
        data[off + 7],
    ])
}

pub fn parse_and_validate(
    data: &[u8],
    label: &str,
    limit: usize,
    check_duplicates: bool,
) -> Result<RecipeFile, String> {
    let max_file_bytes = HEADER_BYTES + limit * RECORD_BYTES;
    if data.len() < HEADER_BYTES {
        return Err(format!("{label}: file too small ({} < {HEADER_BYTES})", data.len()));
    }
    if data.len() > max_file_bytes {
        return Err(format!("{label}: file exceeds format limit ({} > {max_file_bytes})", data.len()));
    }
    if &data[0..8] != MAGIC {
        return Err(format!("{label}: invalid magic {:?}", &data[0..8]));
    }

    let version = read_u32_le(data, 8);
    let state_bytes = read_u32_le(data, 12);
    let count = read_u32_le(data, 16) as usize;
    let record_bytes = read_u32_le(data, 20) as usize;

    if version != VERSION {
        return Err(format!("{label}: unsupported version {version} (expected {VERSION})"));
    }
    if state_bytes != STATE_BYTES {
        return Err(format!("{label}: unsupported state_bytes {state_bytes} (expected {STATE_BYTES})"));
    }
    if record_bytes != RECORD_BYTES {
        return Err(format!("{label}: unsupported record_bytes {record_bytes} (expected {RECORD_BYTES})"));
    }
    if count > limit {
        return Err(format!("{label}: count {count} exceeds limit {limit}"));
    }

    let expected_size = HEADER_BYTES + count * record_bytes;
    if data.len() != expected_size {
        return Err(format!("{label}: size mismatch (got {}, expected {expected_size})", data.len()));
    }

    let raw_settings = &data[24..64];
    if !is_lower_hex(raw_settings) {
        return Err(format!("{label}: invalid settings SHA-1 {:?}", String::from_utf8_lossy(raw_settings)));
    }
    let settings_sha1 = String::from_utf8(raw_settings.to_vec())
        .map_err(|e| format!("{label}: settings UTF-8 error: {e}"))?;

    let stored_checksum = read_u64_le(data, 64);
    let payload = &data[HEADER_BYTES..];
    let computed_checksum = fnv1a_64(payload);
    if computed_checksum != stored_checksum {
        return Err(format!(
            "{label}: FNV-1a checksum mismatch (stored={stored_checksum:#018x}, computed={computed_checksum:#018x})"
        ));
    }

    let mut records = Vec::with_capacity(count);
    for i in 0..count {
        let s = HEADER_BYTES + i * record_bytes;
        records.push(data[s..s + record_bytes].to_vec());
    }

    if check_duplicates {
        let mut seen = BTreeSet::new();
        for rec in &records {
            seen.insert(rec.as_slice());
        }
        if seen.len() != records.len() {
            return Err(format!(
                "{label}: contains duplicate records ({} dupes)",
                records.len() - seen.len()
            ));
        }
    }

    Ok(RecipeFile {
        settings_sha1,
        records,
        checksum: stored_checksum,
        raw_len: data.len(),
    })
}

pub fn build_payload(settings_sha1: &str, records: &[Vec<u8>], limit: usize) -> Result<(Vec<u8>, u64), String> {
    if records.len() > limit {
        return Err(format!("record count {} exceeds limit {limit}", records.len()));
    }
    let sb = settings_sha1.as_bytes();
    if sb.len() != 40 || !is_lower_hex(sb) {
        return Err(format!("invalid target settings SHA-1: {settings_sha1:?}"));
    }

    let mut payload = Vec::with_capacity(records.len() * RECORD_BYTES);
    for rec in records {
        if rec.len() != RECORD_BYTES {
            return Err(format!("invalid record length {} (expected {RECORD_BYTES})", rec.len()));
        }
        payload.extend_from_slice(rec);
    }

    let checksum = fnv1a_64(&payload);
    let mut out = Vec::with_capacity(HEADER_BYTES + payload.len());
    out.extend_from_slice(MAGIC);
    out.extend_from_slice(&VERSION.to_le_bytes());
    out.extend_from_slice(&STATE_BYTES.to_le_bytes());
    out.extend_from_slice(&(records.len() as u32).to_le_bytes());
    out.extend_from_slice(&(RECORD_BYTES as u32).to_le_bytes());
    out.extend_from_slice(sb);
    out.extend_from_slice(&checksum.to_le_bytes());
    debug_assert_eq!(out.len(), HEADER_BYTES);
    out.extend_from_slice(&payload);
    Ok((out, checksum))
}

pub fn atomic_write(path: &Path, data: &[u8]) -> Result<(), String> {
    let parent = path.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or_else(|| Path::new("."));
    fs::create_dir_all(parent).map_err(|e| format!("create_dir_all {}: {e}", parent.display()))?;
    let name = path.file_name().and_then(|n| n.to_str()).unwrap_or("out.bin");
    let pid = std::process::id();
    let tmp_path = parent.join(format!(".{name}.{pid}.tmp"));

    let write_res = (|| -> Result<(), std::io::Error> {
        let mut f = File::create(&tmp_path)?;
        f.write_all(data)?;
        f.flush()?;
        f.sync_all()?;
        drop(f);
        fs::rename(&tmp_path, path)?;
        Ok(())
    })();

    if let Err(e) = write_res {
        let _ = fs::remove_file(&tmp_path);
        return Err(format!("atomic_write {}: {e}", path.display()));
    }
    Ok(())
}

pub fn verify_file(path: &Path, limit: usize) -> Result<(), String> {
    let data = fs::read(path).map_err(|e| format!("read {}: {e}", path.display()))?;
    let rf = parse_and_validate(&data, &path.display().to_string(), limit, true)?;
    let sha256 = sha256_hex(&data);
    println!("VERIFY: PASS");
    println!("  path: {}", path.display());
    println!("  settings: {}", rf.settings_sha1);
    println!("  records: {}", rf.records.len());
    println!("  bytes: {}", rf.raw_len);
    println!("  fnv1a64: {:#018x}", rf.checksum);
    println!("  sha256: {sha256}");
    Ok(())
}

pub fn merge_files(
    inputs: &[PathBuf],
    out_path: &Path,
    target_settings: Option<&str>,
    limit: usize,
) -> Result<(), String> {
    if inputs.is_empty() {
        return Err("no input files provided".to_string());
    }

    let mut chosen_settings: Option<String> = target_settings.map(|s| s.to_string());
    let mut matched_files = 0usize;
    let mut skipped_settings = 0usize;
    let mut invalid_files = 0usize;
    let mut total_raw_records = 0usize;
    let mut unique: BTreeSet<Vec<u8>> = BTreeSet::new();

    for path in inputs {
        let data = match fs::read(path) {
            Ok(d) => d,
            Err(e) => {
                eprintln!("  invalid: {}: {e}", path.display());
                invalid_files += 1;
                continue;
            }
        };
        let rf = match parse_and_validate(&data, &path.display().to_string(), limit, false) {
            Ok(r) => r,
            Err(e) => {
                eprintln!("  invalid: {e}");
                invalid_files += 1;
                continue;
            }
        };
        let target = chosen_settings.get_or_insert_with(|| rf.settings_sha1.clone());
        if rf.settings_sha1 != *target {
            skipped_settings += 1;
            continue;
        }
        matched_files += 1;
        total_raw_records += rf.records.len();
        for rec in rf.records {
            unique.insert(rec);
        }
    }

    let target = chosen_settings.ok_or_else(|| "no valid SP2PIPE1 input files found".to_string())?;
    let mut sorted: Vec<Vec<u8>> = unique.into_iter().collect();
    if sorted.len() > limit {
        eprintln!("WARNING: truncating {} unique records to limit {limit}", sorted.len());
        sorted.truncate(limit);
    }

    let (out_bytes, checksum) = build_payload(&target, &sorted, limit)?;
    atomic_write(out_path, &out_bytes)?;
    let sha256 = sha256_hex(&out_bytes);

    println!("MERGED: {}", out_path.display());
    println!("  input_files: {}", inputs.len());
    println!("  matched_files: {matched_files}");
    println!("  skipped_incompatible_settings: {skipped_settings}");
    println!("  invalid_files: {invalid_files}");
    println!("  settings: {target}");
    println!("  total_raw_records: {total_raw_records}");
    println!("  unique_merged_records: {}", sorted.len());
    println!("  bytes: {}", out_bytes.len());
    println!("  fnv1a64: {checksum:#018x}");
    println!("  sha256: {sha256}");
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fnv1a_empty_matches_offset() {
        assert_eq!(fnv1a_64(b""), FNV1A_OFFSET);
    }

    #[test]
    fn sha256_known_vectors() {
        assert_eq!(
            sha256_hex(b""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
        );
        assert_eq!(
            sha256_hex(b"abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
        );
    }

    #[test]
    fn roundtrip_and_checksum_validation() {
        let mut r1 = vec![0x11u8; RECORD_BYTES];
        r1[0] = 0xAA;
        let mut r2 = vec![0x22u8; RECORD_BYTES];
        r2[0] = 0xBB;
        let (bin, csum) = build_payload(DEFAULT_SETTINGS, &[r1.clone(), r2.clone()], DEFAULT_LIMIT).unwrap();
        let parsed = parse_and_validate(&bin, "mem", DEFAULT_LIMIT, true).unwrap();
        assert_eq!(parsed.settings_sha1, DEFAULT_SETTINGS);
        assert_eq!(parsed.records.len(), 2);
        assert_eq!(parsed.checksum, csum);

        // Corrupt one byte -> must fail checksum check
        let mut bad = bin.clone();
        bad[HEADER_BYTES + 5] ^= 0x01;
        assert!(parse_and_validate(&bad, "bad", DEFAULT_LIMIT, true).is_err());

        // Duplicate check
        let (dup_bin, _) = build_payload(DEFAULT_SETTINGS, &[r1.clone(), r1], DEFAULT_LIMIT).unwrap();
        assert!(parse_and_validate(&dup_bin, "dup", DEFAULT_LIMIT, true).is_err());
        assert!(parse_and_validate(&dup_bin, "dup", DEFAULT_LIMIT, false).is_ok());
    }
}
