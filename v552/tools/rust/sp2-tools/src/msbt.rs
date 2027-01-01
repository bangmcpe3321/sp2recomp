// Copyright (C) 2026 sp2recomp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

//! Nintendo MSBT (`MsgStdBn`) parser supporting UTF-16LE/BE, LBL1/ATR1/TXT2,
//! and Nintendo `0x000E` control tags + `0x000F` end tags.

use std::collections::BTreeMap;
use std::fs;
use std::path::Path;

pub const MAGIC: &[u8; 8] = b"MsgStdBn";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MsbtEndian {
    Little,
    Big,
}

impl MsbtEndian {
    fn read_u16(self, data: &[u8], off: usize) -> u16 {
        match self {
            MsbtEndian::Little => u16::from_le_bytes([data[off], data[off + 1]]),
            MsbtEndian::Big => u16::from_be_bytes([data[off], data[off + 1]]),
        }
    }
    fn read_u32(self, data: &[u8], off: usize) -> u32 {
        match self {
            MsbtEndian::Little => u32::from_le_bytes([data[off], data[off + 1], data[off + 2], data[off + 3]]),
            MsbtEndian::Big => u32::from_be_bytes([data[off], data[off + 1], data[off + 2], data[off + 3]]),
        }
    }
    fn write_u16(self, out: &mut Vec<u8>, v: u16) {
        match self {
            MsbtEndian::Little => out.extend_from_slice(&v.to_le_bytes()),
            MsbtEndian::Big => out.extend_from_slice(&v.to_be_bytes()),
        }
    }
}

#[derive(Debug, Clone)]
pub struct MsbtSection {
    pub magic: [u8; 4],
    pub pad: [u8; 8],
    pub payload: Vec<u8>,
}

#[derive(Debug, Clone)]
pub struct MsbtFile {
    pub endian: MsbtEndian,
    pub encoding: u8,
    pub version: u8,
    pub header_reserved: [u8; 2],
    pub header_tail: [u8; 10],
    pub sections: Vec<MsbtSection>,
    pub labels: BTreeMap<usize, String>,
    pub atr1_count: Option<u32>,
    pub raw_strings: Vec<Vec<u8>>,
}

#[derive(Debug, Clone)]
pub struct TokenizedEntry {
    pub text: String,
    pub tags: BTreeMap<String, Vec<u8>>,
}

fn align16(n: usize) -> usize {
    (n + 15) & !15
}

fn parse_lbl1(payload: &[u8], endian: MsbtEndian) -> Result<BTreeMap<usize, String>, String> {
    if payload.len() < 4 {
        return Ok(BTreeMap::new());
    }
    let num_groups = endian.read_u32(payload, 0) as usize;
    let mut labels = BTreeMap::new();
    for g in 0..num_groups {
        let base = 4 + g * 8;
        if base + 8 > payload.len() {
            return Err("truncated LBL1 group header".to_string());
        }
        let count = endian.read_u32(payload, base) as usize;
        let mut pos = endian.read_u32(payload, base + 4) as usize;
        for _ in 0..count {
            if pos >= payload.len() {
                return Err("truncated LBL1 entry".to_string());
            }
            let name_len = payload[pos] as usize;
            pos += 1;
            if pos + name_len + 4 > payload.len() {
                return Err("truncated LBL1 label name or index".to_string());
            }
            let name = String::from_utf8_lossy(&payload[pos..pos + name_len]).into_owned();
            pos += name_len;
            let idx = endian.read_u32(payload, pos) as usize;
            pos += 4;
            labels.insert(idx, name);
        }
    }
    Ok(labels)
}

