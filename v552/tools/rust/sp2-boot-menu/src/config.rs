// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Launcher configuration, INI persistence, and `fast6` launch plan builder.

use std::collections::BTreeMap;
use std::fs;
use std::io;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum PlayMode {
    OfflineBots,
    RadminLan,
    RadminHost,
    RadminJoin,
    OpenPak,
}

impl PlayMode {
    pub const ALL: [PlayMode; 5] = [
        PlayMode::OfflineBots,
        PlayMode::RadminLan,
        PlayMode::RadminHost,
        PlayMode::RadminJoin,
        PlayMode::OpenPak,
    ];

    pub fn as_str(self) -> &'static str {
        match self {
            PlayMode::OfflineBots => "offline_bots",
            PlayMode::RadminLan => "radmin_lan",
            PlayMode::RadminHost => "radmin_host",
            PlayMode::RadminJoin => "radmin_join",
            PlayMode::OpenPak => "openpak",
        }
    }

    pub fn from_str(s: &str) -> Self {
        match s.trim().to_ascii_lowercase().as_str() {
            "offline_bots" | "offline" | "bots" => PlayMode::OfflineBots,
            "radmin_lan" | "lan" | "shoal" => PlayMode::RadminLan,
            "radmin_host" | "host" => PlayMode::RadminHost,
            "radmin_join" | "join" => PlayMode::RadminJoin,
            "openpak" | "rustendo" | "online" => PlayMode::OpenPak,
            _ => PlayMode::OfflineBots,
        }
    }

    pub fn is_enabled(self) -> bool {
        true
    }

    pub fn title(self) -> &'static str {
        match self {
            PlayMode::OfflineBots => "Offline",
            PlayMode::RadminLan => "LAN / Radmin VPN — Direct (The Shoal)",
            PlayMode::RadminHost => "LAN / Radmin VPN — Host Online Lobby",
            PlayMode::RadminJoin => "LAN / Radmin VPN — Join Friend's Lobby",
            PlayMode::OpenPak => "OpenPak Online (Cross-Play)",
        }
    }

    pub fn subtitle(self) -> &'static str {
        match self {
            PlayMode::OfflineBots => "Story, Octo Expansion & Shoal solo (no local NEX)",
            PlayMode::RadminLan => "Direct P2P Shoal LAN over local Wi-Fi or Radmin VPN",
            PlayMode::RadminHost => "Host sp2-local-nex over local Wi-Fi or Radmin VPN",
            PlayMode::RadminJoin => "Join a friend's hosted Wi-Fi or Radmin NEX lobby",
            PlayMode::OpenPak => "Online via openpak.org (cross-play with CFW Switch & Harbor)",
        }
    }

    pub fn needs_ip_input(self) -> bool {
        matches!(self, PlayMode::RadminLan | PlayMode::RadminHost | PlayMode::RadminJoin)
    }

    pub fn ip_label(self) -> &'static str {
        match self {
            PlayMode::RadminLan => "Friend's IP (192.168.x.x or 26.x.x.x):",
            PlayMode::RadminHost => "Your IP (192.168.x.x or 26.x.x.x):",
            PlayMode::RadminJoin => "Host Friend's IP (192.168.x.x or 26.x.x.x):",
            _ => "",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Language {
    EnglishUs,
    Vietnamese,
    Japanese,
    FrenchCa,
    SpanishLatam,
    EnglishGb,
    French,
    German,
    Spanish,
    Italian,
    Dutch,
    Russian,
}

impl Language {
    pub const ALL: [Language; 12] = [
        Language::EnglishUs,
        Language::Vietnamese,
        Language::Japanese,
        Language::FrenchCa,
        Language::SpanishLatam,
        Language::EnglishGb,
        Language::French,
        Language::German,
        Language::Spanish,
        Language::Italian,
        Language::Dutch,
        Language::Russian,
    ];

    pub fn as_str(self) -> &'static str {
        match self {
            Language::EnglishUs => "en-US",
            Language::Vietnamese => "vi",
            Language::Japanese => "ja",
            Language::FrenchCa => "fr-CA",
            Language::SpanishLatam => "es-419",
            Language::EnglishGb => "en-GB",
            Language::French => "fr",
            Language::German => "de",
            Language::Spanish => "es",
            Language::Italian => "it",
            Language::Dutch => "nl",
            Language::Russian => "ru",
        }
    }

    pub fn from_str(s: &str) -> Self {
        match s.trim().to_ascii_lowercase().as_str() {
            "vi" | "vietnamese" => Language::Vietnamese,
            "ja" | "jp" | "japanese" => Language::Japanese,
            "fr-ca" => Language::FrenchCa,
            "es-419" => Language::SpanishLatam,
            "en-gb" => Language::EnglishGb,
            "fr" | "french" => Language::French,
            "de" | "german" => Language::German,
            "es" | "spanish" => Language::Spanish,
            "it" | "italian" => Language::Italian,
            "nl" | "dutch" => Language::Dutch,
            "ru" | "russian" => Language::Russian,
            _ => Language::EnglishUs,
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            Language::EnglishUs => "English (US)",
            Language::Vietnamese => "Tiếng Việt",
            Language::Japanese => "日本語",
            Language::FrenchCa => "Français (CA)",
            Language::SpanishLatam => "Español (LA)",
            Language::EnglishGb => "English (UK)",
            Language::French => "Français",
            Language::German => "Deutsch",
            Language::Spanish => "Español (ES)",
            Language::Italian => "Italiano",
            Language::Dutch => "Nederlands",
            Language::Russian => "Русский",
        }
    }

    pub fn nx_language(self) -> &'static str {
        match self {
            Language::Vietnamese => "en-US",
            other => other.as_str(),
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Prompts {
    Kbm,
    Xbox,
    PlayStation,
    Switch,
}

impl Prompts {
    pub const ALL: [Prompts; 4] = [
        Prompts::Kbm,
        Prompts::Xbox,
        Prompts::PlayStation,
        Prompts::Switch,
    ];

    pub fn as_str(self) -> &'static str {
        match self {
            Prompts::Kbm => "kbm",
            Prompts::Xbox => "xbox",
            Prompts::PlayStation => "ps",
            Prompts::Switch => "switch",
        }
    }

    pub fn from_str(s: &str) -> Self {
        match s.trim().to_ascii_lowercase().as_str() {
            "kbm" | "pc" | "keyboard" => Prompts::Kbm,
            "xbox" => Prompts::Xbox,
            "ps" | "playstation" => Prompts::PlayStation,
            "switch" | "nintendo" => Prompts::Switch,
            _ => Prompts::Kbm,
        }
    }

    pub fn label(self) -> &'static str {
        match self {
            Prompts::Kbm => "Keyboard & Mouse",
            Prompts::Xbox => "Xbox",
            Prompts::PlayStation => "PlayStation",
            Prompts::Switch => "Switch",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Config {
    pub mode: PlayMode,
    pub online_provider: String,
    pub nickname: String,
    pub radmin_lan_ip: String,
    pub radmin_host_ip: String,
    pub radmin_join_ip: String,
    pub frame_gen: bool,
    pub handheld: bool,
    pub ultrawide: bool,
    pub fixed_resolution: bool,
    pub async_replay: bool,
    pub mouse_gyro: bool,
    pub switch_pro: bool,
    pub language: Language,
    pub prompts: Prompts,
    pub fullscreen: bool,
    pub fps_overlay: bool,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            mode: PlayMode::OfflineBots,
            online_provider: "openpak".to_string(),
            nickname: String::new(),
            radmin_lan_ip: "26.0.0.1".to_string(),
            radmin_host_ip: "26.0.0.1".to_string(),
            radmin_join_ip: "26.0.0.1".to_string(),
            frame_gen: true,
            handheld: false,
            ultrawide: false,
            fixed_resolution: true,
            async_replay: true,
            mouse_gyro: true,
            switch_pro: true,
            language: Language::EnglishUs,
            prompts: Prompts::Kbm,
            fullscreen: false,
            fps_overlay: true,
        }
    }
}

impl Config {
    pub fn active_ip(&self) -> &str {
        match self.mode {
            PlayMode::RadminLan => &self.radmin_lan_ip,
            PlayMode::RadminHost => &self.radmin_host_ip,
            PlayMode::RadminJoin => &self.radmin_join_ip,
            _ => "",
        }
    }

    pub fn set_active_ip(&mut self, value: String) {
        let trimmed = value.trim().to_string();
        match self.mode {
            PlayMode::RadminLan => self.radmin_lan_ip = trimmed,
            PlayMode::RadminHost => self.radmin_host_ip = trimmed,
            PlayMode::RadminJoin => self.radmin_join_ip = trimmed,
            _ => {}
        }
    }

    pub fn set_nickname(&mut self, value: String) {
        self.nickname = value
            .trim()
            .chars()
            .filter(|c| !c.is_control())
            .take(10)
            .collect();
    }

    pub fn to_ini(&self) -> String {
        let b = |v: bool| if v { "1" } else { "0" };
        format!(
            "# Splatoon 2 Portable Launcher Configuration\n\
             mode={}\n\
             online_provider={}\n\
             nickname={}\n\
             radmin_lan_ip={}\n\
             radmin_host_ip={}\n\
             radmin_join_ip={}\n\
             frame_gen={}\n\
             handheld={}\n\
             ultrawide={}\n\
             fixed_resolution={}\n\
             async_replay={}\n\
             mouse_gyro={}\n\
             switch_pro={}\n\
             language={}\n\
             prompts={}\n\
             fullscreen={}\n\
             fps_overlay={}\n",
            self.mode.as_str(),
            self.online_provider,
            self.nickname,
            self.radmin_lan_ip,
            self.radmin_host_ip,
            self.radmin_join_ip,
            b(self.frame_gen),
            b(self.handheld),
            b(self.ultrawide),
            b(self.fixed_resolution),
            b(self.async_replay),
            b(self.mouse_gyro),
            b(self.switch_pro),
            self.language.as_str(),
            self.prompts.as_str(),
            b(self.fullscreen),
            b(self.fps_overlay),
        )
    }

    pub fn from_ini(text: &str) -> Self {
        let mut cfg = Self::default();
        for raw_line in text.lines() {
            let line = raw_line.trim();
            if line.is_empty() || line.starts_with('#') || line.starts_with(';') || line.starts_with('[') {
                continue;
            }
            let Some((k, v)) = line.split_once('=') else {
                continue;
            };
            let key = k.trim().to_ascii_lowercase();
            let val = v.trim();
            let parse_bool = |s: &str| matches!(s, "1" | "true" | "yes" | "on" | "TRUE" | "ON");
            match key.as_str() {
                "mode" => {
                    if val.eq_ignore_ascii_case("rustendo") {
                        cfg.mode = PlayMode::OpenPak;
                        cfg.online_provider = "rustendo".to_string();
                    } else {
                        cfg.mode = PlayMode::from_str(val);
                    }
                }
                "online_provider" => {
                    if val.eq_ignore_ascii_case("rustendo") {
                        cfg.online_provider = "rustendo".to_string();
                    } else if val.eq_ignore_ascii_case("openpak") {
                        cfg.online_provider = "openpak".to_string();
                    }
                }
                "nickname" => cfg.set_nickname(val.to_string()),
                "radmin_lan_ip" => {
                    if !val.is_empty() {
                cfg.radmin_lan_ip = val.to_string();
                    }
                }
                "radmin_host_ip" => {
                    if !val.is_empty() {
                cfg.radmin_host_ip = val.to_string();
                    }
                }
                "radmin_join_ip" => {
                    if !val.is_empty() {
                cfg.radmin_join_ip = val.to_string();
                    }
                }
                "frame_gen" => cfg.frame_gen = parse_bool(val),
                "handheld" => cfg.handheld = parse_bool(val),
                "ultrawide" => cfg.ultrawide = parse_bool(val),
                "fixed_resolution" => cfg.fixed_resolution = parse_bool(val),
                "async_replay" => cfg.async_replay = parse_bool(val),
                "mouse_gyro" => cfg.mouse_gyro = parse_bool(val),
                "switch_pro" => cfg.switch_pro = parse_bool(val),
                "language" => cfg.language = Language::from_str(val),
                "prompts" => cfg.prompts = Prompts::from_str(val),
                "fullscreen" => cfg.fullscreen = parse_bool(val),
                "fps_overlay" => cfg.fps_overlay = parse_bool(val),
                _ => {}
            }
        }
        if !cfg.mode.is_enabled() {
            cfg.mode = PlayMode::OfflineBots;
        }
        cfg
    }

    pub fn load_from(path: &Path) -> Self {
        match fs::read_to_string(path) {
            Ok(text) => Self::from_ini(&text),
            Err(_) => Self::default(),
        }
    }

    pub fn save_to(&self, path: &Path) -> io::Result<()> {
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent)?;
        }
        fs::write(path, self.to_ini())
    }
}

