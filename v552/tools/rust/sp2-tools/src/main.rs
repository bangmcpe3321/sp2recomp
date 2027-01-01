// Copyright (C) 2026 sp2recomp contributors
// SPDX-License-Identifier: GPL-3.0-or-later

//! `sp2-tools`: Zero-dependency native Rust CLI for Splatoon 2 v5.5.2 binary asset tools.

mod msbt;
mod recipes;
mod sarc;
mod swizzle;
mod yaz0;

use std::env;
use std::fs;
use std::path::PathBuf;
use std::process::ExitCode;

fn usage() {
    eprintln!(
        "sp2-tools - Splatoon 2 v5.5.2 binary asset CLI (zero-dependency Rust)\n\
         \n\
         USAGE:\n\
         \tsp2-tools merge-recipes [--verify <file>] [--out <out.bin>] [--limit 8192] [--settings <sha1>] <in1.bin> [in2.bin ...]\n\
         \tsp2-tools yaz0 (decompress|compress) <in> <out>\n\
         \tsp2-tools sarc list <file.sarc|file.szs>\n\
         \tsp2-tools sarc unpack <file.sarc|file.szs> <out_dir>\n\
         \tsp2-tools sarc pack [--align 256] [--be] [--yaz0] <in_dir> <out_file>\n\
         \tsp2-tools msbt (inspect|dump|verify) <file.szs|file.msbt>\n\
         \tsp2-tools swizzle-test"
    );
}

fn cmd_merge_recipes(args: &[String]) -> Result<(), String> {
    let mut verify_path: Option<PathBuf> = None;
    let mut out_path: Option<PathBuf> = None;
    let mut limit = recipes::DEFAULT_LIMIT;
    let mut target_settings: Option<String> = None;
    let mut inputs: Vec<PathBuf> = Vec::new();

    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--verify" => {
                i += 1;
                verify_path = Some(PathBuf::from(args.get(i).ok_or("--verify requires a path")?));
            }
            "--out" | "--output" => {
                i += 1;
                out_path = Some(PathBuf::from(args.get(i).ok_or("--out requires a path")?));
            }
            "--limit" => {
                i += 1;
                let s = args.get(i).ok_or("--limit requires a number")?;
                limit = s.parse::<usize>().map_err(|e| format!("invalid --limit {s:?}: {e}"))?;
            }
            "--settings" => {
                i += 1;
                target_settings = Some(args.get(i).ok_or("--settings requires a SHA-1")?.clone());
            }
            other if other.starts_with("--") => return Err(format!("unknown flag: {other}")),
            p => inputs.push(PathBuf::from(p)),
        }
        i += 1;
    }

    if let Some(vp) = verify_path {
        return recipes::verify_file(&vp, limit);
    }

    let out = out_path.ok_or("--out is required unless --verify is used")?;
    recipes::merge_files(&inputs, &out, target_settings.as_deref(), limit)
}

fn cmd_yaz0(args: &[String]) -> Result<(), String> {
    if args.len() != 3 {
        return Err("usage: sp2-tools yaz0 (decompress|compress) <in> <out>".to_string());
    }
    let op = args[0].as_str();
    let in_path = PathBuf::from(&args[1]);
    let out_path = PathBuf::from(&args[2]);
    let data = fs::read(&in_path).map_err(|e| format!("read {}: {e}", in_path.display()))?;

    let result = match op {
        "decompress" => yaz0::decompress(&data)?,
        "compress" => yaz0::compress(&data, 0x100),
        _ => return Err(format!("unknown yaz0 subcommand: {op}")),
    };
    fs::write(&out_path, &result).map_err(|e| format!("write {}: {e}", out_path.display()))?;
    println!("YAZ0 {op}: {} ({}B) -> {} ({}B)", in_path.display(), data.len(), out_path.display(), result.len());
    Ok(())
}

