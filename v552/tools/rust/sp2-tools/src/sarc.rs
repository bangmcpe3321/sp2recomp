// Copyright (C) 2026 sp2recomp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

//! Nintendo SARC archive reader/writer (`SARC`/`SFAT`/`SFNT`), matching `oead` and Splatoon 2.
//!
//! Enforces strict ascending SFAT hash order with multiplier `0x65`.

use std::collections::BTreeMap;
use std::fs;
use std::path::Path;

pub const DEFAULT_HASH_MULT: u32 = 0x65;
pub const DEFAULT_ALIGNMENT: usize = 0x100;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Endianness {
    Little,
    Big,
}

impl Endianness {
    fn read_u16(self, data: &[u8], off: usize) -> u16 {
        match self {
            Endianness::Little => u16::from_le_bytes([data[off], data[off + 1]]),
            Endianness::Big => u16::from_be_bytes([data[off], data[off + 1]]),
        }
    }
    fn read_u32(self, data: &[u8], off: usize) -> u32 {
        match self {
            Endianness::Little => u32::from_le_bytes([data[off], data[off + 1], data[off + 2], data[off + 3]]),
            Endianness::Big => u32::from_be_bytes([data[off], data[off + 1], data[off + 2], data[off + 3]]),
        }
    }
    fn write_u16(self, out: &mut Vec<u8>, v: u16) {
        match self {
            Endianness::Little => out.extend_from_slice(&v.to_le_bytes()),
            Endianness::Big => out.extend_from_slice(&v.to_be_bytes()),
        }
    }
    fn write_u32(self, out: &mut Vec<u8>, v: u32) {
        match self {
            Endianness::Little => out.extend_from_slice(&v.to_le_bytes()),
            Endianness::Big => out.extend_from_slice(&v.to_be_bytes()),
        }
    }
}

pub fn name_hash(name: &str, mult: u32) -> u32 {
    let mut h = 0u32;
    for &b in name.as_bytes() {
        h = h.wrapping_mul(mult).wrapping_add(b as u32);
    }
    h
}

#[derive(Debug, Clone)]
pub struct SarcEntry {
    pub name: String,
    pub hash: u32,
    pub data: Vec<u8>,
}

#[derive(Debug, Clone)]
pub struct SarcArchive {
    pub endianness: Endianness,
    pub hash_mult: u32,
    pub entries: Vec<SarcEntry>,
}

impl SarcArchive {
    pub fn parse(data: &[u8]) -> Result<Self, String> {
        if data.len() < 20 || &data[0..4] != b"SARC" {
            return Err("invalid SARC magic".to_string());
        }
        let bom_raw = u16::from_le_bytes([data[6], data[7]]);
        let endianness = match bom_raw {
            0xFEFF => Endianness::Little,
            0xFFFE => Endianness::Big,
            _ => return Err(format!("invalid SARC BOM: {bom_raw:#06x}")),
        };
        let header_len = endianness.read_u16(data, 4) as usize;
        let file_size = endianness.read_u32(data, 8) as usize;
        let data_offset = endianness.read_u32(data, 12) as usize;
        let version = endianness.read_u16(data, 16);

        if version != 0x0100 {
            return Err(format!("unsupported SARC version: {version:#06x}"));
        }
        if file_size > data.len() {
            return Err(format!("SARC truncated: header={file_size} actual={}", data.len()));
        }

        let sfat_off = header_len;
        if sfat_off + 12 > data.len() || &data[sfat_off..sfat_off + 4] != b"SFAT" {
            return Err("missing SFAT section".to_string());
        }
        let sfat_header_len = endianness.read_u16(data, sfat_off + 4) as usize;
        let node_count = endianness.read_u16(data, sfat_off + 6) as usize;
        let hash_mult = endianness.read_u32(data, sfat_off + 8);

        let nodes_start = sfat_off + sfat_header_len;
        let sfnt_off = nodes_start + node_count * 16;
        if sfnt_off + 8 > data.len() || &data[sfnt_off..sfnt_off + 4] != b"SFNT" {
            return Err("missing SFNT section".to_string());
        }
        let sfnt_header_len = endianness.read_u16(data, sfnt_off + 4) as usize;
        let strings_start = sfnt_off + sfnt_header_len;

        let mut entries = Vec::with_capacity(node_count);
        for i in 0..node_count {
            let n = nodes_start + i * 16;
            let hash = endianness.read_u32(data, n);
            let attrs = endianness.read_u32(data, n + 4);
            let start = endianness.read_u32(data, n + 8) as usize;
            let end = endianness.read_u32(data, n + 12) as usize;

            let name = if (attrs & 0x0100_0000) != 0 {
                let name_rel = ((attrs & 0x00FF_FFFF) as usize) * 4;
                let name_pos = strings_start + name_rel;
                if name_pos >= data.len() {
                    return Err(format!("SFNT name offset out of bounds for node {i}"));
                }
                let nul = data[name_pos..]
                    .iter()
                    .position(|&b| b == 0)
                    .ok_or_else(|| format!("unterminated SFNT name for node {i}"))?;
                String::from_utf8(data[name_pos..name_pos + nul].to_vec())
                    .map_err(|e| format!("invalid UTF-8 name in SFNT node {i}: {e}"))?
            } else {
                format!("{hash:08x}.bin")
            };

            let abs_start = data_offset + start;
            let abs_end = data_offset + end;
            if abs_start > abs_end || abs_end > data.len() {
                return Err(format!(
                    "SARC data bounds out of range for '{name}' ({abs_start}..{abs_end}, len={})",
                    data.len()
                ));
            }
            entries.push(SarcEntry {
                name,
                hash,
                data: data[abs_start..abs_end].to_vec(),
            });
        }

        Ok(SarcArchive {
            endianness,
            hash_mult,
            entries,
        })
    }

