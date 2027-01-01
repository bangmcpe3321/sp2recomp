// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Filesystem operations: shader cache scanner, game data check, save slot management,
//! and portable mod overlay sync (regular copies, never symlinks).

use std::fs::{self, File};
use std::io::{self, Read};
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use crate::config::{Config, Language, Prompts};

const SP2PIPE1_MAGIC: &[u8; 8] = b"SP2PIPE1";
const VN_MOD_REL: &str = "mods/vn-phase1";
const VN_ROMFS_REL: &str = "mods/vn-phase1/atmosphere/contents/01003BC0000A0000/romfs";
const PROMPTS_MOD_REL: &str = "mods/prompts-pc";
const PROMPTS_FONT_REL: &str = "mods/prompts-pc/romfs/Font/BmpFont_US.szs";

#[derive(Debug, Clone, Default)]
pub struct CacheStats {
    pub recipes: u64,
    pub pipeline_bytes: u64,
    pub cache_files: usize,
    pub has_data: bool,
}

impl CacheStats {
    pub fn short_status(&self) -> String {
        if !self.has_data {
            return "Warm on first run".to_string();
        }
        if self.recipes > 0 && self.pipeline_bytes > 0 {
            format!("{} recipes • {}", fmt_commas(self.recipes), fmt_mb(self.pipeline_bytes))
        } else if self.recipes > 0 {
            format!("{} recipes ready", fmt_commas(self.recipes))
        } else {
            format!("{} cache ready", fmt_mb(self.pipeline_bytes))
        }
    }

    pub fn detail(&self) -> String {
        if !self.has_data {
            return "No known-pipelines-v1.bin or pipelines_*.bin yet".to_string();
        }
        format!(
            "{} file{} in cache",
            self.cache_files,
            if self.cache_files == 1 { "" } else { "s" }
        )
    }
}

#[derive(Debug, Clone, Default)]
pub struct SaveInfo {
    pub exists: bool,
    pub bytes: u64,
    pub modified: String,
}

impl SaveInfo {
    pub fn short_status(&self) -> String {
        if !self.exists {
            return "Fresh / New Save".to_string();
        }
        format!("{}", fmt_kb(self.bytes))
    }

    pub fn detail(&self) -> String {
        if !self.exists {
            return "Starts clean on launch".to_string();
        }
        if self.modified.is_empty() {
            "Active save.dat".to_string()
        } else {
            self.modified.clone()
        }
    }
}

#[derive(Debug, Clone)]
pub struct GameDataStatus {
    pub ready: bool,
    pub short_status: String,
    pub detail: String,
}

#[derive(Debug, Clone)]
pub struct RuntimeSnapshot {
    pub cache: CacheStats,
    pub game_data: GameDataStatus,
    pub active_save: SaveInfo,
    pub slots: [SaveInfo; 3],
}

pub fn fmt_commas(n: u64) -> String {
    let s = n.to_string();
    let bytes = s.as_bytes();
    let mut out = String::with_capacity(s.len() + s.len() / 3);
    for (i, &b) in bytes.iter().enumerate() {
        if i > 0 && (bytes.len() - i) % 3 == 0 {
            out.push(',');
        }
        out.push(b as char);
    }
    out
}

pub fn fmt_kb(bytes: u64) -> String {
    if bytes == 0 {
        return "0 KB".to_string();
    }
    let kb = ((bytes + 512) / 1024).max(1);
    format!("{} KB", kb)
}

pub fn fmt_mb(bytes: u64) -> String {
    if bytes == 0 {
        return "0 MB".to_string();
    }
    let mb = bytes as f64 / (1024.0 * 1024.0);
    if mb >= 10.0 {
        format!("{:.0} MB", mb)
    } else if mb >= 1.0 {
        format!("{:.1} MB", mb)
    } else {
        fmt_kb(bytes)
    }
}