fn cmd_sarc(args: &[String]) -> Result<(), String> {
    let op = args.first().map(|s| s.as_str()).ok_or("usage: sp2-tools sarc (list|unpack|pack) ...")?;
    match op {
        "list" => {
            if args.len() != 2 {
                return Err("usage: sp2-tools sarc list <file.sarc|file.szs>".to_string());
            }
            let (arc, was_yaz0) = sarc::load_sarc_or_szs(&PathBuf::from(&args[1]))?;
            println!(
                "SARC: {} entries (yaz0={was_yaz0}, hash_mult={:#x}, hash_order={})",
                arc.entries.len(),
                arc.hash_mult,
                if arc.verify_hash_order() { "OK" } else { "FAIL" }
            );
            for e in &arc.entries {
                println!("  {:08x}  {:>9}B  {}", e.hash, e.data.len(), e.name);
            }
            Ok(())
        }
        "unpack" => {
            if args.len() != 3 {
                return Err("usage: sp2-tools sarc unpack <file.sarc|file.szs> <out_dir>".to_string());
            }
            let (arc, _) = sarc::load_sarc_or_szs(&PathBuf::from(&args[1]))?;
            let count = sarc::unpack_to_dir(&arc, &PathBuf::from(&args[2]))?;
            println!("UNPACKED {count} files -> {}", args[2]);
            Ok(())
        }
        "pack" => {
            let mut align = sarc::DEFAULT_ALIGNMENT;
            let mut endian = sarc::Endianness::Little;
            let mut compress_yaz0 = false;
            let mut positional = Vec::new();
            let mut i = 1;
            while i < args.len() {
                match args[i].as_str() {
                    "--align" => {
                        i += 1;
                        let s = args.get(i).ok_or("--align requires a value")?;
                        align = s.parse::<usize>().map_err(|e| format!("invalid --align {s:?}: {e}"))?;
                    }
                    "--be" => endian = sarc::Endianness::Big,
                    "--yaz0" => compress_yaz0 = true,
                    other if other.starts_with("--") => return Err(format!("unknown flag: {other}")),
                    p => positional.push(PathBuf::from(p)),
                }
                i += 1;
            }
            if positional.len() != 2 {
                return Err("usage: sp2-tools sarc pack [--align 256] [--be] [--yaz0] <in_dir> <out_file>".to_string());
            }
            let files = sarc::collect_dir_files(&positional[0])?;
            let sarc_bytes = sarc::SarcArchive::pack(&files, endian, align);
            let final_bytes = if compress_yaz0 {
                yaz0::compress(&sarc_bytes, align as u32)
            } else {
                sarc_bytes
            };
            fs::write(&positional[1], &final_bytes)
                .map_err(|e| format!("write {}: {e}", positional[1].display()))?;
            println!(
                "PACKED {} files -> {} ({}B, yaz0={compress_yaz0}, align={align:#x})",
                files.len(),
                positional[1].display(),
                final_bytes.len()
            );
            Ok(())
        }
        _ => Err(format!("unknown sarc subcommand: {op}")),
    }
}

fn cmd_msbt(args: &[String]) -> Result<(), String> {
    if args.len() != 2 {
        return Err("usage: sp2-tools msbt (inspect|dump|verify) <file.szs|file.msbt>".to_string());
    }
    let op = args[0].as_str();
    let path = PathBuf::from(&args[1]);
    match op {
        "inspect" | "verify" => msbt::inspect_path(&path),
        "dump" => msbt::dump_path(&path),
        _ => Err(format!("unknown msbt subcommand: {op}")),
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = env::args().skip(1).collect();
    if args.is_empty() || matches!(args[0].as_str(), "-h" | "--help" | "help") {
        usage();
        return ExitCode::SUCCESS;
    }

    let res = match args[0].as_str() {
        "merge-recipes" => cmd_merge_recipes(&args[1..]),
        "yaz0" => cmd_yaz0(&args[1..]),
        "sarc" => cmd_sarc(&args[1..]),
        "msbt" => cmd_msbt(&args[1..]),
        "swizzle-test" => swizzle::run_self_test(),
        other => Err(format!("unknown command: {other}")),
    };

    match res {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("ERROR: {e}");
            ExitCode::FAILURE
        }
    }
}