    pub fn verify_hash_order(&self) -> bool {
        if self.hash_mult != DEFAULT_HASH_MULT {
            return false;
        }
        let mut prev = 0u32;
        for (i, e) in self.entries.iter().enumerate() {
            if i > 0 && e.hash < prev {
                return false;
            }
            if name_hash(&e.name, self.hash_mult) != e.hash {
                return false;
            }
            prev = e.hash;
        }
        true
    }

    pub fn pack(files: &BTreeMap<String, Vec<u8>>, endianness: Endianness, alignment: usize) -> Vec<u8> {
        let align = alignment.max(4);
        let align_up = |v: usize, a: usize| (v + (a - 1)) & !(a - 1);

        let mut sorted: Vec<(&str, u32, &[u8])> = files
            .iter()
            .map(|(name, data)| (name.as_str(), name_hash(name, DEFAULT_HASH_MULT), data.as_slice()))
            .collect();
        sorted.sort_by(|a, b| a.1.cmp(&b.1).then_with(|| a.0.cmp(b.0)));

        // Build SFNT table (each name padded to 4-byte boundary)
        let mut sfnt = Vec::new();
        let mut name_offsets = Vec::with_capacity(sorted.len());
        for (name, _, _) in &sorted {
            let off_words = (sfnt.len() / 4) as u32;
            name_offsets.push(off_words);
            sfnt.extend_from_slice(name.as_bytes());
            sfnt.push(0);
            while sfnt.len() % 4 != 0 {
                sfnt.push(0);
            }
        }

        let header_len = 0x14usize;
        let sfat_header_len = 0x0Cusize;
        let sfnt_header_len = 0x08usize;
        let pre_data_len = header_len + sfat_header_len + sorted.len() * 16 + sfnt_header_len + sfnt.len();
        let data_offset = align_up(pre_data_len, align);

        // Build data section and record relative offsets
        let mut data_buf = Vec::new();
        let mut ranges = Vec::with_capacity(sorted.len());
        for (_, _, bytes) in &sorted {
            let start = align_up(data_buf.len(), align);
            data_buf.resize(start, 0);
            data_buf.extend_from_slice(bytes);
            ranges.push((start as u32, (start + bytes.len()) as u32));
        }

        let total_size = data_offset + data_buf.len();
        let mut out = Vec::with_capacity(total_size);

        // SARC header (0x14 bytes)
        out.extend_from_slice(b"SARC");
        endianness.write_u16(&mut out, header_len as u16);
        endianness.write_u16(&mut out, 0xFEFF);
        endianness.write_u32(&mut out, total_size as u32);
        endianness.write_u32(&mut out, data_offset as u32);
        endianness.write_u16(&mut out, 0x0100);
        endianness.write_u16(&mut out, 0x0000);

        // SFAT header (0x0C bytes)
        out.extend_from_slice(b"SFAT");
        endianness.write_u16(&mut out, sfat_header_len as u16);
        endianness.write_u16(&mut out, sorted.len() as u16);
        endianness.write_u32(&mut out, DEFAULT_HASH_MULT);

        // SFAT nodes (16 bytes each)
        for (i, (_, hash, _)) in sorted.iter().enumerate() {
            let (s, e) = ranges[i];
            endianness.write_u32(&mut out, *hash);
            endianness.write_u32(&mut out, 0x0100_0000 | name_offsets[i]);
            endianness.write_u32(&mut out, s);
            endianness.write_u32(&mut out, e);
        }

        // SFNT header + table
        out.extend_from_slice(b"SFNT");
        endianness.write_u16(&mut out, sfnt_header_len as u16);
        endianness.write_u16(&mut out, 0x0000);
        out.extend_from_slice(&sfnt);

        out.resize(data_offset, 0);
        out.extend_from_slice(&data_buf);
        out
    }
}