/// Pure-Rust UTC date/time formatter without external crates.
fn unix_to_ymd_hms(secs: u64) -> (i64, u32, u32, u32, u32, u32) {
    let days = (secs / 86_400) as i64;
    let rem = secs % 86_400;
    let hour = (rem / 3_600) as u32;
    let min = ((rem % 3_600) / 60) as u32;
    let sec = (rem % 60) as u32;

    // Howard Hinnant's civil_from_days algorithm.
    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let doe = (z - era * 146_097) as u64;
    let yoe = (doe - doe / 1_460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe as i64 + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let year = if m <= 2 { y + 1 } else { y };
    (year, m as u32, d as u32, hour, min, sec)
}

fn format_modified(meta: &fs::Metadata) -> String {
    let Ok(t) = meta.modified() else {
        return String::new();
    };
    let Ok(dur) = t.duration_since(UNIX_EPOCH) else {
        return String::new();
    };
    let (y, m, d, hh, mm, _) = unix_to_ymd_hms(dur.as_secs());
    format!("{:04}-{:02}-{:02} {:02}:{:02}", y, m, d, hh, mm)
}

pub fn timestamp_tag() -> String {
    let secs = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0);
    let (y, m, d, hh, mm, ss) = unix_to_ymd_hms(secs);
    format!("{:04}{:02}{:02}_{:02}{:02}{:02}", y, m, d, hh, mm, ss)
}

/// Reads SP2PIPE1 header from `known-pipelines-v1.bin` (bytes 16..20 = u32 LE recipe count).
pub fn read_sp2pipe1_count(path: &Path) -> u64 {
    let Ok(mut f) = File::open(path) else {
        return 0;
    };
    let mut hdr = [0u8; 24];
    if f.read_exact(&mut hdr).is_err() {
        return 0;
    }
    if &hdr[0..8] != SP2PIPE1_MAGIC {
        return 0;
    }
    let count = u32::from_le_bytes([hdr[16], hdr[17], hdr[18], hdr[19]]);
    if count > 1_000_000 {
        return 0;
    }
    count as u64
}

fn is_pipeline_cache_file(path: &Path) -> bool {
    let Some(name) = path.file_name().and_then(|n| n.to_str()) else {
        return false;
    };
    name.starts_with("pipelines_") && name.ends_with(".bin") && name.len() > 14
}

fn scan_cache_dir(dir: &Path, best: &mut CacheStats) {
    if !dir.is_dir() {
        return;
    }
    let recipe_file = dir.join("known-pipelines-v1.bin");
    let recipes = if recipe_file.is_file() {
        read_sp2pipe1_count(&recipe_file)
    } else {
        0
    };

    let mut pipe_bytes = 0u64;
    let mut files = 0usize;
    if let Ok(entries) = fs::read_dir(dir) {
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_file() && is_pipeline_cache_file(&p) {
                if let Ok(meta) = entry.metadata() {
                    pipe_bytes += meta.len();
                    files += 1;
                }
            }
        }
    }

    if recipes == 0 && pipe_bytes == 0 {
        return;
    }

    let better = !best.has_data
        || recipes > best.recipes
        || (recipes == best.recipes && pipe_bytes > best.pipeline_bytes);
    if better {
        best.has_data = true;
        best.recipes = recipes;
        best.pipeline_bytes = pipe_bytes;
        best.cache_files = files;
    }
}

pub fn scan_cache_stats(data_dir: &Path) -> CacheStats {
    let mut best = CacheStats::default();
    let cache_root = data_dir.join("cache");
    scan_cache_dir(&cache_root, &mut best);

    let mods_cache = cache_root.join("mods");
    if let Ok(entries) = fs::read_dir(&mods_cache) {
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_dir() {
                scan_cache_dir(&p, &mut best);
            }
        }
    }
    best
}

/// Extracts the `<Content>...</Content>` value from a RecompLauncher `ready.xml` file.
pub fn parse_ready_xml_content(ready_xml: &Path) -> Option<String> {
    let text = fs::read_to_string(ready_xml).ok()?;
    let start_tag = "<Content>";
    let end_tag = "</Content>";
    let s = text.find(start_tag)? + start_tag.len();
    let e = text[s..].find(end_tag)? + s;
    let val = text[s..e].trim();
    if val.is_empty() || val.contains('/') || val.contains('\\') || val.contains("..") {
        return None;
    }
    Some(val.to_string())
}