#[derive(Debug, Clone)]
pub struct NexSpec {
    pub exe: PathBuf,
    pub args: Vec<String>,
}

#[derive(Debug, Clone)]
pub struct LaunchPlan {
    pub game_exe: PathBuf,
    pub data_dir: PathBuf,
    pub mods_active: bool,
    pub nex: Option<NexSpec>,
    pub env_set: BTreeMap<String, String>,
    pub env_clear: Vec<String>,
}

fn sanitize_ip(raw: &str, fallback: &str) -> String {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        fallback.to_string()
    } else {
        trimmed.to_string()
    }
}

pub fn build_launch_plan(
    cfg: &Config,
    exe_dir: &Path,
    data_dir: &Path,
    content_dir: Option<&Path>,
    mods_active: bool,
) -> LaunchPlan {
    let mut env_set = BTreeMap::new();
    let mut env_clear = Vec::new();
    let mut set = |k: &str, v: &str| {
        env_set.insert(k.to_string(), v.to_string());
    };

    // Core launcher + portable data root
    set("NX_SKIP_MENU", "1");
    let resolved_data_root = content_dir.unwrap_or(data_dir);
    set("NX_DATA_ROOT", &resolved_data_root.to_string_lossy());
    set("RECOMPLAUNCHER_DATA", &data_dir.to_string_lossy());
    let shader_compiler_root = exe_dir.join("tools").join("shader-compiler");
    if shader_compiler_root.is_dir() {
        set("NX_SHADER_COMPILER_ROOT", &shader_compiler_root.to_string_lossy());
    }
    set("NX_LOG", &data_dir.join("logs").join("game.log").to_string_lossy());
    let mods_dir = data_dir.join("mods");
    if mods_active {
        set("NX_MODS_ROOT", &mods_dir.to_string_lossy());
    } else {
        env_clear.push("NX_MODS_ROOT".to_string());
    }

    // RecompLauncher.cs / fast6 tuned renderer defaults
    set("NX_MEM_LIMIT_GB", "16");
    set("NX_MIN_FREE_GB", "2");
    set("NX_PIPELINE_RECIPES", "1");
    set("NX_ALPHA_TEST", "1");
    set("NX_HOST_AES", "1");
    set("NX_MODULE_VARIANTS", "1");
    set("NX_IMAGE_BACKING", "1");
    set("NX_IMAGE_RESIDENT_MB", "1536");
    set("NX_COMPACT_CMD_LISTS", "1");
    set("NX_KEEP_LISTS_MB", "256");
    set("NX_DYNAMIC_UBO", "1");
    set("NX_SHARE_PIPELINE_LAYOUTS", "1");
    set("NX_SHADER_INPUT_KEY", "1");
    set("NX_SHADER_MODULE_CAP", "4096");
    set("NX_PIPE_CAP", "8192");
    set("NX_RING_CACHED", "1");
    set("NX_TEX_RESOLVE_CACHE", "1");
    set("NX_DESC_BIND_CACHE", "1");
    set("NX_RETIRE_SLICES", "1");
    set("NX_STREAM_UPLOAD_COPY", "1");
    set("NX_CPU_UPLOAD_REVALIDATION", "1");
    set("NX_UPLOAD_INVALIDATION_BOUNDS", "1");
    set("NX_PREPARED_UPLOAD_LIFETIME", "1");
    set("NX_UNIFORM_CACHE_LIFETIME", "1");
    set("NX_UNIFORM_HINT_ALTERNATES", "1");
    set("NX_IMMUTABLE_UPLOAD_HINTS", "1");
    set("NX_BUFFER_RANGE_FASTPATH", "1");
    set("NX_UPLOAD_LOOKUP_FASTPATH", "1");
    set("NX_UPLOAD_POSITION_HINT", "1");
    set("NX_COMPACT_UNIFORMS", "1");
    set("NX_COMPACT_STORAGE_READS", "1");
    set("NX_HISTORY_POSITION_CACHE", "1");
    set("NX_UPLOAD_PREP_WORKERS", "4");
    set("NX_SUBMIT_CHUNK_DRAWS", "500");
    set("NX_PARALLEL_REPLAY", "0");
    set("NX_BATCH_UPLOAD_COPY", "0");
    set("NX_DYNAMIC_PIPELINE_STATE", "1");
    set("NX_EDS3", "1");
    set("NX_DYN_VERTEX_INPUT", "1");
    set("NX_PCORE_PIN", "1");
    set("NX_REBAR_UPLOAD_RING", "1");
    set("NX_UUB_NOOP_SKIP", "1");
    set("NX_WRITE_WATCH", "1");
    set("NX_STATIC_UPLOAD_CACHE", "1");
    set("NX_ASYNC_COUNTERS", "0");
    set("NX_PRESENT_PASS", "1");
    set("NX_FSR", "1");
    set("NX_SYNC_CHUNKS", "1");
    set("NX_STAGING_REUSE", "1");
    set("NX_IMAGE_CAPS_CACHE", "1");
    set("NX_IMAGE_ALLOCATION_REUSE", "1");
    set("NX_COMMAND_SNAPSHOT_CACHE", "1");
    set("NX_STREAM_UPLOAD_MIN_KB", "64");
    set("NX_PARALLEL_UPLOAD_PREP", "1");
    set("NX_PARALLEL_UPLOAD_MIN_KB", "256");

    let pack_path = data_dir.join("cache").join("spirv").join("prepared-v1.pack");
    if let Ok(env_pack) = std::env::var("NX_SHADER_PACK_PATH") {
        let trimmed = env_pack.trim();
        if !trimmed.is_empty() && Path::new(trimmed).is_file() {
            set("NX_SHADER_PACK_PATH", trimmed);
        }
    } else if pack_path.is_file() {
        set("NX_SHADER_PACK_PATH", &pack_path.to_string_lossy());
    }

    // Options
    set("NX_FRAME_GEN", if cfg.frame_gen { "1" } else { "0" });
    if cfg.ultrawide {
        set("NX_HANDHELD", "0");
        set("NX_SP2_RES_2580", "1");
        set("NX_SP2_ULTRAWIDE", "1");
        set("NX_PRESENT_ASPECT", "43:18");
        set("NX_RESOLUTION", "2580x1080");
    } else if cfg.handheld {
        set("NX_HANDHELD", "1");
        set("NX_SP2_RES_2580", "0");
        set("NX_SP2_ULTRAWIDE", "0");
        set("NX_PRESENT_ASPECT", "16:9");
        set("NX_RESOLUTION", "1280x720");
    } else {
        set("NX_HANDHELD", "0");
        set("NX_SP2_RES_2580", "0");
        set("NX_SP2_ULTRAWIDE", "0");
        set("NX_PRESENT_ASPECT", "16:9");
        set("NX_RESOLUTION", "1920x1080");
    }
    set(
        "NX_DISABLE_DYNAMIC_RESOLUTION",
        if cfg.fixed_resolution { "1" } else { "0" },
    );
    set("NX_SP2_LOD_MOD", "1");
    set("NX_SIXAXIS", "1");
    set("NX_SWITCH_PRO", if cfg.switch_pro { "1" } else { "0" });
    if cfg.async_replay {
        set("NX_REPLAY_THREAD", "1");
        set("NX_DEFERRED_SNAPSHOT", "1");
        set("NX_ASYNC_PRESENT", "1");
        set("NX_PIPELINED", "3");
    } else {
        set("NX_REPLAY_THREAD", "0");
        set("NX_DEFERRED_SNAPSHOT", "0");
        set("NX_ASYNC_PRESENT", "0");
        set("NX_PIPELINED", "1");
    }
    set("NX_MOUSE_GYRO", if cfg.mouse_gyro { "1" } else { "0" });
    set("NX_LANGUAGE", cfg.language.nx_language());
    set("NX_FULLSCREEN", if cfg.fullscreen { "1" } else { "0" });
    set("NX_FPS_OVERLAY", if cfg.fps_overlay { "1" } else { "0" });
    let nick = cfg.nickname.trim();
    if !nick.is_empty() {
        set("NX_NICKNAME", nick);
    } else {
        env_clear.push("NX_NICKNAME".to_string());
    }

    // Network / play mode
    let nex_exe = exe_dir.join("sp2-local-nex.exe");
    let nex = match cfg.mode {
        PlayMode::OfflineBots => {
            env_clear.push("NX_LOCAL_NEX_SERVER".to_string());
            env_clear.push("NX_VERSUS_RECON_BOTS".to_string());
            env_clear.push("NX_LAN_PEER".to_string());
            env_clear.push("NX_ONLINE_PROVIDER".to_string());
            env_clear.push("NX_OPENPAK".to_string());
            env_clear.push("NX_RUSTENDO".to_string());
            None
        }
        PlayMode::RadminLan => {
            let ip = sanitize_ip(&cfg.radmin_lan_ip, "26.0.0.1");
            set("NX_LAN_PEER", &ip);
            env_clear.push("NX_LOCAL_NEX_SERVER".to_string());
            env_clear.push("NX_VERSUS_RECON_BOTS".to_string());
            env_clear.push("NX_ONLINE_PROVIDER".to_string());
            env_clear.push("NX_OPENPAK".to_string());
            env_clear.push("NX_RUSTENDO".to_string());
            None
        }
        PlayMode::RadminHost => {
            let ip = sanitize_ip(&cfg.radmin_host_ip, "26.0.0.1");
            set("NX_LOCAL_NEX_SERVER", &format!("{}:60000", ip));
            set("NX_VERSUS_RECON_BOTS", "1");
            env_clear.push("NX_LAN_PEER".to_string());
            env_clear.push("NX_ONLINE_PROVIDER".to_string());
            env_clear.push("NX_OPENPAK".to_string());
            env_clear.push("NX_RUSTENDO".to_string());
            Some(NexSpec {
                exe: nex_exe,
                args: vec![
                    "--bind".to_string(),
                    "0.0.0.0".to_string(),
                    "--advertise-ip".to_string(),
                    ip,
                ],
            })
        }
        PlayMode::RadminJoin => {
            let ip = sanitize_ip(&cfg.radmin_join_ip, "26.0.0.1");
            set("NX_LOCAL_NEX_SERVER", &format!("{}:60000", ip));
            set("NX_VERSUS_RECON_BOTS", "1");
            env_clear.push("NX_LAN_PEER".to_string());
            env_clear.push("NX_ONLINE_PROVIDER".to_string());
            env_clear.push("NX_OPENPAK".to_string());
            env_clear.push("NX_RUSTENDO".to_string());
            None
        }
        PlayMode::OpenPak => {
            let provider = if cfg.online_provider.eq_ignore_ascii_case("rustendo") {
                "rustendo"
            } else {
                "openpak"
            };
            set("NX_ONLINE_PROVIDER", provider);
            if provider == "rustendo" {
                set("NX_RUSTENDO", "1");
                env_clear.push("NX_OPENPAK".to_string());
            } else {
                set("NX_OPENPAK", "1");
                env_clear.push("NX_RUSTENDO".to_string());
            }
            env_clear.push("NX_LOCAL_NEX_SERVER".to_string());
            env_clear.push("NX_VERSUS_RECON_BOTS".to_string());
            env_clear.push("NX_LAN_PEER".to_string());
            None
        }
    };

    LaunchPlan {
        game_exe: exe_dir.join("sp2-v552.exe"),
        data_dir: data_dir.to_path_buf(),
        mods_active,
        nex,
        env_set,
        env_clear,
    }
}

