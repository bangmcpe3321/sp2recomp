// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Standalone, zero-dependency, Splatoon-styled Win32 + GDI+ pre-boot launcher
//! for Splatoon 2 (`sp2-boot-menu.exe`).

#![windows_subsystem = "windows"]

mod config;
mod ffi;
mod fs_ops;
mod ui;

use std::fs;
use std::io::{self, Write};
use std::os::windows::process::CommandExt;
use std::path::{Path, PathBuf};
use std::process::{Child, Command, ExitCode};
use std::ptr;

use config::{build_launch_plan, launch_plan_to_json, Config, LaunchPlan};
use ffi::{message_box, CREATE_NO_WINDOW, MB_ICONERROR, MB_OK};
use fs_ops::{resolve_content_dir, resolve_data_dir, sync_overlays_and_seed};

fn show_error_box(title: &str, msg: &str) {
    unsafe {
        message_box(ptr::null_mut(), title, msg, MB_OK | MB_ICONERROR);
    }
}

fn read_log_tail(log_path: &Path, max_lines: usize) -> String {
    let Ok(text) = fs::read_to_string(log_path) else {
        return String::new();
    };
    let lines: Vec<&str> = text.lines().collect();
    let start = lines.len().saturating_sub(max_lines);
    lines[start..].join("\n")
}

fn exit_code_hint(code: u32) -> &'static str {
    match code {
        0xC000_0135 => "A required DLL is missing.",
        0xC000_001D => "Unsupported CPU instruction (this build may require AVX2).",
        0xC000_0005 => "Memory access violation (crash).",
        1 => "Startup error (check game files and log below).",
        3 => "Low RAM guard stopped launch (close background apps and retry).",
        _ => "The game exited unexpectedly.",
    }
}

fn resolve_exe_dir() -> PathBuf {
    std::env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(PathBuf::from))
        .unwrap_or_else(|| PathBuf::from("."))
}

fn spawn_and_wait(plan: &LaunchPlan) -> Result<(), String> {
    if !plan.game_exe.is_file() {
        return Err(format!(
            "Game executable not found:\n{}",
            plan.game_exe.display()
        ));
    }

    let mut nex_child: Option<Child> = None;

    if let Some(nex) = &plan.nex {
        if nex.exe.is_file() {
            let mut cmd = Command::new(&nex.exe);
            cmd.args(&nex.args).creation_flags(CREATE_NO_WINDOW);
            if let Some(dir) = nex.exe.parent() {
                cmd.current_dir(dir);
            }
            if let Ok(child) = cmd.spawn() {
                nex_child = Some(child);
            }
        }
    }

    let cache_dir = plan.data_dir.join("cache");
    let mut game_cmd = Command::new(&plan.game_exe);
    if cache_dir.is_dir() {
        game_cmd.current_dir(&cache_dir);
    } else if let Some(dir) = plan.game_exe.parent() {
        game_cmd.current_dir(dir);
    }
    for key in &plan.env_clear {
        game_cmd.env_remove(key);
    }
    for (k, v) in &plan.env_set {
        game_cmd.env(k, v);
    }

    let launch_res = game_cmd.spawn().and_then(|mut child| child.wait());

    // Always clean up spawned local NEX child cleanly when game exits.
    if let Some(mut nex) = nex_child {
        let _ = nex.kill();
        let _ = nex.wait();
    }

    let status = launch_res.map_err(|e| {
        format!(
            "Failed to launch {}:\n{}",
            plan.game_exe.display(),
            e
        )
    })?;

    if !status.success() {
        let code = status.code().map(|c| c as u32).unwrap_or(u32::MAX);
        let log_path = plan.data_dir.join("logs").join("game.log");
        let tail = read_log_tail(&log_path, 12);
        let mut msg = format!(
            "Splatoon 2 exited with code 0x{:08X} ({}).\n{}\n\nLog: {}",
            code,
            status.code().unwrap_or(-1),
            exit_code_hint(code),
            log_path.display()
        );
        if !tail.is_empty() {
            msg.push_str("\n\nLast log lines:\n");
            msg.push_str(&tail);
        }
        return Err(msg);
    }

    Ok(())
}

fn parse_data_arg(args: &[String]) -> Option<PathBuf> {
    let mut i = 0;
    while i < args.len() {
        let a = &args[i];
        if let Some(rest) = a.strip_prefix("--data=") {
            let trimmed = rest.trim();
            if !trimmed.is_empty() {
                return Some(PathBuf::from(trimmed));
            }
        } else if a == "--data" {
            if let Some(next) = args.get(i + 1) {
                let trimmed = next.trim();
                if !trimmed.is_empty() {
                    return Some(PathBuf::from(trimmed));
                }
            }
        }
        i += 1;
    }
    None
}