fn is_valid_content_dir(dir: &Path, require_main_bin: bool) -> bool {
    let romfs_ok = dir.join("extract").join("romfs").is_dir();
    if !romfs_ok {
        return false;
    }
    if require_main_bin {
        dir.join("analysis").join("main.bin").is_file()
    } else {
        true
    }
}

fn scan_for_ready_xml(root: &Path, depth: usize) -> Option<PathBuf> {
    if depth == 0 || !root.is_dir() {
        return None;
    }
    let ready = root.join("ready.xml");
    if ready.is_file() {
        if let Some(content) = parse_ready_xml_content(&ready) {
            let cand = root.join("game").join(&content);
            if is_valid_content_dir(&cand, true) {
                return Some(root.to_path_buf());
            }
        }
    }
    if depth <= 1 {
        return None;
    }
    if let Ok(entries) = fs::read_dir(root) {
        for entry in entries.flatten() {
            let p = entry.path();
            if p.is_dir() {
                if let Some(found) = scan_for_ready_xml(&p, depth - 1) {
                    return Some(found);
                }
            }
        }
    }
    None
}

/// Resolves `data_dir` in priority order:
/// 1. `RECOMPLAUNCHER_DATA` env var if set and exists
/// 2. `<exe_dir>\recompdata` if it contains `ready.xml` or `game\`
/// 3. Scan `%LOCALAPPDATA%\RecompLauncher` and `%APPDATA%\RecompLauncher` (up to 3 levels deep)
///    for a folder containing a valid `ready.xml` + `game\content-*` (`extract\romfs` + `analysis\main.bin`)
/// 4. Fallback to `<exe_dir>\recompdata`
pub fn resolve_data_dir(exe_dir: &Path) -> PathBuf {
    if let Ok(val) = std::env::var("RECOMPLAUNCHER_DATA") {
        let trimmed = val.trim();
        if !trimmed.is_empty() {
            let p = PathBuf::from(trimmed);
            if p.is_dir() {
                return p;
            }
        }
    }

    let local = exe_dir.join("recompdata");
    if resolve_content_dir(exe_dir, &local).is_some() {
        return local;
    }

    for var in ["LOCALAPPDATA", "APPDATA"] {
        if let Ok(base) = std::env::var(var) {
            let trimmed = base.trim();
            if !trimmed.is_empty() {
                let root = PathBuf::from(trimmed).join("RecompLauncher");
                if let Some(found) = scan_for_ready_xml(&root, 4) {
                    return found;
                }
            }
        }
    }

    local
}

/// Resolves `content_dir` (`NX_DATA_ROOT`) in priority order:
/// 1. `<data_dir>\ready.xml` `<Content>` -> `<data_dir>\game\<content>` (with `extract\romfs`)
/// 2. Newest valid `<data_dir>\game\content-*` containing `extract\romfs`
/// 3. `<data_dir>\game` if it directly has `extract\romfs`
/// 4. `<exe_dir>` if it directly has `extract\romfs` (standalone dev layout)
pub fn resolve_content_dir(exe_dir: &Path, data_dir: &Path) -> Option<PathBuf> {
    let ready = data_dir.join("ready.xml");
    if ready.is_file() {
        if let Some(content) = parse_ready_xml_content(&ready) {
            let cand = data_dir.join("game").join(&content);
            if is_valid_content_dir(&cand, false) {
                return Some(cand);
            }
        }
    }

    let game_dir = data_dir.join("game");
    if game_dir.is_dir() {
        let mut best: Option<(SystemTime, PathBuf)> = None;
        if let Ok(entries) = fs::read_dir(&game_dir) {
            for entry in entries.flatten() {
                let p = entry.path();
                if !p.is_dir() {
                    continue;
                }
                let name = entry.file_name().to_string_lossy().to_string();
                if name.starts_with("content-") && is_valid_content_dir(&p, false) {
                    let mtime = entry
                        .metadata()
                        .and_then(|m| m.modified())
                        .unwrap_or(UNIX_EPOCH);
                    let replace = match &best {
                        None => true,
                        Some((best_t, best_p)) => mtime > *best_t || (mtime == *best_t && p > *best_p),
                    };
                    if replace {
                        best = Some((mtime, p));
                    }
                }
            }
        }
        if let Some((_, p)) = best {
            return Some(p);
        }
        if is_valid_content_dir(&game_dir, false) {
            return Some(game_dir);
        }
    }

    if is_valid_content_dir(exe_dir, false) {
        return Some(exe_dir.to_path_buf());
    }

    None
}