pub fn load_sarc_or_szs(path: &Path) -> Result<(SarcArchive, bool), String> {
    let raw = fs::read(path).map_err(|e| format!("read {}: {e}", path.display()))?;
    if crate::yaz0::is_yaz0(&raw) {
        let dec = crate::yaz0::decompress(&raw)?;
        Ok((SarcArchive::parse(&dec)?, true))
    } else {
        Ok((SarcArchive::parse(&raw)?, false))
    }
}

pub fn unpack_to_dir(arc: &SarcArchive, out_dir: &Path) -> Result<usize, String> {
    fs::create_dir_all(out_dir).map_err(|e| format!("create_dir_all {}: {e}", out_dir.display()))?;
    for entry in &arc.entries {
        let dest = out_dir.join(&entry.name);
        if let Some(parent) = dest.parent() {
            fs::create_dir_all(parent).map_err(|e| format!("create_dir_all {}: {e}", parent.display()))?;
        }
        fs::write(&dest, &entry.data).map_err(|e| format!("write {}: {e}", dest.display()))?;
    }
    Ok(arc.entries.len())
}

pub fn collect_dir_files(dir: &Path) -> Result<BTreeMap<String, Vec<u8>>, String> {
    let mut files = BTreeMap::new();
    collect_recursive(dir, dir, &mut files)?;
    Ok(files)
}

fn collect_recursive(root: &Path, cur: &Path, files: &mut BTreeMap<String, Vec<u8>>) -> Result<(), String> {
    for ent in fs::read_dir(cur).map_err(|e| format!("read_dir {}: {e}", cur.display()))? {
        let ent = ent.map_err(|e| format!("dir entry error: {e}"))?;
        let p = ent.path();
        if p.is_dir() {
            collect_recursive(root, &p, files)?;
        } else {
            let rel = p
                .strip_prefix(root)
                .map_err(|e| format!("strip_prefix: {e}"))?
                .to_string_lossy()
                .replace('\\', "/");
            let data = fs::read(&p).map_err(|e| format!("read {}: {e}", p.display()))?;
            files.insert(rel, data);
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sarc_hash_order_and_roundtrip() {
        let mut files = BTreeMap::new();
        files.insert("WeaponName_Main.msbt".to_string(), b"hello".to_vec());
        files.insert("AmPm.msbt".to_string(), b"am/pm".to_vec());
        files.insert("subdir/test.bin".to_string(), vec![1, 2, 3, 4]);

        let packed = SarcArchive::pack(&files, Endianness::Little, DEFAULT_ALIGNMENT);
        let parsed = SarcArchive::parse(&packed).unwrap();
        assert!(parsed.verify_hash_order());
        assert_eq!(parsed.entries.len(), 3);
        for e in &parsed.entries {
            assert_eq!(files.get(&e.name).unwrap(), &e.data);
        }
    }
}