pub fn parse_msbt(data: &[u8]) -> Result<MsbtFile, String> {
    if data.len() < 0x20 || &data[0..8] != MAGIC {
        return Err("invalid MSBT magic (expected MsgStdBn)".to_string());
    }
    let bom_raw = u16::from_le_bytes([data[8], data[9]]);
    let endian = match bom_raw {
        0xFEFF => MsbtEndian::Little,
        0xFFFE => MsbtEndian::Big,
        _ => return Err(format!("unsupported MSBT BOM: {bom_raw:#06x}")),
    };
    let encoding = data[12];
    let version = data[13];
    let num_sections = endian.read_u16(data, 14) as usize;
    if encoding != 1 || version != 3 {
        return Err(format!("unsupported MSBT encoding={encoding} version={version}"));
    }
    let file_size = endian.read_u32(data, 18) as usize;
    if file_size != data.len() {
        return Err(format!("MSBT size mismatch: header={file_size} actual={}", data.len()));
    }

    let mut header_reserved = [0u8; 2];
    header_reserved.copy_from_slice(&data[16..18]);
    let mut header_tail = [0u8; 10];
    header_tail.copy_from_slice(&data[22..32]);

    let mut pos = 0x20usize;
    let mut sections = Vec::with_capacity(num_sections);
    let mut labels = BTreeMap::new();
    let mut atr1_count = None;
    let mut raw_strings = Vec::new();

    for i in 0..num_sections {
        if pos + 16 > data.len() {
            return Err(format!("truncated MSBT section header {i}"));
        }
        let mut magic = [0u8; 4];
        magic.copy_from_slice(&data[pos..pos + 4]);
        let sec_len = endian.read_u32(data, pos + 4) as usize;
        let mut pad = [0u8; 8];
        pad.copy_from_slice(&data[pos + 8..pos + 16]);
        let p_start = pos + 16;
        let p_end = p_start + sec_len;
        if p_end > data.len() {
            return Err(format!("truncated MSBT section payload {}", String::from_utf8_lossy(&magic)));
        }
        let payload = data[p_start..p_end].to_vec();

        if &magic == b"LBL1" {
            labels = parse_lbl1(&payload, endian)?;
        } else if &magic == b"ATR1" && payload.len() >= 4 {
            atr1_count = Some(endian.read_u32(&payload, 0));
        } else if &magic == b"TXT2" {
            if payload.len() < 4 {
                return Err("truncated TXT2 section".to_string());
            }
            let count = endian.read_u32(&payload, 0) as usize;
            if 4 + count * 4 > payload.len() {
                return Err("truncated TXT2 offset table".to_string());
            }
            let mut offsets = Vec::with_capacity(count);
            for j in 0..count {
                offsets.push(endian.read_u32(&payload, 4 + j * 4) as usize);
            }
            raw_strings.reserve(count);
            for j in 0..count {
                let s = offsets[j];
                let e = if j + 1 < count { offsets[j + 1] } else { sec_len };
                if s > e || e > payload.len() {
                    return Err(format!("invalid TXT2 entry bounds idx={j}"));
                }
                raw_strings.push(payload[s..e].to_vec());
            }
        }

        sections.push(MsbtSection { magic, pad, payload });
        pos = p_start + align16(sec_len);
    }

    Ok(MsbtFile {
        endian,
        encoding,
        version,
        header_reserved,
        header_tail,
        sections,
        labels,
        atr1_count,
        raw_strings,
    })
}