pub fn check_game_data(exe_dir: &Path, data_dir: &Path) -> GameDataStatus {
    if let Some(content_dir) = resolve_content_dir(exe_dir, data_dir) {
        let name = content_dir
            .file_name()
            .and_then(|n| n.to_str())
            .unwrap_or("extracted");
        return GameDataStatus {
            ready: true,
            short_status: "Ready".to_string(),
            detail: name.to_string(),
        };
    }

    GameDataStatus {
        ready: false,
        short_status: "Missing".to_string(),
        detail: "Run Set Up in RecompLauncher".to_string(),
    }
}

pub fn inspect_save(path: &Path) -> SaveInfo {
    let Ok(meta) = fs::metadata(path) else {
        return SaveInfo::default();
    };
    if !meta.is_file() {
        return SaveInfo::default();
    }
    SaveInfo {
        exists: true,
        bytes: meta.len(),
        modified: format_modified(&meta),
    }
}

pub fn save_root(data_dir: &Path) -> PathBuf {
    data_dir.join("saves")
}

pub fn active_save_path(data_dir: &Path) -> PathBuf {
    let in_saves = save_root(data_dir).join("save.dat");
    if in_saves.is_file() {
        return in_saves;
    }
    let legacy_save = data_dir.join("save").join("save.dat");
    if legacy_save.is_file() {
        return legacy_save;
    }
    let root_save = data_dir.join("save.dat");
    if root_save.is_file() {
        return root_save;
    }
    in_saves
}

pub fn slot_path(data_dir: &Path, slot_idx: usize) -> PathBuf {
    save_root(data_dir).join("slots").join(format!("slot{}.dat", slot_idx + 1))
}

pub fn snapshot_status(exe_dir: &Path, data_dir: &Path) -> RuntimeSnapshot {
    let active = active_save_path(data_dir);
    RuntimeSnapshot {
        cache: scan_cache_stats(data_dir),
        game_data: check_game_data(exe_dir, data_dir),
        active_save: inspect_save(&active),
        slots: [
            inspect_save(&slot_path(data_dir, 0)),
            inspect_save(&slot_path(data_dir, 1)),
            inspect_save(&slot_path(data_dir, 2)),
        ],
    }
}

pub fn backup_active_to_timestamp(data_dir: &Path) -> io::Result<Option<PathBuf>> {
    let active = active_save_path(data_dir);
    if !active.is_file() {
        return Ok(None);
    }
    let slots_dir = save_root(data_dir).join("slots");
    fs::create_dir_all(&slots_dir)?;
    let tag = timestamp_tag();
    let mut dst = slots_dir.join(format!("backup_{}.dat", tag));
    let mut suffix = 1u32;
    while dst.exists() {
        dst = slots_dir.join(format!("backup_{}_{}.dat", tag, suffix));
        suffix += 1;
    }
    fs::copy(&active, &dst)?;
    Ok(Some(dst))
}

pub fn backup_to_slot(data_dir: &Path, slot_idx: usize) -> Result<String, String> {
    let active = active_save_path(data_dir);
    if !active.is_file() {
        return Err("No active save.dat to back up.".to_string());
    }
    let dst = slot_path(data_dir, slot_idx);
    if let Some(parent) = dst.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("Failed to create slots folder: {}", e))?;
    }
    fs::copy(&active, &dst).map_err(|e| format!("Backup failed: {}", e))?;
    Ok(format!("Backed up active save.dat to Slot {}.", slot_idx + 1))
}