fn json_escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}

pub fn launch_plan_to_json(cfg: &Config, plan: &LaunchPlan) -> String {
    let mut s = String::new();
    s.push_str("{\n");
    s.push_str(&format!("  \"mode\": \"{}\",\n", json_escape(cfg.mode.as_str())));
    s.push_str(&format!("  \"language\": \"{}\",\n", json_escape(cfg.language.as_str())));
    s.push_str(&format!("  \"prompts\": \"{}\",\n", json_escape(cfg.prompts.as_str())));
    s.push_str(&format!(
        "  \"game_exe\": \"{}\",\n",
        json_escape(&plan.game_exe.to_string_lossy())
    ));
    s.push_str(&format!(
        "  \"data_dir\": \"{}\",\n",
        json_escape(&plan.data_dir.to_string_lossy())
    ));
    s.push_str(&format!("  \"mods_active\": {},\n", plan.mods_active));
    match &plan.nex {
        Some(nex) => {
            let args_json: Vec<String> = nex
                .args
                .iter()
                .map(|a| format!("\"{}\"", json_escape(a)))
                .collect();
            s.push_str("  \"nex\": {\n");
            s.push_str(&format!(
                "    \"exe\": \"{}\",\n",
                json_escape(&nex.exe.to_string_lossy())
            ));
            s.push_str(&format!("    \"args\": [{}]\n", args_json.join(", ")));
            s.push_str("  },\n");
        }
        None => {
            s.push_str("  \"nex\": null,\n");
        }
    }
    s.push_str("  \"env\": {\n");
    let entries: Vec<String> = plan
        .env_set
        .iter()
        .map(|(k, v)| format!("    \"{}\": \"{}\"", json_escape(k), json_escape(v)))
        .collect();
    s.push_str(&entries.join(",\n"));
    s.push_str("\n  },\n");
    let cleared: Vec<String> = plan
        .env_clear
        .iter()
        .map(|k| format!("\"{}\"", json_escape(k)))
        .collect();
    s.push_str(&format!("  \"env_clear\": [{}]\n", cleared.join(", ")));
    s.push_str("}\n");
    s
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ini_roundtrip() {
        let cfg = Config {
            mode: PlayMode::RadminHost,
            online_provider: "openpak".into(),
            nickname: "Inkling".into(),
            radmin_lan_ip: "26.10.20.30".into(),
            radmin_host_ip: "26.40.50.60".into(),
            radmin_join_ip: "26.70.80.90".into(),
            frame_gen: false,
            handheld: true,
            ultrawide: false,
            fixed_resolution: false,
            async_replay: false,
            mouse_gyro: false,
            switch_pro: false,
            language: Language::FrenchCa,
            prompts: Prompts::PlayStation,
            fullscreen: true,
            fps_overlay: false,
        };
        let ini = cfg.to_ini();
        let parsed = Config::from_ini(&ini);
        assert_eq!(parsed, cfg);

        let openpak_cfg = Config::from_ini("mode=openpak\n");
        assert_eq!(openpak_cfg.mode, PlayMode::OpenPak);
        assert_eq!(openpak_cfg.online_provider, "openpak");
        assert_eq!(openpak_cfg.mode.as_str(), "openpak");

        let legacy_cfg = Config::from_ini("mode=rustendo\n");
        assert_eq!(legacy_cfg.mode, PlayMode::OpenPak);
        assert_eq!(legacy_cfg.online_provider, "rustendo");
    }

    #[test]
    fn build_env_all_modes() {
        let exe_dir = Path::new("C:\\sp2");
        let data_dir = Path::new("C:\\sp2\\recompdata");
        let content_dir = Path::new("C:\\sp2\\recompdata\\game\\content-0123456789abcdef0123456789abcdef");

        // 1. Offline (no local NEX)
        let mut cfg = Config::default();
cfg.mode = PlayMode::OfflineBots;
        let plan = build_launch_plan(&cfg, exe_dir, data_dir, Some(content_dir), true);
        assert!(plan.nex.is_none());
        assert!(!plan.env_set.contains_key("NX_LOCAL_NEX_SERVER"));
        assert!(!plan.env_set.contains_key("NX_VERSUS_RECON_BOTS"));
        assert!(plan.env_clear.iter().any(|k| k == "NX_LOCAL_NEX_SERVER"));
        assert_eq!(plan.env_set.get("NX_DATA_ROOT").map(String::as_str), Some("C:\\sp2\\recompdata\\game\\content-0123456789abcdef0123456789abcdef"));
        assert_eq!(plan.env_set.get("RECOMPLAUNCHER_DATA").map(String::as_str), Some("C:\\sp2\\recompdata"));
        assert_eq!(plan.env_set.get("NX_LOG").map(String::as_str), Some("C:\\sp2\\recompdata\\logs\\game.log"));
        assert_eq!(plan.env_set.get("NX_MEM_LIMIT_GB").map(String::as_str), Some("16"));
        assert_eq!(plan.env_set.get("NX_MIN_FREE_GB").map(String::as_str), Some("2"));
        assert_eq!(plan.env_set.get("NX_PIPELINE_RECIPES").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_ALPHA_TEST").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_HOST_AES").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_MODULE_VARIANTS").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_IMAGE_BACKING").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_IMAGE_RESIDENT_MB").map(String::as_str), Some("1536"));
        assert_eq!(plan.env_set.get("NX_COMPACT_CMD_LISTS").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_KEEP_LISTS_MB").map(String::as_str), Some("256"));
        assert_eq!(plan.env_set.get("NX_DYNAMIC_UBO").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_SHARE_PIPELINE_LAYOUTS").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_SHADER_INPUT_KEY").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_SKIP_MENU").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_PIPE_CAP").map(String::as_str), Some("8192"));
        assert_eq!(plan.env_set.get("NX_SHADER_MODULE_CAP").map(String::as_str), Some("4096"));
        assert_eq!(plan.env_set.get("NX_REPLAY_THREAD").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_PIPELINED").map(String::as_str), Some("3"));
        assert_eq!(plan.env_set.get("NX_FRAME_GEN").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_HANDHELD").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_SP2_RES_2580").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_PRESENT_ASPECT").map(String::as_str), Some("16:9"));
        assert_eq!(plan.env_set.get("NX_DISABLE_DYNAMIC_RESOLUTION").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_SWITCH_PRO").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_SIXAXIS").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_FPS_OVERLAY").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_FSR").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_DYNAMIC_PIPELINE_STATE").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_EDS3").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_DYN_VERTEX_INPUT").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_PCORE_PIN").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_REBAR_UPLOAD_RING").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_UUB_NOOP_SKIP").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_WRITE_WATCH").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_STATIC_UPLOAD_CACHE").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_ASYNC_COUNTERS").map(String::as_str), Some("1"));
        assert!(!plan.env_set.contains_key("NX_NICKNAME"));
        assert!(plan.env_clear.iter().any(|k| k == "NX_NICKNAME"));
        assert!(plan.env_set.contains_key("NX_MODS_ROOT"));

        // 2. Radmin VPN Direct LAN