pub fn tokenize_utf16_entry(raw: &[u8], endian: MsbtEndian) -> Result<TokenizedEntry, String> {
    if raw.len() < 2 || raw[raw.len() - 2] != 0 || raw[raw.len() - 1] != 0 {
        return Err("TXT2 entry missing UTF-16 null terminator".to_string());
    }
    let body = &raw[..raw.len() - 2];
    if body.len() % 2 != 0 {
        return Err("TXT2 entry has odd byte length".to_string());
    }

    let mut text = String::new();
    let mut tags = BTreeMap::new();
    let mut tag_idx = 0usize;
    let mut pos = 0usize;

    while pos < body.len() {
        let unit = endian.read_u16(body, pos);
        if unit == 0x000E {
            if pos + 8 > body.len() {
                return Err("truncated 0x000E tag header".to_string());
            }
            let param_len = endian.read_u16(body, pos + 6) as usize;
            let end = pos + 8 + param_len;
            if end > body.len() {
                return Err("truncated 0x000E tag payload".to_string());
            }
            let tok = format!("<<T{tag_idx}>>");
            tag_idx += 1;
            tags.insert(tok.clone(), body[pos..end].to_vec());
            text.push_str(&tok);
            pos = end;
        } else if unit == 0x000F {
            let end = pos + 6;
            if end > body.len() {
                return Err("truncated 0x000F tag".to_string());
            }
            let tok = format!("<<T{tag_idx}>>");
            tag_idx += 1;
            tags.insert(tok.clone(), body[pos..end].to_vec());
            text.push_str(&tok);
            pos = end;
        } else if unit == 0x000A {
            text.push('\n');
            pos += 2;
        } else if (0xD800..=0xDBFF).contains(&unit) && pos + 4 <= body.len() {
            let lo = endian.read_u16(body, pos + 2);
            let decoded = char::decode_utf16([unit, lo])
                .next()
                .ok_or_else(|| "empty surrogate decode".to_string())?
                .map_err(|e| format!("invalid UTF-16 surrogate pair: {e}"))?;
            text.push(decoded);
            pos += 4;
        } else {
            let decoded = char::from_u32(unit as u32)
                .ok_or_else(|| format!("invalid UTF-16 code unit: {unit:#06x}"))?;
            text.push(decoded);
            pos += 2;
        }
    }

    Ok(TokenizedEntry { text, tags })
}

pub fn encode_utf16_entry(entry: &TokenizedEntry, endian: MsbtEndian) -> Result<Vec<u8>, String> {
    let bytes = entry.text.as_bytes();
    let mut out = Vec::with_capacity(bytes.len() * 2 + 2);
    let mut i = 0usize;

    while i < bytes.len() {
        if bytes[i..].starts_with(b"<<T") {
            if let Some(rel_end) = entry.text[i..].find(">>") {
                let tok = &entry.text[i..i + rel_end + 2];
                let raw_tag = entry
                    .tags
                    .get(tok)
                    .ok_or_else(|| format!("unknown control tag token: {tok}"))?;
                out.extend_from_slice(raw_tag);
                i += rel_end + 2;
                continue;
            }
        }
        let ch = entry.text[i..].chars().next().unwrap();
        let mut u16_buf = [0u16; 2];
        for &u in ch.encode_utf16(&mut u16_buf).iter() {
            endian.write_u16(&mut out, u);
        }
        i += ch.len_utf8();
    }

    out.extend_from_slice(&[0, 0]);
    Ok(out)
}