pub fn restore_from_slot(data_dir: &Path, slot_idx: usize) -> Result<String, String> {
    let src = slot_path(data_dir, slot_idx);
    if !src.is_file() {
        return Err(format!("Slot {} is empty.", slot_idx + 1));
    }
    let backed_up = backup_active_to_timestamp(data_dir)
        .map_err(|e| format!("Safety backup failed: {}", e))?;
    let active = save_root(data_dir).join("save.dat");
    if let Some(parent) = active.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("Failed to create save folder: {}", e))?;
    }
    fs::copy(&src, &active).map_err(|e| format!("Restore failed: {}", e))?;
    match backed_up {
        Some(p) => Ok(format!(
            "Restored Slot {} (previous backed up to {}).",
            slot_idx + 1,
            p.file_name().and_then(|n| n.to_str()).unwrap_or("backup.dat")
        )),
        None => Ok(format!("Restored Slot {}.", slot_idx + 1)),
    }
}

pub fn start_fresh_save(data_dir: &Path) -> Result<String, String> {
    let active = active_save_path(data_dir);
    if !active.is_file() {
        return Ok("Already on a fresh / new save.".to_string());
    }
    let backed_up = backup_active_to_timestamp(data_dir)
        .map_err(|e| format!("Safety backup failed: {}", e))?;
    fs::remove_file(&active).map_err(|e| format!("Failed to remove save.dat: {}", e))?;
    let bname = backed_up
        .as_ref()
        .and_then(|p| p.file_name())
        .and_then(|n| n.to_str())
        .unwrap_or("backup.dat");
    Ok(format!("Fresh save ready! Previous saved to {}.", bname))
}

fn copy_dir_recursive(src: &Path, dst: &Path) -> io::Result<()> {
    fs::create_dir_all(dst)?;
    for entry in fs::read_dir(src)? {
        let entry = entry?;
        let ty = entry.file_type()?;
        let from = entry.path();
        let to = dst.join(entry.file_name());
        if ty.is_dir() {
            copy_dir_recursive(&from, &to)?;
        } else if ty.is_file() {
            fs::copy(&from, &to)?;
        }
    }
    Ok(())
}