cfg.mode = PlayMode::RadminLan;
cfg.radmin_lan_ip = "26.1.2.3".into();
        let plan = build_launch_plan(&cfg, exe_dir, data_dir, Some(content_dir), false);
        assert!(plan.nex.is_none());
        assert_eq!(plan.env_set.get("NX_LAN_PEER").map(String::as_str), Some("26.1.2.3"));
        assert!(!plan.env_set.contains_key("NX_LOCAL_NEX_SERVER"));
        assert!(!plan.env_set.contains_key("NX_MODS_ROOT"));

        // 3. Radmin VPN Host Online Lobby
cfg.mode = PlayMode::RadminHost;
cfg.radmin_host_ip = "26.4.5.6".into();
        let plan = build_launch_plan(&cfg, exe_dir, data_dir, Some(content_dir), true);
        let nex = plan.nex.expect("host mode must spawn local nex");
        assert_eq!(nex.args, vec!["--bind", "0.0.0.0", "--advertise-ip", "26.4.5.6"]);
        assert_eq!(plan.env_set.get("NX_LOCAL_NEX_SERVER").map(String::as_str), Some("26.4.5.6:60000"));

        // 4. Radmin VPN Join Friend's Lobby
cfg.mode = PlayMode::RadminJoin;
cfg.radmin_join_ip = "26.7.8.9".into();
        let plan = build_launch_plan(&cfg, exe_dir, data_dir, Some(content_dir), false);
        assert!(plan.nex.is_none());
        assert_eq!(plan.env_set.get("NX_LOCAL_NEX_SERVER").map(String::as_str), Some("26.7.8.9:60000"));

        // 5. OpenPak Online (Cross-Play)