pub fn inspect_path(path: &Path) -> Result<(), String> {
    let ext = path
        .extension()
        .and_then(|e| e.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    let raw = fs::read(path).map_err(|e| format!("read {}: {e}", path.display()))?;

    let mut total_files = 0usize;
    let mut total_entries = 0usize;
    let mut total_tags = 0usize;
    let mut errors = 0usize;

    if ext == "szs" || crate::yaz0::is_yaz0(&raw) || raw.starts_with(b"SARC") {
        let dec = if crate::yaz0::is_yaz0(&raw) {
            crate::yaz0::decompress(&raw)?
        } else {
            raw
        };
        let arc = crate::sarc::SarcArchive::parse(&dec)?;
        let hash_ok = arc.verify_hash_order();
        println!(
            "SARC: {} ({} entries, hash_mult={:#x}, hash_order={})",
            path.display(),
            arc.entries.len(),
            arc.hash_mult,
            if hash_ok { "OK" } else { "FAIL" }
        );
        for f in &arc.entries {
            if !f.name.to_ascii_lowercase().ends_with(".msbt") {
                continue;
            }
            total_files += 1;
            match parse_msbt(&f.data) {
                Ok(msbt) => {
                    let mut file_tags = 0usize;
                    let mut file_errs = 0usize;
                    for raw_e in &msbt.raw_strings {
                        match tokenize_utf16_entry(raw_e, msbt.endian) {
                            Ok(tok) => {
                                file_tags += tok.tags.len();
                                match encode_utf16_entry(&tok, msbt.endian) {
                                    Ok(rt) if rt == *raw_e => {}
                                    _ => file_errs += 1,
                                }
                            }
                            Err(_) => file_errs += 1,
                        }
                    }
                    total_entries += msbt.raw_strings.len();
                    total_tags += file_tags;
                    errors += file_errs;
                    let _ = file_errs;
                }
                Err(e) => {
                    eprintln!("  ERR {}: {e}", f.name);
                    errors += 1;
                }
            }
        }
    } else {
        total_files = 1;
        let msbt = parse_msbt(&raw)?;
        for raw_e in &msbt.raw_strings {
            match tokenize_utf16_entry(raw_e, msbt.endian) {
                Ok(tok) => {
                    total_tags += tok.tags.len();
                    match encode_utf16_entry(&tok, msbt.endian) {
                        Ok(rt) if rt == *raw_e => {}
                        _ => errors += 1,
                    }
                }
                Err(_) => errors += 1,
            }
        }
        total_entries = msbt.raw_strings.len();
    }

    println!(
        "MSBT INSPECT: files={total_files}, entries={total_entries}, tags={total_tags}, errors={errors}"
    );
    if errors > 0 {
        return Err(format!("msbt inspect found {errors} error(s)"));
    }
    Ok(())
}

pub fn dump_path(path: &Path) -> Result<(), String> {
    let raw = fs::read(path).map_err(|e| format!("read {}: {e}", path.display()))?;
    if crate::yaz0::is_yaz0(&raw) || raw.starts_with(b"SARC") {
        let dec = if crate::yaz0::is_yaz0(&raw) {
            crate::yaz0::decompress(&raw)?
        } else {
            raw
        };
        let arc = crate::sarc::SarcArchive::parse(&dec)?;
        for f in &arc.entries {
            if !f.name.to_ascii_lowercase().ends_with(".msbt") {
                continue;
            }
            let msbt = parse_msbt(&f.data)?;
            for (idx, raw_e) in msbt.raw_strings.iter().enumerate() {
                let tok = tokenize_utf16_entry(raw_e, msbt.endian)?;
                let lbl = msbt.labels.get(&idx).map(|s| s.as_str()).unwrap_or("");
                println!("{}::{} [{}] = {:?}", f.name, idx, lbl, tok.text);
            }
        }
    } else {
        let msbt = parse_msbt(&raw)?;
        for (idx, raw_e) in msbt.raw_strings.iter().enumerate() {
            let tok = tokenize_utf16_entry(raw_e, msbt.endian)?;
            let lbl = msbt.labels.get(&idx).map(|s| s.as_str()).unwrap_or("");
            println!("{} [{}] = {:?}", idx, lbl, tok.text);
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tokenize_and_reencode_with_nintendo_tags() {
        let mut raw = Vec::new();
        // "Hi"
        for u in [0x0048u16, 0x0069] {
            raw.extend_from_slice(&u.to_le_bytes());
        }
        // 0x000E open tag: unit=0x000E, group=0, type=4, param_len=2, payload=0x1234
        for u in [0x000Eu16, 0, 4, 2, 0x1234] {
            raw.extend_from_slice(&u.to_le_bytes());
        }
        // "\n!"
        for u in [0x000Au16, 0x0021] {
            raw.extend_from_slice(&u.to_le_bytes());
        }
        // 0x000F end tag: unit=0x000F, group=0, type=4
        for u in [0x000Fu16, 0, 4, 0] {
            raw.extend_from_slice(&u.to_le_bytes());
        }

        let tok = tokenize_utf16_entry(&raw, MsbtEndian::Little).unwrap();
        assert_eq!(tok.text, "Hi<<T0>>\n!<<T1>>");
        assert_eq!(tok.tags.len(), 2);
        let rt = encode_utf16_entry(&tok, MsbtEndian::Little).unwrap();
        assert_eq!(rt, raw);
    }
}