fn load_recomp_controls(exe_dir: &Path, data_dir: &Path, plan: &mut LaunchPlan) {
    if !data_dir.join("controls.json").is_file() {
        return;
    }
    let helper_exe = exe_dir.join("sp2recomp-helper.exe");
    if !helper_exe.is_file() {
        return;
    }
    let Ok(out) = Command::new(&helper_exe)
        .arg("--print-controls")
        .arg(format!("--data={}", data_dir.display()))
        .creation_flags(CREATE_NO_WINDOW)
        .output()
    else {
        return;
    };
    if !out.status.success() {
        return;
    }
    if let Ok(text) = String::from_utf8(out.stdout) {
        for line in text.lines() {
            if let Some((k, v)) = line.trim().split_once('=') {
                if k.starts_with("NX_BIND_") {
                    plan.env_set.insert(k.to_string(), v.to_string());
                }
            }
        }
    }
}

fn run() -> Result<(), String> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let exe_dir = resolve_exe_dir();
    let data_dir = parse_data_arg(&args).unwrap_or_else(|| resolve_data_dir(&exe_dir));
    let content_dir = resolve_content_dir(&exe_dir, &data_dir);
    let ini_path = data_dir.join("sp2-boot.ini");

    let cfg = Config::load_from(&ini_path);

    // Headless offscreen PNG preview mode: --render-preview <out_dir>
    if let Some(pos) = args.iter().position(|a| a == "--render-preview") {
        let out_dir = args
            .get(pos + 1)
            .map(PathBuf::from)
            .ok_or_else(|| "Usage: sp2-boot-menu --render-preview <out_dir>".to_string())?;
        ui::render_previews(&out_dir)?;
        return Ok(());
    }

    // Headless CLI verification modes: --dry-run [out.json] / --print-env
    if let Some(pos) = args.iter().position(|a| a == "--dry-run" || a == "--print-env") {
        let out_file = if args[pos] == "--dry-run" {
            args.get(pos + 1).cloned()
        } else {
            None
        };
        let mods_active = data_dir.join("mods").is_dir()
            && fs::read_dir(data_dir.join("mods"))
                .map(|it| it.flatten().any(|e| e.path().is_dir()))
                .unwrap_or(false);
        let plan = build_launch_plan(&cfg, &exe_dir, &data_dir, content_dir.as_deref(), mods_active);
        let json = launch_plan_to_json(&cfg, &plan);
        if let Some(path) = out_file {
            let p = PathBuf::from(path);
            if let Some(parent) = p.parent() {
                if !parent.as_os_str().is_empty() {
                    let _ = fs::create_dir_all(parent);
                }
            }
            fs::write(&p, json.as_bytes())
                .map_err(|e| format!("Failed to write dry-run output: {}", e))?;
        } else {
            let mut stdout = io::stdout();
            let _ = stdout.write_all(json.as_bytes());
            let _ = stdout.flush();
        }
        return Ok(());
    }

    let Some(chosen) = ui::show_launcher(cfg, exe_dir.clone(), data_dir.clone(), ini_path.clone()) else {
        return Ok(());
    };

    for sub in ["cache", "logs", "saves", "mods"] {
        fs::create_dir_all(data_dir.join(sub))
            .map_err(|e| format!("Failed to create {}: {}", sub, e))?;
    }

    let _ = chosen.save_to(&ini_path);
    let mods_active = sync_overlays_and_seed(&chosen, &exe_dir, &data_dir)
        .map_err(|e| format!("Failed to sync overlays: {}", e))?;
    let mut plan = build_launch_plan(&chosen, &exe_dir, &data_dir, content_dir.as_deref(), mods_active);
    load_recomp_controls(&exe_dir, &data_dir, &mut plan);
    if let Ok(override_exe) = std::env::var("SP2_GAME_EXE") {
        let trimmed = override_exe.trim();
        if !trimmed.is_empty() {
            plan.game_exe = PathBuf::from(trimmed);
        }
    }

    let spirv_dir = data_dir.join("cache").join("spirv");
    let results_tsv = spirv_dir.join("results.tsv");
    if !plan.env_set.contains_key("NX_SHADER_PACK_PATH") && !results_tsv.is_file() {
        let helper_exe = exe_dir.join("sp2recomp-helper.exe");
        let ready_xml = data_dir.join("ready.xml");
        if helper_exe.is_file() && ready_xml.is_file() {
            let mut cmd = Command::new(&helper_exe);
            cmd.arg("--compile-shaders-only")
                .arg(format!("--data={}", data_dir.display()))
                .creation_flags(CREATE_NO_WINDOW);
            if let Ok(status) = cmd.status() {
                if status.success() {
                    let pack_path = spirv_dir.join("prepared-v1.pack");
                    if pack_path.is_file() {
                        plan.env_set.insert(
                            "NX_SHADER_PACK_PATH".to_string(),
                            pack_path.to_string_lossy().to_string(),
                        );
                    }
                }
            }
        }
    }

    spawn_and_wait(&plan)?;
    Ok(())
}

fn main() -> ExitCode {
    unsafe {
        ffi::enable_per_monitor_dpi_awareness();
    }
    let args: Vec<String> = std::env::args().collect();
    let is_headless = args
        .iter()
        .any(|a| a == "--dry-run" || a == "--print-env" || a == "--render-preview");
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(msg) => {
            let _ = writeln!(io::stderr(), "sp2-boot-menu: {}", msg);
            if !is_headless {
                show_error_box("Splatoon 2 — Launch Error", &msg);
            }
            ExitCode::FAILURE
        }
    }
}