/// Syncs language overlay, button prompts overlay, and pipeline seed into `<data_dir>`.
/// Uses regular file copies only (never symlinks).
/// Returns `true` if any mod directory under `<data_dir>/mods` is active.
pub fn sync_overlays_and_seed(cfg: &Config, exe_dir: &Path, data_dir: &Path) -> io::Result<bool> {
    let mut mods_active = false;

    // 1. Vietnamese language overlay
    let vn_mod_dir = data_dir.join(VN_MOD_REL);
    if cfg.language == Language::Vietnamese {
        let vn_src = exe_dir.join("lang").join("vi").join("romfs");
        if vn_src.is_dir() {
            if vn_mod_dir.exists() {
                let _ = fs::remove_dir_all(&vn_mod_dir);
            }
            copy_dir_recursive(&vn_src, &data_dir.join(VN_ROMFS_REL))?;
            mods_active = true;
        } else if vn_mod_dir.is_dir() {
            mods_active = true;
        }
    } else if vn_mod_dir.exists() {
        let _ = fs::remove_dir_all(&vn_mod_dir);
    }

    // 2. Button prompts overlay
    let prompts_mod_dir = data_dir.join(PROMPTS_MOD_REL);
    if cfg.prompts == Prompts::Switch {
        if prompts_mod_dir.exists() {
            let _ = fs::remove_dir_all(&prompts_mod_dir);
        }
    } else {
        let p_src = exe_dir
            .join("prompts")
            .join(cfg.prompts.as_str())
            .join("romfs")
            .join("Font")
            .join("BmpFont_US.szs");
        let p_dst = data_dir.join(PROMPTS_FONT_REL);
        if p_src.is_file() {
            if let Some(parent) = p_dst.parent() {
                fs::create_dir_all(parent)?;
            }
            fs::copy(&p_src, &p_dst)?;
            mods_active = true;
        } else if prompts_mod_dir.is_dir() {
            mods_active = true;
        }
    }

    // 3. Seed known-pipelines-v1.bin if missing or smaller (never overwrite larger user file)
    let seed_src = exe_dir.join("seed").join("known-pipelines-v1.bin");
    if seed_src.is_file() {
        let seed_dst = data_dir.join("cache").join("known-pipelines-v1.bin");
        let src_len = fs::metadata(&seed_src).map(|m| m.len()).unwrap_or(0);
        let dst_len = fs::metadata(&seed_dst).map(|m| m.len()).unwrap_or(0);
        if !seed_dst.is_file() || dst_len < src_len {
            if let Some(parent) = seed_dst.parent() {
                fs::create_dir_all(parent)?;
            }
            fs::copy(&seed_src, &seed_dst)?;
        }
    }

    // Also detect any other user-installed mod folders in <data_dir>/mods
    if !mods_active {
        let mods_root = data_dir.join("mods");
        if let Ok(entries) = fs::read_dir(&mods_root) {
            for entry in entries.flatten() {
                let name = entry.file_name();
                let name_str = name.to_string_lossy();
                if entry.path().is_dir() && !name_str.starts_with('.') {
                    mods_active = true;
                    break;
                }
            }
        }
    }

    Ok(mods_active)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "sp2_boot_menu_test_{}_{}_{}",
            name,
            std::process::id(),
            timestamp_tag()
        ));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    fn make_sp2pipe1(count: u32, extra_bytes: usize) -> Vec<u8> {
        let mut buf = vec![0u8; 24 + extra_bytes];
        buf[0..8].copy_from_slice(b"SP2PIPE1");
        buf[16..20].copy_from_slice(&count.to_le_bytes());
        buf
    }

    #[test]
    fn sp2pipe1_header_scanner() {
        let dir = temp_dir("pipe_scan");
        let cache = dir.join("cache");
        fs::create_dir_all(&cache).unwrap();
        fs::write(cache.join("known-pipelines-v1.bin"), make_sp2pipe1(1234, 64)).unwrap();
        fs::write(cache.join("pipelines_abc.bin"), vec![0u8; 2048]).unwrap();

        let stats = scan_cache_stats(&dir);
        assert!(stats.has_data);
        assert_eq!(stats.recipes, 1234);
        assert_eq!(stats.pipeline_bytes, 2048);
        assert_eq!(stats.cache_files, 1);

        // Mods subdir with higher recipe count should win.
        let mod_cache = cache.join("mods").join("vn");
        fs::create_dir_all(&mod_cache).unwrap();
        fs::write(mod_cache.join("known-pipelines-v1.bin"), make_sp2pipe1(2500, 128)).unwrap();
        let stats2 = scan_cache_stats(&dir);
        assert_eq!(stats2.recipes, 2500);

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn save_backup_restore_fresh_flow() {
        let dir = temp_dir("saves");
        let sroot = save_root(&dir);
        fs::create_dir_all(&sroot).unwrap();
        fs::write(sroot.join("save.dat"), b"ORIG_SAVE").unwrap();

        backup_to_slot(&dir, 0).unwrap();
        assert_eq!(fs::read(slot_path(&dir, 0)).unwrap(), b"ORIG_SAVE");

        fs::write(sroot.join("save.dat"), b"NEW_PROGRESS").unwrap();
        restore_from_slot(&dir, 0).unwrap();
        assert_eq!(fs::read(sroot.join("save.dat")).unwrap(), b"ORIG_SAVE");

        // Verify timestamped backup was created
        let backups: Vec<_> = fs::read_dir(sroot.join("slots"))
            .unwrap()
            .flatten()
            .filter(|e| e.file_name().to_string_lossy().starts_with("backup_"))
            .collect();
        assert!(!backups.is_empty());

        start_fresh_save(&dir).unwrap();
        assert!(!sroot.join("save.dat").exists());

        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn ready_xml_and_content_fallback() {
        let root = temp_dir("content_res");
        let exe_dir = root.join("exe");
        let data_dir = root.join("data");
        fs::create_dir_all(&exe_dir).unwrap();
        fs::create_dir_all(&data_dir).unwrap();

        // No content yet
        assert!(resolve_content_dir(&exe_dir, &data_dir).is_none());

        // ready.xml points to content-aaa
        let c1 = data_dir.join("game/content-0123456789abcdef0123456789abcdef");
        fs::create_dir_all(c1.join("extract/romfs")).unwrap();
        fs::write(
            data_dir.join("ready.xml"),
            "<SetupState><Version>1</Version><Content>content-0123456789abcdef0123456789abcdef</Content></SetupState>",
        )
        .unwrap();
        assert_eq!(
            parse_ready_xml_content(&data_dir.join("ready.xml")).as_deref(),
            Some("content-0123456789abcdef0123456789abcdef")
        );
        assert_eq!(resolve_content_dir(&exe_dir, &data_dir), Some(c1.clone()));

        // Without ready.xml, fallback to game/content-*
        fs::remove_file(data_dir.join("ready.xml")).unwrap();
        assert_eq!(resolve_content_dir(&exe_dir, &data_dir), Some(c1));

        // Standalone dev layout: <exe_dir>/extract/romfs
        let empty_data = root.join("empty_data");
        fs::create_dir_all(&empty_data).unwrap();
        fs::create_dir_all(exe_dir.join("extract/romfs")).unwrap();
        assert_eq!(resolve_content_dir(&exe_dir, &empty_data), Some(exe_dir));

        // Empty recompdata/game folder must NOT be treated as ready content.
        let empty_local = root.join("empty_local");
        let empty_local_data = empty_local.join("recompdata");
        fs::create_dir_all(empty_local_data.join("game")).unwrap();
        assert!(resolve_content_dir(&empty_local, &empty_local_data).is_none());

        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn mod_overlay_and_seed_sync() {
        let root = temp_dir("overlays");
        let exe_dir = root.join("exe");
        let data_dir = root.join("data");
        fs::create_dir_all(exe_dir.join("lang/vi/romfs/Msg")).unwrap();
        fs::write(exe_dir.join("lang/vi/romfs/Msg/a.msbt"), b"vi_msg").unwrap();
        fs::create_dir_all(exe_dir.join("prompts/kbm/romfs/Font")).unwrap();
        fs::write(exe_dir.join("prompts/kbm/romfs/Font/BmpFont_US.szs"), b"kbm_font").unwrap();
        fs::create_dir_all(exe_dir.join("seed")).unwrap();
        fs::write(exe_dir.join("seed/known-pipelines-v1.bin"), make_sp2pipe1(100, 100)).unwrap();

        let mut cfg = Config::default();
        cfg.language = Language::Vietnamese;
        cfg.prompts = Prompts::Kbm;
        assert!(sync_overlays_and_seed(&cfg, &exe_dir, &data_dir).unwrap());
        assert_eq!(
            fs::read(data_dir.join(VN_ROMFS_REL).join("Msg/a.msbt")).unwrap(),
            b"vi_msg"
        );
        assert_eq!(
            fs::read(data_dir.join(PROMPTS_FONT_REL)).unwrap(),
            b"kbm_font"
        );
        assert!(data_dir.join("cache/known-pipelines-v1.bin").is_file());

        // Larger user cache file must NEVER be overwritten by smaller seed.
        let bigger = make_sp2pipe1(999, 5000);
        fs::write(data_dir.join("cache/known-pipelines-v1.bin"), &bigger).unwrap();
        cfg.language = Language::EnglishUs;
        cfg.prompts = Prompts::Switch;
        assert!(!sync_overlays_and_seed(&cfg, &exe_dir, &data_dir).unwrap());
        assert!(!data_dir.join(VN_MOD_REL).exists());
        assert!(!data_dir.join(PROMPTS_MOD_REL).exists());
        assert_eq!(
            fs::read(data_dir.join("cache/known-pipelines-v1.bin")).unwrap().len(),
            bigger.len()
        );

let _ = fs::remove_dir_all(&root);
    }
}