cfg.mode = PlayMode::OpenPak;
cfg.online_provider = "openpak".into();
        let plan = build_launch_plan(&cfg, exe_dir, data_dir, Some(content_dir), false);
        assert!(plan.nex.is_none());
        assert_eq!(plan.env_set.get("NX_ONLINE_PROVIDER").map(String::as_str), Some("openpak"));
        assert_eq!(plan.env_set.get("NX_OPENPAK").map(String::as_str), Some("1"));
        assert!(!plan.env_set.contains_key("NX_RUSTENDO"));
        assert!(plan.env_clear.iter().any(|k| k == "NX_RUSTENDO"));

        // 6. Optional Rustendo provider via config
cfg.online_provider = "rustendo".into();
        let plan = build_launch_plan(&cfg, exe_dir, data_dir, Some(content_dir), false);
        assert!(plan.nex.is_none());
        assert_eq!(plan.env_set.get("NX_ONLINE_PROVIDER").map(String::as_str), Some("rustendo"));
        assert_eq!(plan.env_set.get("NX_RUSTENDO").map(String::as_str), Some("1"));
        assert!(plan.env_clear.iter().any(|k| k == "NX_OPENPAK"));
    }

    #[test]
    fn options_env_toggles() {
        let mut cfg = Config::default();
        cfg.frame_gen = false;
        cfg.handheld = false;
        cfg.ultrawide = true;
        cfg.fixed_resolution = false;
        cfg.async_replay = false;
        cfg.mouse_gyro = false;
        cfg.switch_pro = false;
        cfg.language = Language::German;
        cfg.nickname = "Agent8".into();
        cfg.fullscreen = true;
        cfg.fps_overlay = false;
        let plan = build_launch_plan(&cfg, Path::new("."), Path::new("recompdata"), None, false);
        assert_eq!(plan.env_set.get("NX_NICKNAME").map(String::as_str), Some("Agent8"));
        assert_eq!(plan.env_set.get("NX_FRAME_GEN").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_HANDHELD").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_SP2_ULTRAWIDE").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_SP2_RES_2580").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_PRESENT_ASPECT").map(String::as_str), Some("43:18"));
        assert_eq!(plan.env_set.get("NX_RESOLUTION").map(String::as_str), Some("2580x1080"));
        assert_eq!(plan.env_set.get("NX_DISABLE_DYNAMIC_RESOLUTION").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_SWITCH_PRO").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_REPLAY_THREAD").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_DEFERRED_SNAPSHOT").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_ASYNC_PRESENT").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_PIPELINED").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_MOUSE_GYRO").map(String::as_str), Some("0"));
        assert_eq!(plan.env_set.get("NX_LANGUAGE").map(String::as_str), Some("de"));
        assert_eq!(plan.env_set.get("NX_FULLSCREEN").map(String::as_str), Some("1"));
        assert_eq!(plan.env_set.get("NX_FPS_OVERLAY").map(String::as_str), Some("0"));
    }
}
