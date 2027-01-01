// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Splatoon 2-styled HiDPI antialiased double-buffered Win32 + GDI+ UI (`920x640` logical).

use std::ffi::c_void;
use std::fs;
use std::path::{Path, PathBuf};
use std::ptr;

use crate::config::{Config, Language, PlayMode, Prompts};
use crate::ffi::*;
use crate::fs_ops::{
    backup_to_slot, resolve_content_dir, restore_from_slot, snapshot_status, start_fresh_save,
    CacheStats, GameDataStatus, RuntimeSnapshot, SaveInfo,
};

const CLIENT_W: i32 = 920;
const CLIENT_H: i32 = 640;
const CLIENT_WF: f32 = CLIENT_W as f32;
const CLIENT_HF: f32 = CLIENT_H as f32;
const EDIT_ID: usize = 4001;
const NICK_EDIT_ID: usize = 4002;

// Logical EDIT box rect (centered inside the GDI+ rounded container at 564,474,312,38)
const EDIT_LOG_X: f32 = 576.0;
const EDIT_LOG_Y: f32 = 482.0;
const EDIT_LOG_W: f32 = 288.0;
const EDIT_LOG_H: f32 = 24.0;

// Logical Player Name EDIT box rect (inside header pill at 260,18,236,40)
const NICK_LOG_X: f32 = 336.0;
const NICK_LOG_Y: f32 = 26.0;
const NICK_LOG_W: f32 = 148.0;
const NICK_LOG_H: f32 = 24.0;

// Splatoon 2 midnight-ink palette
const COL_BG_TOP: u32 = argb(255, 0x0A, 0x0E, 0x19);
const COL_BG_BOT: u32 = argb(255, 0x14, 0x1B, 0x2D);
const COL_SQUID: u32 = argb(255, 0x17, 0x1E, 0x32);
const COL_OUTLINE: u32 = argb(255, 0x06, 0x08, 0x10);
const COL_SHADOW: u32 = argb(165, 0x04, 0x05, 0x0B);
const COL_PANEL: u32 = argb(242, 0x14, 0x1A, 0x2A);
const COL_CARD: u32 = argb(242, 0x1A, 0x21, 0x34);
const COL_CARD_HI: u32 = argb(250, 0x23, 0x2C, 0x45);
const COL_PINK: u32 = argb(255, 0xFF, 0x2A, 0x7A);
const COL_PINK_DARK: u32 = argb(255, 0xB8, 0x12, 0x54);
const COL_CYAN: u32 = argb(255, 0x2A, 0xF5, 0xFF);
const COL_LIME: u32 = argb(255, 0xDA, 0xFF, 0x14);
const COL_LIME_BOT: u32 = argb(255, 0xA6, 0xEE, 0x00);
const COL_LIME_HI: u32 = argb(255, 0xE6, 0xFF, 0x4A);
const COL_LIME_HI_BOT: u32 = argb(255, 0xBC, 0xFF, 0x24);
const COL_BORDER_DIM: u32 = argb(255, 0x2D, 0x37, 0x52);
const COL_WHITE: u32 = argb(255, 0xF6, 0xF8, 0xFF);
const COL_MUTED: u32 = argb(255, 0x9E, 0xAA, 0xC6);
const COL_DARK_TEXT: u32 = argb(255, 0x0B, 0x0F, 0x18);
const COL_INPUT_BG: u32 = argb(255, 0x0E, 0x13, 0x20);
const COL_GREEN: u32 = argb(255, 0x42, 0xE8, 0x8A);
const COL_AMBER: u32 = argb(255, 0xFF, 0xBE, 0x45);
const COL_RED: u32 = argb(255, 0xFF, 0x4F, 0x6D);

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum Tab {
    Play,
    Options,
    Saves,
}

// Hit IDs
const ID_TAB_PLAY: i32 = 10;
const ID_TAB_OPTIONS: i32 = 11;
const ID_TAB_SAVES: i32 = 12;
const ID_NICKNAME: i32 = 13;

const ID_HERO_PLAY: i32 = 100;
const ID_MODE_BASE: i32 = 110; // 110..=114

const ID_OPT_FRAME_GEN: i32 = 200;
const ID_OPT_RESOLUTION: i32 = 201;
const ID_OPT_DYNAMIC_RES: i32 = 208;
const ID_OPT_ASYNC_REPLAY: i32 = 202;
const ID_OPT_MOUSE_GYRO: i32 = 203;
const ID_OPT_SWITCH_PRO: i32 = 209;
const ID_OPT_LANGUAGE: i32 = 204;
const ID_OPT_PROMPTS: i32 = 205;
const ID_OPT_FULLSCREEN: i32 = 206;
const ID_OPT_FPS_OVERLAY: i32 = 207;

const ID_SAVE_BACKUP_BASE: i32 = 300;  // 300..=302
const ID_SAVE_RESTORE_BASE: i32 = 310; // 310..=312
const ID_SAVE_FRESH: i32 = 320;

#[derive(Clone, Copy)]
struct HitItem {
    rect: RectF,
    id: i32,
}

struct GdiRes {
    back_buf: *mut GpBitmap,
    back_w: i32,
    back_h: i32,
    fam_title: *mut GpFontFamily,
    fam_body: *mut GpFontFamily,
    f_tab: *mut GpFont,
    f_hero: *mut GpFont,
    f_heading: *mut GpFont,
    f_body: *mut GpFont,
    f_body_bold: *mut GpFont,
    f_small: *mut GpFont,
    f_small_bold: *mut GpFont,
    f_badge: *mut GpFont,
    edit_font: HFONT,
    edit_bg: HBRUSH,
}

impl GdiRes {
    unsafe fn create(scale: f32) -> Self {
        let back_w = (CLIENT_WF * scale).round().max(1.0) as i32;
        let back_h = (CLIENT_HF * scale).round().max(1.0) as i32;
        let mut back_buf = null_ptr();
        GdipCreateBitmapFromScan0(
            back_w,
            back_h,
            0,
            PIXEL_FORMAT_32BPP_ARGB,
            ptr::null_mut(),
            &mut back_buf,
        );

        let fam_title = pick_family(&["Segoe UI Black", "Arial Black", "Segoe UI"]);
        let fam_body = pick_family(&["Segoe UI", "Arial"]);

        let mk_font = |fam: *mut GpFontFamily, size: f32, style: i32| -> *mut GpFont {
            let mut f = null_ptr();
            GdipCreateFont(fam, size, style, UNIT_PIXEL, &mut f);
            f
        };

        let edit_font = create_edit_font(scale);
        let edit_bg = CreateSolidBrush(rgb_ref(0x0E, 0x13, 0x20));

        Self {
            back_buf,
            back_w,
            back_h,
            fam_title,
            fam_body,
            f_tab: mk_font(fam_body, 13.5, FONT_STYLE_BOLD),
            f_hero: mk_font(fam_title, 28.0, FONT_STYLE_BOLD),
            f_heading: mk_font(fam_body, 16.0, FONT_STYLE_BOLD),
            f_body: mk_font(fam_body, 13.0, FONT_STYLE_REGULAR),
            f_body_bold: mk_font(fam_body, 13.5, FONT_STYLE_BOLD),
            f_small: mk_font(fam_body, 11.8, FONT_STYLE_REGULAR),
            f_small_bold: mk_font(fam_body, 11.5, FONT_STYLE_BOLD),
            f_badge: mk_font(fam_body, 10.5, FONT_STYLE_BOLD),
            edit_font,
            edit_bg,
        }
    }

    unsafe fn rebuild_for_scale(&mut self, scale: f32) {
        let new_w = (CLIENT_WF * scale).round().max(1.0) as i32;
        let new_h = (CLIENT_HF * scale).round().max(1.0) as i32;
        if new_w != self.back_w || new_h != self.back_h {
            if !self.back_buf.is_null() {
                GdipDisposeImage(self.back_buf);
                self.back_buf = null_ptr();
            }
            GdipCreateBitmapFromScan0(
                new_w,
                new_h,
                0,
                PIXEL_FORMAT_32BPP_ARGB,
                ptr::null_mut(),
                &mut self.back_buf,
            );
            self.back_w = new_w;
            self.back_h = new_h;
        }
        if !self.edit_font.is_null() {
            DeleteObject(self.edit_font);
        }
        self.edit_font = create_edit_font(scale);
    }

    unsafe fn destroy(&mut self) {
        for f in [
            self.f_tab,
            self.f_hero,
            self.f_heading,
            self.f_body,
            self.f_body_bold,
            self.f_small,
            self.f_small_bold,
            self.f_badge,
        ] {
            if !f.is_null() {
                GdipDeleteFont(f);
            }
        }
        if !self.fam_title.is_null() {
            GdipDeleteFontFamily(self.fam_title);
        }
        if !self.fam_body.is_null() {
            GdipDeleteFontFamily(self.fam_body);
        }
        if !self.back_buf.is_null() {
            GdipDisposeImage(self.back_buf);
        }
        if !self.edit_font.is_null() {
            DeleteObject(self.edit_font);
        }
        if !self.edit_bg.is_null() {
            DeleteObject(self.edit_bg);
        }
    }
}

unsafe fn create_edit_font(scale: f32) -> HFONT {
    let edit_face = wide_z("Segoe UI");
    let h = (-15.0 * scale).round() as INT;
    CreateFontW(
        h,
        0,
        0,
        0,
        FW_BOLD,
        0,
        0,
        0,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        DEFAULT_QUALITY,
        DEFAULT_PITCH,
        edit_face.as_ptr(),
    )
}

unsafe fn pick_family(names: &[&str]) -> *mut GpFontFamily {
    for &name in names {
        let w = wide_z(name);
        let mut fam = null_ptr();
        if GdipCreateFontFamilyFromName(w.as_ptr(), ptr::null_mut(), &mut fam) == 0 && !fam.is_null() {
            return fam;
        }
    }
    let mut fallback = null_ptr();
    GdipGetGenericFontFamilySansSerif(&mut fallback);
    fallback
}

struct UiState {
    hwnd: HWND,
    edit_hwnd: HWND,
    edit_focused: bool,
    nick_hwnd: HWND,
    nick_focused: bool,
    suppress_edit_sync: bool,
    scale: f32,
    running: bool,
    launch_game: bool,
    tab: Tab,
    focus: i32,
    hover: i32,
    cfg: Config,
    exe_dir: PathBuf,
    data_dir: PathBuf,
    ini_path: PathBuf,
    snap: RuntimeSnapshot,
    status_msg: String,
    hits: Vec<HitItem>,
    res: GdiRes,
    preview_mode: bool,
}

impl UiState {
    fn tab_items(&self) -> Vec<i32> {
        match self.tab {
            Tab::Play => {
                let mut items = vec![
                    ID_TAB_PLAY,
                    ID_TAB_OPTIONS,
                    ID_TAB_SAVES,
                    ID_HERO_PLAY,
                ];
                for (i, &mode) in PlayMode::ALL.iter().enumerate() {
                    if mode.is_enabled() {
                        items.push(ID_MODE_BASE + i as i32);
                    }
                }
                items
            }
            Tab::Options => vec![
                ID_TAB_PLAY,
                ID_TAB_OPTIONS,
                ID_TAB_SAVES,
                ID_OPT_FRAME_GEN,
                ID_OPT_RESOLUTION,
                ID_OPT_DYNAMIC_RES,
                ID_OPT_ASYNC_REPLAY,
                ID_OPT_MOUSE_GYRO,
                ID_OPT_SWITCH_PRO,
                ID_OPT_LANGUAGE,
                ID_OPT_PROMPTS,
                ID_OPT_FULLSCREEN,
                ID_OPT_FPS_OVERLAY,
            ],
            Tab::Saves => vec![
                ID_TAB_PLAY,
                ID_TAB_OPTIONS,
                ID_TAB_SAVES,
                ID_SAVE_BACKUP_BASE,
                ID_SAVE_RESTORE_BASE,
                ID_SAVE_BACKUP_BASE + 1,
                ID_SAVE_RESTORE_BASE + 1,
                ID_SAVE_BACKUP_BASE + 2,
                ID_SAVE_RESTORE_BASE + 2,
                ID_SAVE_FRESH,
            ],
        }
    }

    fn move_focus(&mut self, delta: i32) {
        let items = self.tab_items();
        if items.is_empty() {
            return;
        }
        let pos = items.iter().position(|&id| id == self.focus).unwrap_or(0) as i32;
        let len = items.len() as i32;
        let next = ((pos + delta) % len + len) % len;
        self.focus = items[next as usize];
        self.request_redraw();
    }

    fn switch_tab(&mut self, tab: Tab) {
        if self.tab == tab {
            return;
        }
        self.tab = tab;
        self.focus = match tab {
            Tab::Play => ID_HERO_PLAY,
            Tab::Options => ID_OPT_FRAME_GEN,
            Tab::Saves => ID_SAVE_BACKUP_BASE,
        };
        if tab == Tab::Saves || tab == Tab::Play {
            self.snap = snapshot_status(&self.exe_dir, &self.data_dir);
        }
        self.sync_edit_box();
        self.request_redraw();
    }

    fn sync_edit_box(&mut self) {
        unsafe {
            if !self.nick_hwnd.is_null() {
                SendMessageW(self.nick_hwnd, WM_SETFONT, self.res.edit_font as WPARAM, 1);
                let cur = get_window_text_utf8(self.nick_hwnd);
                if cur != self.cfg.nickname {
                    self.suppress_edit_sync = true;
                    set_window_text_utf8(self.nick_hwnd, &self.cfg.nickname);
                    self.suppress_edit_sync = false;
                }
                let nx = (NICK_LOG_X * self.scale).round() as INT;
                let ny = (NICK_LOG_Y * self.scale).round() as INT;
                let nw = (NICK_LOG_W * self.scale).round() as INT;
                let nh = (NICK_LOG_H * self.scale).round() as INT;
                SetWindowPos(
                    self.nick_hwnd,
                    ptr::null_mut(),
                    nx,
                    ny,
                    nw,
                    nh,
                    SWP_NOZORDER | SWP_NOACTIVATE,
                );
                ShowWindow(self.nick_hwnd, SW_SHOW);
            }
            if !self.edit_hwnd.is_null() {
                SendMessageW(self.edit_hwnd, WM_SETFONT, self.res.edit_font as WPARAM, 1);
                if self.tab == Tab::Play && self.cfg.mode.needs_ip_input() {
                    let ip = self.cfg.active_ip().to_string();
                    self.suppress_edit_sync = true;
                    set_window_text_utf8(self.edit_hwnd, &ip);
                    self.suppress_edit_sync = false;
                    let ex = (EDIT_LOG_X * self.scale).round() as INT;
                    let ey = (EDIT_LOG_Y * self.scale).round() as INT;
                    let ew = (EDIT_LOG_W * self.scale).round() as INT;
                    let eh = (EDIT_LOG_H * self.scale).round() as INT;
                    SetWindowPos(
                        self.edit_hwnd,
                        ptr::null_mut(),
                        ex,
                        ey,
                        ew,
                        eh,
                        SWP_NOZORDER | SWP_NOACTIVATE,
                    );
                    ShowWindow(self.edit_hwnd, SW_SHOW);
                } else {
                    if GetFocus() == self.edit_hwnd {
                        SetFocus(self.hwnd);
                    }
                    self.edit_focused = false;
                    ShowWindow(self.edit_hwnd, SW_HIDE);
                }
            }
        }
    }

    fn save_config(&mut self) {
        let _ = self.cfg.save_to(&self.ini_path);
    }

    fn activate(&mut self, id: i32, dir: i32) {
        match id {
            ID_TAB_PLAY => self.switch_tab(Tab::Play),
            ID_TAB_OPTIONS => self.switch_tab(Tab::Options),
            ID_TAB_SAVES => self.switch_tab(Tab::Saves),
            ID_NICKNAME => {
                if !self.nick_hwnd.is_null() {
                    unsafe {
                        SetFocus(self.nick_hwnd);
                    }
                }
            }
            ID_HERO_PLAY => {
                if resolve_content_dir(&self.exe_dir, &self.data_dir).is_none() {
                    let msg = format!(
                        "Splatoon 2 game files were not found.\n\nBefore pressing Play, run Set Up in RecompLauncher using your Splatoon 2 (USA v5.5.2) NSP/XCI/NUP + prod.keys, or place your extracted files in:\n{}\\game\\content-...\\extract\\romfs",
                        self.data_dir.display()
                    );
                    unsafe {
                        message_box(
                            self.hwnd,
                            "Splatoon 2 — Game Files Missing",
                            &msg,
                            MB_OK | MB_ICONWARNING,
                        );
                    }
                    self.status_msg = "Game files not found — run Set Up in RecompLauncher.".to_string();
                    self.snap = snapshot_status(&self.exe_dir, &self.data_dir);
                    self.request_redraw();
                    return;
                }
                self.save_config();
                self.launch_game = true;
                self.running = false;
                unsafe {
                    ShowWindow(self.hwnd, SW_HIDE);
                    DestroyWindow(self.hwnd);
                }
            }
            ID_MODE_BASE..=114 => {
                let idx = (id - ID_MODE_BASE) as usize;
                if let Some(&mode) = PlayMode::ALL.get(idx) {
                    if !mode.is_enabled() {
                        return;
                    }
                    self.cfg.mode = mode;
                    self.save_config();
                    self.sync_edit_box();
                    self.status_msg = format!("Mode set to {}", mode.title());
                    self.request_redraw();
                }
            }
            ID_OPT_FRAME_GEN => {
                self.cfg.frame_gen = !self.cfg.frame_gen;
                self.save_config();
                self.status_msg = format!(
                    "AMD FSR 3.1 Frame Gen (2x): {}",
                    if self.cfg.frame_gen { "ON" } else { "OFF" }
                );
                self.request_redraw();
            }
            ID_OPT_RESOLUTION => {
                let cur: i32 = if self.cfg.ultrawide {
                    2
                } else if self.cfg.handheld {
                    1
                } else {
                    0
                };
                let next = ((cur + dir) % 3 + 3) % 3;
                self.cfg.handheld = next == 1;
                self.cfg.ultrawide = next == 2;
                self.save_config();
                self.status_msg = format!(
                    "Resolution: {}",
                    match next {
                        1 => "Handheld 720p (16:9)",
                        2 => "Ultrawide 2580x1080 (21:9)",
                        _ => "Docked 1080p (16:9)",
                    }
                );
                self.request_redraw();
            }
            ID_OPT_DYNAMIC_RES => {
                self.cfg.fixed_resolution = !self.cfg.fixed_resolution;
                self.save_config();
                self.status_msg = format!(
                    "Dynamic Resolution: {}",
                    if self.cfg.fixed_resolution { "OFF (Fixed)" } else { "ON (Variable)" }
                );
                self.request_redraw();
            }
            ID_OPT_SWITCH_PRO => {
                self.cfg.switch_pro = !self.cfg.switch_pro;
                self.save_config();
                self.status_msg = format!(
                    "Switch Pro Controller: {}",
                    if self.cfg.switch_pro { "ON" } else { "OFF" }
                );
                self.request_redraw();
            }
            ID_OPT_ASYNC_REPLAY => {
                self.cfg.async_replay = !self.cfg.async_replay;
                self.save_config();
                self.status_msg = format!(
                    "Async Replay + Present: {}",
                    if self.cfg.async_replay { "ON" } else { "OFF" }
                );
                self.request_redraw();
            }
            ID_OPT_MOUSE_GYRO => {
                self.cfg.mouse_gyro = !self.cfg.mouse_gyro;
                self.save_config();
                self.status_msg = format!(
                    "Mouse Gyro (Z-Up): {}",
                    if self.cfg.mouse_gyro { "ON" } else { "OFF" }
                );
                self.request_redraw();
            }
            ID_OPT_LANGUAGE => {
                let cur = Language::ALL.iter().position(|&l| l == self.cfg.language).unwrap_or(1) as i32;
                let len = Language::ALL.len() as i32;
                let next = ((cur + dir) % len + len) % len;
                self.cfg.language = Language::ALL[next as usize];
                self.save_config();
                self.status_msg = format!("Language: {}", self.cfg.language.label());
                self.request_redraw();
            }
            ID_OPT_PROMPTS => {
                let cur = Prompts::ALL.iter().position(|&p| p == self.cfg.prompts).unwrap_or(0) as i32;
                let len = Prompts::ALL.len() as i32;
                let next = ((cur + dir) % len + len) % len;
                self.cfg.prompts = Prompts::ALL[next as usize];
                self.save_config();
                self.status_msg = format!("Button Prompts: {}", self.cfg.prompts.label());
                self.request_redraw();
            }
            ID_OPT_FULLSCREEN => {
                self.cfg.fullscreen = !self.cfg.fullscreen;
                self.save_config();
                self.status_msg = format!(
                    "Fullscreen: {}",
                    if self.cfg.fullscreen { "ON" } else { "OFF" }
                );
                self.request_redraw();
            }
            ID_OPT_FPS_OVERLAY => {
                self.cfg.fps_overlay = !self.cfg.fps_overlay;
                self.save_config();
                self.status_msg = format!(
                    "FPS Overlay: {}",
                    if self.cfg.fps_overlay { "ON" } else { "OFF" }
                );
                self.request_redraw();
            }
            ID_SAVE_BACKUP_BASE..=302 => {
                let idx = (id - ID_SAVE_BACKUP_BASE) as usize;
                self.status_msg = match backup_to_slot(&self.data_dir, idx) {
                    Ok(m) => m,
                    Err(e) => e,
                };
                self.snap = snapshot_status(&self.exe_dir, &self.data_dir);
                self.request_redraw();
            }
            ID_SAVE_RESTORE_BASE..=312 => {
                let idx = (id - ID_SAVE_RESTORE_BASE) as usize;
                self.status_msg = match restore_from_slot(&self.data_dir, idx) {
                    Ok(m) => m,
                    Err(e) => e,
                };
                self.snap = snapshot_status(&self.exe_dir, &self.data_dir);
                self.request_redraw();
            }
            ID_SAVE_FRESH => {
                let confirmed = unsafe {
                    message_box(
                        self.hwnd,
                        "Splatoon 2 — Fresh New Save",
                        "Start a fresh save?\n\nYour current save.dat will be safely backed up first.",
                        MB_YESNO | MB_ICONWARNING,
                    ) == IDYES
                };
                if confirmed {
                    self.status_msg = match start_fresh_save(&self.data_dir) {
                        Ok(m) => m,
                        Err(e) => e,
                    };
                    self.snap = snapshot_status(&self.exe_dir, &self.data_dir);
                } else {
                    self.status_msg = "Fresh save cancelled.".to_string();
                }
                self.request_redraw();
            }
            _ => {}
        }
    }

    fn request_redraw(&self) {
        if !self.hwnd.is_null() {
            unsafe {
                InvalidateRect(self.hwnd, ptr::null(), 0);
            }
        }
    }

    fn hit_test(&self, phys_x: i32, phys_y: i32) -> i32 {
        let fx = phys_x as f32 / self.scale;
        let fy = phys_y as f32 / self.scale;
        for item in self.hits.iter().rev() {
            if item.rect.contains(fx, fy) {
                return item.id;
            }
        }
        -1
    }
}

fn mode_short_label(m: PlayMode) -> &'static str {
    match m {
        PlayMode::OfflineBots => "Offline",
        PlayMode::RadminLan => "Radmin LAN",
        PlayMode::RadminHost => "Radmin Host",
        PlayMode::RadminJoin => "Radmin Join",
        PlayMode::OpenPak => "OpenPak Online",
    }
}

fn mode_badge(m: PlayMode) -> (&'static str, u32) {
    match m {
        PlayMode::OfflineBots => ("OFFLINE", COL_LIME),
        PlayMode::RadminLan => ("LAN", COL_CYAN),
        PlayMode::RadminHost => ("HOST", COL_PINK),
        PlayMode::RadminJoin => ("JOIN", COL_CYAN),
        PlayMode::OpenPak => ("ONLINE", COL_GREEN),
    }
}

// ---- GDI+ drawing helpers ----

unsafe fn add_round_rect(path: *mut GpPath, r: RectF, radius: f32) {
    let max_r = (r.w.min(r.h)) * 0.5;
    let rad = radius.min(max_r);
    if rad <= 0.5 {
        GdipAddPathRectangle(path, r.x, r.y, r.w, r.h);
        return;
    }
    let d = rad * 2.0;
    GdipAddPathArc(path, r.x, r.y, d, d, 180.0, 90.0);
    GdipAddPathArc(path, r.x + r.w - d, r.y, d, d, 270.0, 90.0);
    GdipAddPathArc(path, r.x + r.w - d, r.y + r.h - d, d, d, 0.0, 90.0);
    GdipAddPathArc(path, r.x, r.y + r.h - d, d, d, 90.0, 90.0);
    GdipClosePathFigure(path);
}

unsafe fn draw_pill(
    g: *mut GpGraphics,
    r: RectF,
    radius: f32,
    fill: u32,
    border: u32,
    border_w: f32,
    shadow: bool,
) {
    if shadow {
        let mut sp = null_ptr();
        GdipCreatePath(FILL_MODE_ALTERNATE, &mut sp);
        add_round_rect(sp, RectF::new(r.x, r.y + 4.0, r.w, r.h), radius);
        let mut sb = null_ptr();
        GdipCreateSolidFill(COL_SHADOW, &mut sb);
        GdipFillPath(g, sb, sp);
        GdipDeleteBrush(sb);
        GdipDeletePath(sp);
    }

    let mut path = null_ptr();
    GdipCreatePath(FILL_MODE_ALTERNATE, &mut path);
    add_round_rect(path, r, radius);

    let mut fb = null_ptr();
    GdipCreateSolidFill(fill, &mut fb);
    GdipFillPath(g, fb, path);
    GdipDeleteBrush(fb);

    if border_w > 0.0 {
        let mut pen = null_ptr();
        GdipCreatePen1(border, border_w, UNIT_PIXEL, &mut pen);
        GdipSetPenLineJoin(pen, LINE_JOIN_ROUND);
        GdipDrawPath(g, pen, path);
        GdipDeletePen(pen);
    }

    GdipDeletePath(path);
}

unsafe fn draw_pill_gradient(
    g: *mut GpGraphics,
    r: RectF,
    radius: f32,
    c1: u32,
    c2: u32,
    grad_mode: i32,
    border: u32,
    border_w: f32,
    shadow_offset: f32,
) {
    if shadow_offset > 0.0 {
        let mut sp = null_ptr();
        GdipCreatePath(FILL_MODE_ALTERNATE, &mut sp);
        add_round_rect(sp, RectF::new(r.x, r.y + shadow_offset, r.w, r.h), radius);
        let mut sb = null_ptr();
        GdipCreateSolidFill(COL_SHADOW, &mut sb);
        GdipFillPath(g, sb, sp);
        GdipDeleteBrush(sb);
        GdipDeletePath(sp);
    }

    let mut path = null_ptr();
    GdipCreatePath(FILL_MODE_ALTERNATE, &mut path);
    add_round_rect(path, r, radius);

    let mut gb = null_ptr();
    GdipCreateLineBrushFromRect(&r, c1, c2, grad_mode, WRAP_MODE_TILE_FLIP_XY, &mut gb);
    GdipFillPath(g, gb, path);
    GdipDeleteBrush(gb);

    if border_w > 0.0 {
        let mut pen = null_ptr();
        GdipCreatePen1(border, border_w, UNIT_PIXEL, &mut pen);
        GdipSetPenLineJoin(pen, LINE_JOIN_ROUND);
        GdipDrawPath(g, pen, path);
        GdipDeletePen(pen);
    }

    GdipDeletePath(path);
}

unsafe fn draw_text(
    g: *mut GpGraphics,
    text: &str,
    font: *mut GpFont,
    r: RectF,
    color: u32,
    halign: i32,
    valign: i32,
) {
    let w = wide_no_z(text);
    let mut fmt = null_ptr();
    GdipCreateStringFormat(0, 0, &mut fmt);
    GdipSetStringFormatAlign(fmt, halign);
    GdipSetStringFormatLineAlign(fmt, valign);
    GdipSetStringFormatFlags(fmt, STRING_FORMAT_FLAGS_NO_WRAP);
    GdipSetStringFormatTrimming(fmt, STRING_TRIMMING_ELLIPSIS_CHAR);

    let mut br = null_ptr();
    GdipCreateSolidFill(color, &mut br);
    GdipDrawString(g, w.as_ptr(), w.len() as INT, font, &r, fmt, br);
    GdipDeleteBrush(br);
    GdipDeleteStringFormat(fmt);
}

unsafe fn draw_text_wrapped(
    g: *mut GpGraphics,
    text: &str,
    font: *mut GpFont,
    r: RectF,
    color: u32,
    halign: i32,
    valign: i32,
) {
    let w = wide_no_z(text);
    let mut fmt = null_ptr();
    GdipCreateStringFormat(0, 0, &mut fmt);
    GdipSetStringFormatAlign(fmt, halign);
    GdipSetStringFormatLineAlign(fmt, valign);
    GdipSetStringFormatTrimming(fmt, STRING_TRIMMING_ELLIPSIS_WORD);

    let mut br = null_ptr();
    GdipCreateSolidFill(color, &mut br);
    GdipDrawString(g, w.as_ptr(), w.len() as INT, font, &r, fmt, br);
    GdipDeleteBrush(br);
    GdipDeleteStringFormat(fmt);
}

unsafe fn draw_outlined_text(
    g: *mut GpGraphics,
    text: &str,
    fam: *mut GpFontFamily,
    em_size: f32,
    r: RectF,
    fill: u32,
    outline: u32,
    outline_w: f32,
    halign: i32,
    valign: i32,
) {
    let w = wide_no_z(text);
    let mut fmt = null_ptr();
    GdipCreateStringFormat(0, 0, &mut fmt);
    GdipSetStringFormatAlign(fmt, halign);
    GdipSetStringFormatLineAlign(fmt, valign);
    GdipSetStringFormatFlags(fmt, STRING_FORMAT_FLAGS_NO_WRAP);

    let mut path = null_ptr();
    GdipCreatePath(FILL_MODE_ALTERNATE, &mut path);
    GdipAddPathString(
        path,
        w.as_ptr(),
        w.len() as INT,
        fam,
        FONT_STYLE_BOLD,
        em_size,
        &r,
        fmt,
    );

    if outline_w > 0.0 {
        let mut pen = null_ptr();
        GdipCreatePen1(outline, outline_w, UNIT_PIXEL, &mut pen);
        GdipSetPenLineJoin(pen, LINE_JOIN_ROUND);
        GdipDrawPath(g, pen, path);
        GdipDeletePen(pen);
    }

    let mut br = null_ptr();
    GdipCreateSolidFill(fill, &mut br);
    GdipFillPath(g, br, path);
    GdipDeleteBrush(br);
    GdipDeletePath(path);
    GdipDeleteStringFormat(fmt);
}

unsafe fn draw_squid(g: *mut GpGraphics, cx: f32, cy: f32, scale: f32, angle: f32, col: u32) {
    let mut st = 0u32;
    GdipSaveGraphics(g, &mut st);
    GdipTranslateWorldTransform(g, cx, cy, 0);
    GdipRotateWorldTransform(g, angle, 0);
    GdipScaleWorldTransform(g, scale, scale, 0);

    let mut br = null_ptr();
    GdipCreateSolidFill(col, &mut br);

    let head = [
        PointF { x: 0.0, y: -26.0 },
        PointF { x: 19.0, y: 1.0 },
        PointF { x: 11.0, y: 5.0 },
        PointF { x: 9.0, y: 11.0 },
        PointF { x: -9.0, y: 11.0 },
        PointF { x: -11.0, y: 5.0 },
        PointF { x: -19.0, y: 1.0 },
    ];
    GdipFillClosedCurve2(g, br, head.as_ptr(), head.len() as INT, 0.25, FILL_MODE_ALTERNATE);

    let tentacles: [[PointF; 4]; 4] = [
        [
            PointF { x: -10.0, y: 9.0 },
            PointF { x: -6.5, y: 9.0 },
            PointF { x: -11.0, y: 25.0 },
            PointF { x: -14.5, y: 22.0 },
        ],
        [
            PointF { x: 10.0, y: 9.0 },
            PointF { x: 6.5, y: 9.0 },
            PointF { x: 11.0, y: 25.0 },
            PointF { x: 14.5, y: 22.0 },
        ],
        [
            PointF { x: -4.0, y: 10.0 },
            PointF { x: -1.0, y: 10.0 },
            PointF { x: -2.5, y: 23.0 },
            PointF { x: -5.5, y: 21.5 },
        ],
        [
            PointF { x: 4.0, y: 10.0 },
            PointF { x: 1.0, y: 10.0 },
            PointF { x: 2.5, y: 23.0 },
            PointF { x: 5.5, y: 21.5 },
        ],
    ];
    for t in &tentacles {
        GdipFillPolygon(g, br, t.as_ptr(), 4, FILL_MODE_ALTERNATE);
    }

    GdipDeleteBrush(br);
    GdipRestoreGraphics(g, st);
}

/// Organic multi-lobe ink splatter using overlapping closed curve, lobes, and droplets.
unsafe fn draw_ink_splatter(
    g: *mut GpGraphics,
    cx: f32,
    cy: f32,
    radius: f32,
    angle: f32,
    col: u32,
) {
    let mut st = 0u32;
    GdipSaveGraphics(g, &mut st);
    GdipTranslateWorldTransform(g, cx, cy, 0);
    GdipRotateWorldTransform(g, angle, 0);

    let mut br = null_ptr();
    GdipCreateSolidFill(col, &mut br);

    let r = radius;
    let body = [
        PointF { x: 0.0, y: -r * 0.92 },
        PointF { x: r * 0.42, y: -r * 0.62 },
        PointF { x: r * 0.95, y: -r * 0.45 },
        PointF { x: r * 0.68, y: r * 0.05 },
        PointF { x: r * 0.98, y: r * 0.50 },
        PointF { x: r * 0.40, y: r * 0.72 },
        PointF { x: r * 0.05, y: r * 1.02 },
        PointF { x: -r * 0.46, y: r * 0.68 },
        PointF { x: -r * 0.92, y: r * 0.42 },
        PointF { x: -r * 0.66, y: -r * 0.08 },
        PointF { x: -r * 0.96, y: -r * 0.52 },
        PointF { x: -r * 0.40, y: -r * 0.68 },
    ];
    GdipFillClosedCurve2(g, br, body.as_ptr(), body.len() as INT, 0.55, FILL_MODE_ALTERNATE);

    // Outer organic droplets
    let drops: [(f32, f32, f32); 6] = [
        (-r * 1.25, -r * 0.72, r * 0.22),
        (r * 1.18, -r * 0.68, r * 0.26),
        (r * 1.32, r * 0.22, r * 0.16),
        (-r * 1.18, r * 0.66, r * 0.20),
        (r * 0.48, r * 1.22, r * 0.18),
        (-r * 0.18, -r * 1.22, r * 0.15),
    ];
    for (dx, dy, dr) in drops {
        GdipFillEllipse(g, br, dx - dr, dy - dr, dr * 2.0, dr * 2.0);
    }

    GdipDeleteBrush(br);
    GdipRestoreGraphics(g, st);
}

/// Procedural `64x64` Splatoon squid badge icon for window titlebar and taskbar.
unsafe fn create_squid_icon() -> HICON {
    let size = 64i32;
    let mut bmp = null_ptr();
    if GdipCreateBitmapFromScan0(
        size,
        size,
        0,
        PIXEL_FORMAT_32BPP_ARGB,
        ptr::null_mut(),
        &mut bmp,
    ) != 0
        || bmp.is_null()
    {
        return ptr::null_mut();
    }

    let mut g = null_ptr();
    if GdipGetImageGraphicsContext(bmp, &mut g) == 0 && !g.is_null() {
        GdipSetSmoothingMode(g, SMOOTHING_MODE_ANTIALIAS);
        GdipGraphicsClear(g, 0);

        // Dark-ink rounded badge
        draw_pill(
            g,
            RectF::new(2.0, 2.0, 60.0, 60.0),
            16.0,
            argb(255, 0x0D, 0x11, 0x1C),
            COL_PINK,
            2.5,
            false,
        );

        // Neon pink & lime splatter ring
        draw_ink_splatter(g, 32.0, 34.0, 17.5, -14.0, argb(235, 0xFF, 0x2A, 0x7A));
        draw_ink_splatter(g, 34.0, 30.0, 12.5, 22.0, argb(200, 0xDA, 0xFF, 0x14));

        // Crisp white squid silhouette with subtle dark outline feel
        draw_squid(g, 32.0, 33.0, 0.92, -8.0, COL_WHITE);

        // Two bold dark ink eyes
        let mut eye_br = null_ptr();
        GdipCreateSolidFill(COL_DARK_TEXT, &mut eye_br);
        GdipFillEllipse(g, eye_br, 24.5, 31.0, 5.5, 7.0);
        GdipFillEllipse(g, eye_br, 33.0, 29.8, 5.5, 7.0);
        GdipDeleteBrush(eye_br);

        GdipDeleteGraphics(g);
    }

    let mut hicon = ptr::null_mut();
    GdipCreateHICONFromBitmap(bmp, &mut hicon);
    GdipDisposeImage(bmp);
    hicon
}

unsafe fn draw_background(g: *mut GpGraphics) {
    // Deep midnight-ink vertical linear gradient (#0A0E19 -> #141B2D)
    let full = RectF::new(0.0, 0.0, CLIENT_WF, CLIENT_HF);
    let mut bg_br = null_ptr();
    GdipCreateLineBrushFromRect(
        &full,
        COL_BG_TOP,
        COL_BG_BOT,
        LINEAR_GRADIENT_MODE_VERTICAL,
        WRAP_MODE_TILE_FLIP_XY,
        &mut bg_br,
    );
    GdipFillRectangle(g, bg_br, 0.0, 0.0, CLIENT_WF, CLIENT_HF);
    GdipDeleteBrush(bg_br);

    // Subtle diagonal graphic stripe bands (very low alpha ~8-12)
    let mut st = 0u32;
    GdipSaveGraphics(g, &mut st);
    GdipRotateWorldTransform(g, -22.0, 0);
    let mut stripe_br = null_ptr();
    GdipCreateSolidFill(argb(10, 0xFF, 0xFF, 0xFF), &mut stripe_br);
    let mut sx = -320.0;
    while sx < 1260.0 {
        GdipFillRectangle(g, stripe_br, sx, -120.0, 32.0, 1100.0);
        sx += 96.0;
    }
    GdipDeleteBrush(stripe_br);
    GdipRestoreGraphics(g, st);

    // Organic multi-lobe ink splatters (tasteful alpha so foreground text stays super legible)
    draw_ink_splatter(g, 875.0, 22.0, 96.0, 18.0, argb(48, 0xFF, 0x2A, 0x7A));
    draw_ink_splatter(g, 36.0, 560.0, 108.0, -24.0, argb(38, 0x2A, 0xF5, 0xFF));
    draw_ink_splatter(g, 140.0, 28.0, 36.0, 35.0, argb(26, 0xD4, 0xFF, 0x00));
    draw_ink_splatter(g, 820.0, 540.0, 48.0, -12.0, argb(26, 0xFF, 0x2A, 0x7A));

    // Subtle tilted squid silhouettes
    draw_squid(g, 92.0, 165.0, 2.0, -18.0, COL_SQUID);
    draw_squid(g, 826.0, 142.0, 1.85, 22.0, COL_SQUID);
    draw_squid(g, 770.0, 465.0, 2.35, -14.0, COL_SQUID);
    draw_squid(g, 145.0, 482.0, 1.65, 16.0, COL_SQUID);

    // Smooth double-layer curved ink wave along the bottom (y ~ 588..640)
    let mut wave1 = null_ptr();
    GdipCreateSolidFill(argb(65, 0xB8, 0x12, 0x54), &mut wave1);
    let pts1 = [
        PointF { x: -20.0, y: 594.0 },
        PointF { x: 160.0, y: 582.0 },
        PointF { x: 350.0, y: 598.0 },
        PointF { x: 560.0, y: 580.0 },
        PointF { x: 760.0, y: 596.0 },
        PointF { x: 940.0, y: 586.0 },
        PointF { x: 940.0, y: 650.0 },
        PointF { x: -20.0, y: 650.0 },
    ];
    GdipFillClosedCurve2(g, wave1, pts1.as_ptr(), pts1.len() as INT, 0.4, FILL_MODE_ALTERNATE);
    GdipDeleteBrush(wave1);

    let mut wave2 = null_ptr();
    GdipCreateSolidFill(argb(120, 0xFF, 0x2A, 0x7A), &mut wave2);
    let pts2 = [
        PointF { x: -20.0, y: 608.0 },
        PointF { x: 190.0, y: 598.0 },
        PointF { x: 420.0, y: 612.0 },
        PointF { x: 640.0, y: 596.0 },
        PointF { x: 940.0, y: 606.0 },
        PointF { x: 940.0, y: 650.0 },
        PointF { x: -20.0, y: 650.0 },
    ];
    GdipFillClosedCurve2(g, wave2, pts2.as_ptr(), pts2.len() as INT, 0.4, FILL_MODE_ALTERNATE);
    GdipDeleteBrush(wave2);

    let _ = COL_PINK_DARK;
}

unsafe fn draw_header(g: *mut GpGraphics, s: &mut UiState) {
    // Outlined "SPLATOON" in bold white
    draw_outlined_text(
        g,
        "SPLATOON",
        s.res.fam_title,
        28.0,
        RectF::new(26.0, 9.0, 210.0, 40.0),
        COL_WHITE,
        COL_OUTLINE,
        5.0,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );

    // Small pink ink splat behind tilted neon lime "2" (well-spaced from "SPLATOON")
    draw_ink_splatter(g, 214.0, 29.0, 17.0, -16.0, COL_PINK);
    let mut st = 0u32;
    GdipSaveGraphics(g, &mut st);
    GdipTranslateWorldTransform(g, 214.0, 29.0, 0);
    GdipRotateWorldTransform(g, 9.0, 0);
    draw_outlined_text(
        g,
        "2",
        s.res.fam_title,
        32.0,
        RectF::new(-20.0, -22.0, 40.0, 44.0),
        COL_LIME,
        COL_OUTLINE,
        5.0,
        STRING_ALIGN_CENTER,
        STRING_ALIGN_CENTER,
    );
    GdipRestoreGraphics(g, st);

    // Version pill badge underneath
    let badge_rc = RectF::new(28.0, 50.0, 152.0, 19.0);
    draw_pill(
        g,
        badge_rc,
        9.5,
        argb(200, 0x12, 0x1A, 0x2E),
        argb(140, 0x2A, 0xF5, 0xFF),
        1.2,
        false,
    );
    draw_text(
        g,
        "v1.0.7  •  PC RECOMP",
        s.res.f_badge,
        badge_rc,
        COL_CYAN,
        STRING_ALIGN_CENTER,
        STRING_ALIGN_CENTER,
    );

    // Player Name pill in header (x=260..496, y=18..58)
    let nick_rc = RectF::new(260.0, 18.0, 236.0, 40.0);
    let nick_hi = s.nick_focused || s.hover == ID_NICKNAME;
    if s.nick_focused {
        draw_pill(
            g,
            RectF::new(nick_rc.x - 2.0, nick_rc.y - 2.0, nick_rc.w + 4.0, nick_rc.h + 4.0),
            22.0,
            argb(50, 0x2A, 0xF5, 0xFF),
            0,
            0.0,
            false,
        );
    }
    draw_pill(
        g,
        nick_rc,
        20.0,
        COL_INPUT_BG,
        if nick_hi { COL_CYAN } else { COL_BORDER_DIM },
        if nick_hi { 2.2 } else { 1.6 },
        true,
    );
    draw_text(
        g,
        "NAME",
        s.res.f_badge,
        RectF::new(nick_rc.x + 12.0, nick_rc.y, 48.0, nick_rc.h),
        COL_CYAN,
        STRING_ALIGN_CENTER,
        STRING_ALIGN_CENTER,
    );
    let mut div_pen = null_ptr();
    GdipCreatePen1(argb(130, 0x2D, 0x37, 0x52), 1.2, UNIT_PIXEL, &mut div_pen);
    GdipDrawLine(g, div_pen, nick_rc.x + 66.0, nick_rc.y + 9.0, nick_rc.x + 66.0, nick_rc.y + 31.0);
    GdipDeletePen(div_pen);
    if s.preview_mode {
        let preview_txt = if s.cfg.nickname.is_empty() {
            "Auto"
        } else {
            s.cfg.nickname.as_str()
        };
        draw_text(
            g,
            preview_txt,
            s.res.f_body_bold,
            RectF::new(NICK_LOG_X, NICK_LOG_Y, NICK_LOG_W, NICK_LOG_H),
            if s.cfg.nickname.is_empty() { COL_MUTED } else { COL_WHITE },
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );
    }
    s.hits.push(HitItem { rect: nick_rc, id: ID_NICKNAME });

    // Three pill tabs on right
    let tabs = [
        (ID_TAB_PLAY, Tab::Play, "PLAY", 514.0),
        (ID_TAB_OPTIONS, Tab::Options, "OPTIONS", 644.0),
        (ID_TAB_SAVES, Tab::Saves, "SAVES", 774.0),
    ];

    for (id, tab, label, x) in tabs {
        let rc = RectF::new(x, 18.0, 118.0, 40.0);
        let active = s.tab == tab;
        let focused = s.focus == id || s.hover == id;

        if focused && !active {
            // Subtle cyan hover glow ring
            draw_pill(
                g,
                RectF::new(rc.x - 2.0, rc.y - 2.0, rc.w + 4.0, rc.h + 4.0),
                22.0,
                argb(55, 0x2A, 0xF5, 0xFF),
                0,
                0.0,
                false,
            );
        }

        let fill = if active {
            COL_PINK
        } else if focused {
            COL_CARD_HI
        } else {
            COL_CARD
        };
        let border = if active {
            COL_OUTLINE
        } else if focused {
            COL_CYAN
        } else {
            COL_BORDER_DIM
        };
        draw_pill(g, rc, 20.0, fill, border, 2.5, true);

        // Crisp active dot indicator on left of active tab label
        let text_rc = if active {
            let mut br = null_ptr();
            GdipCreateSolidFill(COL_LIME, &mut br);
            GdipFillEllipse(g, br, rc.x + 15.0, rc.y + 16.0, 8.0, 8.0);
            GdipDeleteBrush(br);
            RectF::new(rc.x + 12.0, rc.y, rc.w - 12.0, rc.h)
        } else {
            rc
        };

        draw_text(
            g,
            label,
            s.res.f_tab,
            text_rc,
            COL_WHITE,
            STRING_ALIGN_CENTER,
            STRING_ALIGN_CENTER,
        );
        s.hits.push(HitItem { rect: rc, id });
    }

    // Subtle divider line
    let mut pen = null_ptr();
    GdipCreatePen1(argb(120, 0x2D, 0x37, 0x52), 1.5, UNIT_PIXEL, &mut pen);
    GdipDrawLine(g, pen, 28.0, 76.0, 892.0, 76.0);
    GdipDeletePen(pen);
}

unsafe fn draw_status_card(
    g: *mut GpGraphics,
    s: &UiState,
    rc: RectF,
    accent: u32,
    title: &str,
    value: &str,
    detail: &str,
) {
    draw_pill(g, rc, 15.0, COL_PANEL, COL_BORDER_DIM, 1.5, true);

    // Accent bar on left
    draw_pill(
        g,
        RectF::new(rc.x + 12.0, rc.y + 14.0, 4.5, rc.h - 28.0),
        2.5,
        accent,
        0,
        0.0,
        false,
    );

    // Vector badge dot next to title
    let mut dot = null_ptr();
    GdipCreateSolidFill(accent, &mut dot);
    GdipFillEllipse(g, dot, rc.x + 26.0, rc.y + 15.0, 7.0, 7.0);
    GdipDeleteBrush(dot);

    draw_text(
        g,
        title,
        s.res.f_badge,
        RectF::new(rc.x + 38.0, rc.y + 10.0, rc.w - 48.0, 17.0),
        accent,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );
    draw_text(
        g,
        value,
        s.res.f_heading,
        RectF::new(rc.x + 26.0, rc.y + 29.0, rc.w - 36.0, 26.0),
        COL_WHITE,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );
    draw_text(
        g,
        detail,
        s.res.f_small,
        RectF::new(rc.x + 26.0, rc.y + 56.0, rc.w - 36.0, 18.0),
        COL_MUTED,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );
}

unsafe fn draw_play_tab(g: *mut GpGraphics, s: &mut UiState) {
    // 1. Hero PLAY SPLATOON 2 Card (x=28, y=88, w=864, h=92)
    let hero_hi = s.focus == ID_HERO_PLAY || s.hover == ID_HERO_PLAY;
    let lift = if hero_hi { -1.5 } else { 0.0 };
    let hero_rc = RectF::new(28.0, 88.0 + lift, 864.0, 92.0);
    let c1 = if hero_hi { COL_LIME_HI } else { COL_LIME };
    let c2 = if hero_hi { COL_LIME_HI_BOT } else { COL_LIME_BOT };

    draw_pill_gradient(
        g,
        hero_rc,
        24.0,
        c1,
        c2,
        LINEAR_GRADIENT_MODE_VERTICAL,
        if hero_hi { COL_WHITE } else { COL_OUTLINE },
        3.0,
        4.0 - lift,
    );

    // Subtle translucent diagonal glossy stripes clipped inside hero pill
    let mut clip = null_ptr();
    GdipCreatePath(FILL_MODE_ALTERNATE, &mut clip);
    add_round_rect(clip, hero_rc, 24.0);
    let mut st = 0u32;
    GdipSaveGraphics(g, &mut st);
    GdipSetClipPath(g, clip, COMBINE_MODE_REPLACE);
    let mut gloss = null_ptr();
    GdipCreateSolidFill(argb(36, 0xFF, 0xFF, 0xFF), &mut gloss);
    let mut gx = hero_rc.x - 40.0;
    while gx < hero_rc.x + hero_rc.w + 40.0 {
        let poly = [
            PointF { x: gx, y: hero_rc.y },
            PointF { x: gx + 36.0, y: hero_rc.y },
            PointF { x: gx + 6.0, y: hero_rc.y + hero_rc.h },
            PointF { x: gx - 30.0, y: hero_rc.y + hero_rc.h },
        ];
        GdipFillPolygon(g, gloss, poly.as_ptr(), 4, FILL_MODE_ALTERNATE);
        gx += 120.0;
    }
    GdipDeleteBrush(gloss);
    GdipRestoreGraphics(g, st);
    GdipDeletePath(clip);

    // Bold dark-ink play triangle + "PLAY SPLATOON 2" centered nicely
    let title_cx = hero_rc.x + hero_rc.w * 0.5;
    let tri_x = title_cx - 166.0;
    let tri_cy = hero_rc.y + 32.0;
    let mut tri_br = null_ptr();
    GdipCreateSolidFill(COL_DARK_TEXT, &mut tri_br);
    let tri = [
        PointF { x: tri_x, y: tri_cy - 12.0 },
        PointF { x: tri_x + 21.0, y: tri_cy },
        PointF { x: tri_x, y: tri_cy + 12.0 },
    ];
    GdipFillPolygon(g, tri_br, tri.as_ptr(), 3, FILL_MODE_ALTERNATE);
    GdipDeleteBrush(tri_br);

    draw_text(
        g,
        "PLAY SPLATOON 2",
        s.res.f_hero,
        RectF::new(hero_rc.x + 18.0, hero_rc.y + 9.0, hero_rc.w, 46.0),
        COL_DARK_TEXT,
        STRING_ALIGN_CENTER,
        STRING_ALIGN_CENTER,
    );

    // Mini summary pills inside hero button
    let pills = [
        mode_short_label(s.cfg.mode),
        s.cfg.language.label(),
        s.cfg.prompts.label(),
        if s.cfg.ultrawide {
            "21:9"
        } else if s.cfg.handheld {
            "720p"
        } else {
            "1080p"
        },
        if s.cfg.frame_gen { "FSR3 FG ON" } else { "FSR3 FG OFF" },
    ];
    let pill_ws: [f32; 5] = [108.0, 108.0, 134.0, 62.0, 96.0];
    let pill_gap = 8.0;
    let total_w: f32 = pill_ws.iter().sum::<f32>() + pill_gap * ((pills.len() - 1) as f32);
    let mut px = hero_rc.x + (hero_rc.w - total_w) * 0.5;
    let py = hero_rc.y + 57.0;
    for (i, label) in pills.iter().enumerate() {
        let pr = RectF::new(px, py, pill_ws[i], 23.0);
        draw_pill(
            g,
            pr,
            11.5,
            argb(195, 0x0C, 0x11, 0x19),
            argb(90, 0x0C, 0x11, 0x19),
            1.0,
            false,
        );
        draw_text(
            g,
            label,
            s.res.f_badge,
            pr,
            COL_LIME,
            STRING_ALIGN_CENTER,
            STRING_ALIGN_CENTER,
        );
        px += pill_ws[i] + pill_gap;
    }

    s.hits.push(HitItem {
        rect: RectF::new(28.0, 88.0, 864.0, 92.0),
        id: ID_HERO_PLAY,
    });

    // 2. Three live status cards (y=194, h=84, w=(864-32)/3 = 277.33)
    let card_w = (864.0 - 2.0 * 16.0) / 3.0;
    let gap = 16.0;
    let sy = 194.0;
    draw_status_card(
        g,
        s,
        RectF::new(28.0, sy, card_w, 84.0),
        COL_CYAN,
        "SHADER CACHE",
        &s.snap.cache.short_status(),
        &s.snap.cache.detail(),
    );
    draw_status_card(
        g,
        s,
        RectF::new(28.0 + card_w + gap, sy, card_w, 84.0),
        if s.snap.game_data.ready { COL_GREEN } else { COL_AMBER },
        "GAME DATA",
        &s.snap.game_data.short_status,
        &s.snap.game_data.detail,
    );
    draw_status_card(
        g,
        s,
        RectF::new(28.0 + (card_w + gap) * 2.0, sy, card_w, 84.0),
        COL_PINK,
        "ACTIVE SAVE",
        &s.snap.active_save.short_status(),
        &s.snap.active_save.detail(),
    );

    // 3. Network / Play Mode section (y=292..580)
    draw_text(
        g,
        "NETWORK / PLAY MODE",
        s.res.f_small_bold,
        RectF::new(32.0, 292.0, 320.0, 20.0),
        COL_CYAN,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );

    let list_w = if s.cfg.mode.needs_ip_input() { 504.0 } else { 864.0 };
    for (i, &mode) in PlayMode::ALL.iter().enumerate() {
        let id = ID_MODE_BASE + i as i32;
        let rc = RectF::new(28.0, 316.0 + (i as f32) * 52.0, list_w, 46.0);
        let enabled = mode.is_enabled();
        let selected = enabled && s.cfg.mode == mode;
        let focused = enabled && (s.focus == id || s.hover == id);
        let fill = if !enabled {
            argb(165, 0x13, 0x17, 0x24)
        } else if selected {
            argb(248, 0x26, 0x1A, 0x33)
        } else if focused {
            COL_CARD_HI
        } else {
            COL_CARD
        };
        let border = if !enabled {
            argb(110, 0x2C, 0x35, 0x4E)
        } else if selected {
            COL_PINK
        } else if focused {
            COL_CYAN
        } else {
            COL_BORDER_DIM
        };
        draw_pill(g, rc, 13.0, fill, border, if selected || focused { 2.2 } else { 1.3 }, false);

        // Radio indicator
        let rx = rc.x + 14.0;
        let ry = rc.y + 15.0;
        let mut outer_pen = null_ptr();
        let radio_col = if !enabled {
            argb(90, 0x4A, 0x55, 0x72)
        } else if selected {
            COL_LIME
        } else {
            COL_BORDER_DIM
        };
        GdipCreatePen1(radio_col, 2.0, UNIT_PIXEL, &mut outer_pen);
        GdipDrawEllipse(g, outer_pen, rx, ry, 16.0, 16.0);
        GdipDeletePen(outer_pen);
        if selected {
            let mut inner_br = null_ptr();
            GdipCreateSolidFill(COL_LIME, &mut inner_br);
            GdipFillEllipse(g, inner_br, rx + 4.0, ry + 4.0, 8.0, 8.0);
            GdipDeleteBrush(inner_br);
        }

        // Right-side mode badge pill
        let (b_text, b_col, b_fill) = if !enabled {
            ("SOON", argb(140, 0x8A, 0x94, 0xB0), argb(120, 0x1C, 0x22, 0x32))
        } else {
            let (bt, bc) = mode_badge(mode);
            (
                bt,
                bc,
                argb(38, ((bc >> 16) & 0xFF) as u8, ((bc >> 8) & 0xFF) as u8, (bc & 0xFF) as u8),
            )
        };
        let badge_rc = RectF::new(rc.x + rc.w - 72.0, rc.y + 12.0, 58.0, 22.0);
        draw_pill(
            g,
            badge_rc,
            11.0,
            b_fill,
            b_col,
            1.2,
            false,
        );
        draw_text(
            g,
            b_text,
            s.res.f_badge,
            badge_rc,
            b_col,
            STRING_ALIGN_CENTER,
            STRING_ALIGN_CENTER,
        );

        let text_w = rc.w - 118.0;
        draw_text(
            g,
            mode.title(),
            s.res.f_body_bold,
            RectF::new(rc.x + 40.0, rc.y + 5.0, text_w, 20.0),
            if !enabled {
                argb(135, 0x9C, 0xA6, 0xC2)
            } else if selected {
                COL_WHITE
            } else {
                argb(235, 0xD8, 0xDE, 0xEE)
            },
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );
        draw_text(
            g,
            mode.subtitle(),
            s.res.f_small,
            RectF::new(rc.x + 40.0, rc.y + 24.0, text_w, 17.0),
            if !enabled { argb(110, 0x7A, 0x84, 0xA0) } else { COL_MUTED },
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );

        if enabled {
            s.hits.push(HitItem { rect: rc, id });
        }
    }

    // 4. Radmin VPN Setup Panel (x=548, y=316, w=344, h=254)
    if s.cfg.mode.needs_ip_input() {
        let panel = RectF::new(548.0, 316.0, 344.0, 254.0);
        draw_pill(g, panel, 16.0, COL_PANEL, COL_CYAN, 2.0, true);

        // Subtle cyan top header strip clipped inside panel
        let mut clip = null_ptr();
        GdipCreatePath(FILL_MODE_ALTERNATE, &mut clip);
        add_round_rect(clip, panel, 16.0);
        let mut st = 0u32;
        GdipSaveGraphics(g, &mut st);
        GdipSetClipPath(g, clip, COMBINE_MODE_REPLACE);
        let mut hdr_br = null_ptr();
        GdipCreateSolidFill(argb(38, 0x2A, 0xF5, 0xFF), &mut hdr_br);
        GdipFillRectangle(g, hdr_br, panel.x, panel.y, panel.w, 36.0);
        GdipDeleteBrush(hdr_br);
        GdipRestoreGraphics(g, st);
        GdipDeletePath(clip);

        draw_text(
            g,
            "LAN / RADMIN VPN SETUP",
            s.res.f_small_bold,
            RectF::new(panel.x + 16.0, panel.y + 8.0, panel.w - 32.0, 20.0),
            COL_CYAN,
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );

        let desc = match s.cfg.mode {
            PlayMode::RadminLan => {
                "Sets NX_LAN_PEER=<ip> for direct peer-to-peer Shoal LAN over Radmin VPN. Local NEX stays off."
            }
            PlayMode::RadminHost => {
                "Spawns sp2-local-nex.exe on 0.0.0.0 advertising your Radmin IP on port 60000 for friends to join."
            }
            PlayMode::RadminJoin => {
                "Sets NX_LOCAL_NEX_SERVER=<ip>:60000 to connect to a friend's hosted Radmin lobby. Local NEX stays off."
            }
            _ => "",
        };
        draw_text_wrapped(
            g,
            desc,
            s.res.f_small,
            RectF::new(panel.x + 16.0, panel.y + 46.0, panel.w - 32.0, 68.0),
            COL_MUTED,
            STRING_ALIGN_NEAR,
            STRING_ALIGN_NEAR,
        );

        draw_text(
            g,
            s.cfg.mode.ip_label(),
            s.res.f_body_bold,
            RectF::new(panel.x + 16.0, panel.y + 128.0, panel.w - 32.0, 22.0),
            COL_WHITE,
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );

        // Styled rounded input container around native borderless EDIT control
        let input_box = RectF::new(564.0, 474.0, 312.0, 38.0);
        let ring = if s.edit_focused { COL_CYAN } else { COL_BORDER_DIM };
        if s.edit_focused {
            draw_pill(
                g,
                RectF::new(input_box.x - 2.0, input_box.y - 2.0, input_box.w + 4.0, input_box.h + 4.0),
                12.0,
                argb(45, 0x2A, 0xF5, 0xFF),
                0,
                0.0,
                false,
            );
        }
        draw_pill(g, input_box, 10.0, COL_INPUT_BG, ring, 2.0, false);

        // In offscreen preview mode, draw mock IP text inside the rounded box
        if s.preview_mode {
            draw_text(
                g,
                s.cfg.active_ip(),
                s.res.f_body_bold,
                RectF::new(EDIT_LOG_X, EDIT_LOG_Y, EDIT_LOG_W, EDIT_LOG_H),
                COL_WHITE,
                STRING_ALIGN_NEAR,
                STRING_ALIGN_CENTER,
            );
        }

        draw_text(
            g,
            "Auto-saved to sp2-boot.ini",
            s.res.f_small,
            RectF::new(panel.x + 16.0, panel.y + 218.0, panel.w - 32.0, 18.0),
            argb(180, 0x9E, 0xAA, 0xC6),
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );
    }
}

unsafe fn draw_toggle_switch(g: *mut GpGraphics, s: &UiState, x: f32, y: f32, on: bool, label: &str) {
    let track = RectF::new(x, y, 52.0, 26.0);
    draw_pill(
        g,
        track,
        13.0,
        if on { COL_LIME } else { argb(255, 0x28, 0x31, 0x48) },
        COL_OUTLINE,
        1.6,
        false,
    );
    let knob_x = if on { x + 28.0 } else { x + 4.0 };
    let mut kb = null_ptr();
    GdipCreateSolidFill(COL_WHITE, &mut kb);
    GdipFillEllipse(g, kb, knob_x, y + 4.0, 18.0, 18.0);
    GdipDeleteBrush(kb);

    draw_text(
        g,
        label,
        s.res.f_small_bold,
        RectF::new(x - 62.0, y, 54.0, 26.0),
        if on { COL_LIME } else { COL_MUTED },
        STRING_ALIGN_FAR,
        STRING_ALIGN_CENTER,
    );
}

unsafe fn draw_options_tab(g: *mut GpGraphics, s: &mut UiState) {
    draw_text(
        g,
        "GRAPHICS, INPUT & LANGUAGE",
        s.res.f_small_bold,
        RectF::new(32.0, 90.0, 420.0, 20.0),
        COL_CYAN,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );

    enum OptCtrl {
        Toggle(bool, &'static str),
        Choice(String),
    }

    let res_label = if s.cfg.ultrawide {
        "21:9 Ultrawide"
    } else if s.cfg.handheld {
        "720p Handheld"
    } else {
        "1080p (16:9)"
    };

    let cards: [(i32, &str, &str, OptCtrl); 10] = [
        (
            ID_OPT_FRAME_GEN,
            "FSR 3.1 Frame Gen",
            "2x hybrid optical-flow frame generation (NX_FRAME_GEN).",
            OptCtrl::Toggle(s.cfg.frame_gen, if s.cfg.frame_gen { "ON" } else { "OFF" }),
        ),
        (
            ID_OPT_RESOLUTION,
            "Resolution",
            "Docked 1080p, Handheld 720p, or 2580x1080 21:9 Ultrawide.",
            OptCtrl::Choice(res_label.to_string()),
        ),
        (
            ID_OPT_DYNAMIC_RES,
            "Dynamic Resolution",
            "OFF locks crisp fixed resolution (NX_DISABLE_DYNAMIC_RESOLUTION).",
            OptCtrl::Toggle(
                !s.cfg.fixed_resolution,
                if s.cfg.fixed_resolution { "OFF" } else { "ON" },
            ),
        ),
        (
            ID_OPT_ASYNC_REPLAY,
            "Async Replay",
            "Multi-core replay thread + async present + pipelining.",
            OptCtrl::Toggle(s.cfg.async_replay, if s.cfg.async_replay { "ON" } else { "OFF" }),
        ),
        (
            ID_OPT_MOUSE_GYRO,
            "Mouse Gyro",
            "Maps mouse movement to Z-up gyro aiming (NX_MOUSE_GYRO).",
            OptCtrl::Toggle(s.cfg.mouse_gyro, if s.cfg.mouse_gyro { "ON" } else { "OFF" }),
        ),
        (
            ID_OPT_SWITCH_PRO,
            "Switch Pro Controller",
            "Native Switch Pro buttons and gyro support (NX_SWITCH_PRO).",
            OptCtrl::Toggle(s.cfg.switch_pro, if s.cfg.switch_pro { "ON" } else { "OFF" }),
        ),
        (
            ID_OPT_LANGUAGE,
            "Language",
            "In-game text language (12 languages; auto-syncs Vietnamese).",
            OptCtrl::Choice(s.cfg.language.label().to_string()),
        ),
        (
            ID_OPT_PROMPTS,
            "Button Prompts",
            "Controller or Keyboard & Mouse icon overlay (BmpFont_US.szs).",
            OptCtrl::Choice(s.cfg.prompts.label().to_string()),
        ),
        (
            ID_OPT_FULLSCREEN,
            "Fullscreen",
            "Launch directly in borderless fullscreen mode (NX_FULLSCREEN).",
            OptCtrl::Toggle(s.cfg.fullscreen, if s.cfg.fullscreen { "ON" } else { "OFF" }),
        ),
        (
            ID_OPT_FPS_OVERLAY,
            "FPS Overlay",
            "Show live frame rate and frame-time HUD (NX_FPS_OVERLAY).",
            OptCtrl::Toggle(s.cfg.fps_overlay, if s.cfg.fps_overlay { "ON" } else { "OFF" }),
        ),
    ];

    let col_w = 424.0;
    let col_gap = 16.0;
    let row_h = 82.0;
    let row_gap = 10.0;

    for (i, (id, title, desc, ctrl)) in cards.iter().enumerate() {
        let col = (i % 2) as f32;
        let row = (i / 2) as f32;
        let rc = RectF::new(
            28.0 + col * (col_w + col_gap),
            116.0 + row * (row_h + row_gap),
            col_w,
            row_h,
        );
        let focused = s.focus == *id || s.hover == *id;
        draw_pill(
            g,
            rc,
            14.0,
            if focused { COL_CARD_HI } else { COL_CARD },
            if focused { COL_CYAN } else { COL_BORDER_DIM },
            if focused { 2.2 } else { 1.4 },
            true,
        );

        // Title top-left
        draw_text(
            g,
            title,
            s.res.f_heading,
            RectF::new(rc.x + 16.0, rc.y + 10.0, 224.0, 24.0),
            COL_WHITE,
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );

        // Word-wrapped description below
        draw_text_wrapped(
            g,
            desc,
            s.res.f_small,
            RectF::new(rc.x + 16.0, rc.y + 39.0, rc.w - 32.0, 36.0),
            COL_MUTED,
            STRING_ALIGN_NEAR,
            STRING_ALIGN_NEAR,
        );

        match ctrl {
            OptCtrl::Toggle(on, label) => {
                draw_toggle_switch(g, s, rc.x + rc.w - 70.0, rc.y + 10.0, *on, label);
            }
            OptCtrl::Choice(val) => {
                let pill_w = 178.0;
                let badge = RectF::new(rc.x + rc.w - pill_w - 14.0, rc.y + 9.0, pill_w, 26.0);
                draw_pill(
                    g,
                    badge,
                    14.0,
                    argb(255, 0x22, 0x2A, 0x42),
                    if focused { COL_CYAN } else { COL_PINK },
                    1.6,
                    false,
                );
                let txt = format!("◀  {}  ▶", val);
                draw_text(
                    g,
                    &txt,
                    s.res.f_small_bold,
                    badge,
                    COL_WHITE,
                    STRING_ALIGN_CENTER,
                    STRING_ALIGN_CENTER,
                );
            }
        }

        s.hits.push(HitItem { rect: rc, id: *id });
    }
}

unsafe fn draw_saves_tab(g: *mut GpGraphics, s: &mut UiState) {
    draw_text(
        g,
        "SAVE DATA & BACKUP SLOTS",
        s.res.f_small_bold,
        RectF::new(32.0, 90.0, 420.0, 20.0),
        COL_CYAN,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );

    // Active save card (y=118, h=84)
    draw_status_card(
        g,
        s,
        RectF::new(28.0, 118.0, 864.0, 84.0),
        COL_PINK,
        "ACTIVE SAVE (recompdata/saves/save.dat)",
        &s.snap.active_save.short_status(),
        &s.snap.active_save.detail(),
    );

    // 3 spacious slot cards (y=216 + i*78, h=68)
    for i in 0..3 {
        let rc = RectF::new(28.0, 216.0 + (i as f32) * 78.0, 864.0, 68.0);
        draw_pill(g, rc, 15.0, COL_PANEL, COL_BORDER_DIM, 1.5, true);

        let slot = &s.snap.slots[i];
        let label = format!("Slot {}", i + 1);
        let detail = if slot.exists {
            format!("{}  •  {}", slot.short_status(), slot.detail())
        } else {
            "Empty — click BACKUP to save current progress here".to_string()
        };

        draw_text(
            g,
            &label,
            s.res.f_heading,
            RectF::new(rc.x + 22.0, rc.y + 10.0, 260.0, 24.0),
            if slot.exists { COL_LIME } else { COL_MUTED },
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );
        draw_text(
            g,
            &detail,
            s.res.f_small,
            RectF::new(rc.x + 22.0, rc.y + 36.0, 480.0, 20.0),
            COL_MUTED,
            STRING_ALIGN_NEAR,
            STRING_ALIGN_CENTER,
        );

        let backup_id = ID_SAVE_BACKUP_BASE + i as i32;
        let restore_id = ID_SAVE_RESTORE_BASE + i as i32;
        let b_rc = RectF::new(rc.x + rc.w - 314.0, rc.y + 15.0, 142.0, 38.0);
        let r_rc = RectF::new(rc.x + rc.w - 158.0, rc.y + 15.0, 142.0, 38.0);

        let b_hi = s.focus == backup_id || s.hover == backup_id;
        let r_hi = s.focus == restore_id || s.hover == restore_id;

        draw_pill(
            g,
            b_rc,
            19.0,
            if b_hi { COL_CYAN } else { COL_CARD_HI },
            if b_hi { COL_WHITE } else { COL_BORDER_DIM },
            1.8,
            false,
        );
        draw_text(
            g,
            "BACKUP",
            s.res.f_small_bold,
            b_rc,
            if b_hi { COL_DARK_TEXT } else { COL_WHITE },
            STRING_ALIGN_CENTER,
            STRING_ALIGN_CENTER,
        );

        draw_pill(
            g,
            r_rc,
            19.0,
            if r_hi { COL_LIME } else { COL_CARD_HI },
            if r_hi { COL_WHITE } else { COL_BORDER_DIM },
            1.8,
            false,
        );
        draw_text(
            g,
            "RESTORE",
            s.res.f_small_bold,
            r_rc,
            if r_hi { COL_DARK_TEXT } else { COL_WHITE },
            STRING_ALIGN_CENTER,
            STRING_ALIGN_CENTER,
        );

        s.hits.push(HitItem { rect: b_rc, id: backup_id });
        s.hits.push(HitItem { rect: r_rc, id: restore_id });
    }

    // Fresh New Save danger card (y=462, h=58)
    let fresh_rc = RectF::new(28.0, 462.0, 864.0, 58.0);
    let fresh_hi = s.focus == ID_SAVE_FRESH || s.hover == ID_SAVE_FRESH;
    draw_pill(
        g,
        fresh_rc,
        18.0,
        if fresh_hi { COL_RED } else { argb(240, 0x3A, 0x16, 0x22) },
        if fresh_hi { COL_WHITE } else { COL_RED },
        2.2,
        true,
    );
    draw_text(
        g,
        "FRESH NEW SAVE  •  Auto-backs up save.dat first (confirmation prompt)",
        s.res.f_body_bold,
        fresh_rc,
        COL_WHITE,
        STRING_ALIGN_CENTER,
        STRING_ALIGN_CENTER,
    );
    s.hits.push(HitItem {
        rect: fresh_rc,
        id: ID_SAVE_FRESH,
    });
}

unsafe fn draw_footer(g: *mut GpGraphics, s: &UiState) {
    let bar = RectF::new(20.0, 596.0, 880.0, 34.0);
    draw_pill(
        g,
        bar,
        17.0,
        argb(220, 0x0C, 0x10, 0x1C),
        argb(120, 0x2D, 0x37, 0x52),
        1.2,
        false,
    );

    let left_msg = if s.status_msg.is_empty() {
        format!("Ready  •  Mode: {}", mode_short_label(s.cfg.mode))
    } else {
        s.status_msg.clone()
    };
    draw_text(
        g,
        &left_msg,
        s.res.f_small_bold,
        RectF::new(bar.x + 18.0, bar.y, 460.0, bar.h),
        COL_WHITE,
        STRING_ALIGN_NEAR,
        STRING_ALIGN_CENTER,
    );
    draw_text(
        g,
        "↑↓ Navigate  •  Enter Select  •  1-3 Tabs  •  Esc Quit",
        s.res.f_small,
        RectF::new(bar.x + bar.w - 390.0, bar.y, 372.0, bar.h),
        COL_MUTED,
        STRING_ALIGN_FAR,
        STRING_ALIGN_CENTER,
    );
}

unsafe fn render_to_backbuffer(s: &mut UiState) {
    s.hits.clear();
    let mut bg = null_ptr();
    GdipGetImageGraphicsContext(s.res.back_buf, &mut bg);
    GdipSetSmoothingMode(bg, SMOOTHING_MODE_ANTIALIAS);
    GdipSetTextRenderingHint(bg, TEXT_RENDERING_HINT_CLEARTYPE);
    GdipSetInterpolationMode(bg, INTERPOLATION_MODE_HIGH_QUALITY_BICUBIC);
    GdipSetPixelOffsetMode(bg, PIXEL_OFFSET_MODE_HIGH_QUALITY);
    GdipScaleWorldTransform(bg, s.scale, s.scale, 0);

    draw_background(bg);
    draw_header(bg, s);
    match s.tab {
        Tab::Play => draw_play_tab(bg, s),
        Tab::Options => draw_options_tab(bg, s),
        Tab::Saves => draw_saves_tab(bg, s),
    }
    draw_footer(bg, s);

    GdipDeleteGraphics(bg);
}

unsafe fn paint_window(s: &mut UiState) {
    let mut ps = std::mem::zeroed::<PAINTSTRUCT>();
    let hdc = BeginPaint(s.hwnd, &mut ps);
    if hdc.is_null() {
        return;
    }

    render_to_backbuffer(s);

    let mut sg = null_ptr();
    GdipCreateFromHDC(hdc, &mut sg);
    GdipDrawImageI(sg, s.res.back_buf, 0, 0);
    GdipDeleteGraphics(sg);

    EndPaint(s.hwnd, &ps);
}

unsafe extern "system" fn wnd_proc(hwnd: HWND, msg: UINT, wp: WPARAM, lp: LPARAM) -> LRESULT {
    let ptr = GetWindowLongPtrW(hwnd, GWLP_USERDATA) as *mut UiState;
    match msg {
        WM_NCCREATE => {
            let cs = lp as *const CREATESTRUCTW;
            if !cs.is_null() {
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, (*cs).lpCreateParams as isize);
            }
            1
        }
        WM_ERASEBKGND => 1,
        WM_PAINT => {
            if !ptr.is_null() {
                paint_window(&mut *ptr);
            }
            0
        }
        WM_DPICHANGED => {
            if !ptr.is_null() {
                let s = &mut *ptr;
                let new_dpi = loword(wp).max(96) as f32;
                s.scale = new_dpi / 96.0;
                s.res.rebuild_for_scale(s.scale);
                let suggested = lp as *const RECT;
                if !suggested.is_null() {
                    let r = &*suggested;
                    SetWindowPos(
                        hwnd,
                        ptr::null_mut(),
                        r.left,
                        r.top,
                        r.right - r.left,
                        r.bottom - r.top,
                        SWP_NOZORDER | SWP_NOACTIVATE,
                    );
                }
                s.sync_edit_box();
                s.request_redraw();
            }
            0
        }
        WM_CTLCOLOREDIT => {
            if !ptr.is_null() {
                let s = &*ptr;
                let hdc = wp as HDC;
                SetTextColor(hdc, rgb_ref(0xF6, 0xF8, 0xFF));
                SetBkColor(hdc, rgb_ref(0x0E, 0x13, 0x20));
                return s.res.edit_bg as LRESULT;
            }
            DefWindowProcW(hwnd, msg, wp, lp)
        }
        WM_COMMAND => {
            if !ptr.is_null() {
                let s = &mut *ptr;
                let ctrl_id = loword(wp) as usize;
                let code = hiword(wp);
                if ctrl_id == EDIT_ID {
                    match code {
                        EN_CHANGE if !s.suppress_edit_sync => {
                            let ip = get_window_text_utf8(s.edit_hwnd);
                            s.cfg.set_active_ip(ip);
                            s.save_config();
                        }
                        EN_SETFOCUS => {
                            s.edit_focused = true;
                            s.request_redraw();
                        }
                        EN_KILLFOCUS => {
                            s.edit_focused = false;
                            s.save_config();
                            s.request_redraw();
                        }
                        _ => {}
                    }
                } else if ctrl_id == NICK_EDIT_ID {
                    match code {
                        EN_CHANGE if !s.suppress_edit_sync => {
                            let nick = get_window_text_utf8(s.nick_hwnd);
                            s.cfg.set_nickname(nick);
                            s.save_config();
                        }
                        EN_SETFOCUS => {
                            s.nick_focused = true;
                            s.status_msg = "Player Name (max 10 chars; blank = OpenPak name or Zagreus)".to_string();
                            s.request_redraw();
                        }
                        EN_KILLFOCUS => {
                            s.nick_focused = false;
                            s.save_config();
                            s.request_redraw();
                        }
                        _ => {}
                    }
                }
            }
            0
        }
        WM_MOUSEMOVE => {
            if !ptr.is_null() {
                let s = &mut *ptr;
                let hit = s.hit_test(get_x_lparam(lp), get_y_lparam(lp));
                if hit != s.hover {
                    s.hover = hit;
                    if hit >= 0 {
                        s.focus = hit;
                    }
                    s.request_redraw();
                }
                let cursor = if hit >= 0 { IDC_HAND } else { IDC_ARROW };
                SetCursor(LoadCursorW(ptr::null_mut(), cursor));
            }
            0
        }
        WM_LBUTTONUP => {
            if !ptr.is_null() {
                let s = &mut *ptr;
                let hit = s.hit_test(get_x_lparam(lp), get_y_lparam(lp));
                if hit != ID_NICKNAME && (s.nick_focused || s.edit_focused) {
                    SetFocus(s.hwnd);
                }
                if hit >= 0 {
                    s.focus = hit;
                    s.activate(hit, 1);
                }
            }
            0
        }
        WM_KEYDOWN => {
            if !ptr.is_null() {
                let s = &mut *ptr;
                match wp {
                    VK_1 if !s.edit_focused && !s.nick_focused => s.switch_tab(Tab::Play),
                    VK_2 if !s.edit_focused && !s.nick_focused => s.switch_tab(Tab::Options),
                    VK_3 if !s.edit_focused && !s.nick_focused => s.switch_tab(Tab::Saves),
                    VK_UP => s.move_focus(-1),
                    VK_DOWN => s.move_focus(1),
                    VK_LEFT => {
                        if matches!(s.focus, ID_OPT_RESOLUTION | ID_OPT_LANGUAGE | ID_OPT_PROMPTS) {
                            s.activate(s.focus, -1);
                        } else {
                            s.move_focus(-1);
                        }
                    }
                    VK_RIGHT => {
                        if matches!(s.focus, ID_OPT_RESOLUTION | ID_OPT_LANGUAGE | ID_OPT_PROMPTS) {
                            s.activate(s.focus, 1);
                        } else {
                            s.move_focus(1);
                        }
                    }
                    VK_TAB => {
                        let shift = (GetKeyState(VK_SHIFT) as u16 & 0x8000) != 0;
                        s.move_focus(if shift { -1 } else { 1 });
                    }
                    VK_RETURN | VK_SPACE => s.activate(s.focus, 1),
                    VK_ESCAPE => {
                        s.launch_game = false;
                        s.running = false;
                        DestroyWindow(hwnd);
                    }
                    _ => {}
                }
            }
            0
        }
        WM_CLOSE => {
            if !ptr.is_null() {
                let s = &mut *ptr;
                s.launch_game = false;
                s.running = false;
            }
            DestroyWindow(hwnd);
            0
        }
        WM_DESTROY => {
            if !ptr.is_null() {
                (*ptr).running = false;
            }
            PostQuitMessage(0);
            0
        }
        _ => DefWindowProcW(hwnd, msg, wp, lp),
    }
}

/// Renders 4 offscreen HiDPI PNG previews (`1380x960` at 1.5x scale) without creating any window.
pub fn render_previews(out_dir: &Path) -> Result<(), String> {
    fs::create_dir_all(out_dir)
        .map_err(|e| format!("Failed to create preview dir {}: {}", out_dir.display(), e))?;

    unsafe {
        let mut token: ULONG_PTR = 0;
        let input = GdiplusStartupInput {
            GdiplusVersion: 1,
            DebugEventCallback: ptr::null(),
            SuppressBackgroundThread: 0,
            SuppressExternalCodecs: 0,
        };
        if GdiplusStartup(&mut token, &input, ptr::null_mut()) != 0 {
            return Err("GdiplusStartup failed".to_string());
        }

        let scale = 1.5f32;
        let res = GdiRes::create(scale);

        let mock_snap = RuntimeSnapshot {
            cache: CacheStats {
                recipes: 6590,
                pipeline_bytes: 42 * 1024 * 1024,
                cache_files: 3,
                has_data: true,
            },
            game_data: GameDataStatus {
                ready: true,
                short_status: "Ready".to_string(),
                detail: "content-01003bc0000a0000".to_string(),
            },
            active_save: SaveInfo {
                exists: true,
                bytes: 128 * 1024,
                modified: "2026-12-31 15:00".to_string(),
            },
            slots: [
                SaveInfo {
                    exists: true,
                    bytes: 128 * 1024,
                    modified: "2026-12-30 22:14".to_string(),
                },
                SaveInfo {
                    exists: true,
                    bytes: 96 * 1024,
                    modified: "2026-12-28 19:40".to_string(),
                },
                SaveInfo::default(),
            ],
        };

        let mut cfg = Config::default();
        cfg.mode = PlayMode::OfflineBots;
        cfg.radmin_host_ip = "26.142.88.19".to_string();
        cfg.frame_gen = true;
        cfg.handheld = false;
        cfg.async_replay = true;
        cfg.mouse_gyro = false;
        cfg.language = Language::EnglishUs;
        cfg.prompts = Prompts::Kbm;
        cfg.fullscreen = false;
        cfg.fps_overlay = true;

        let mut state = UiState {
            hwnd: ptr::null_mut(),
            edit_hwnd: ptr::null_mut(),
            edit_focused: false,
            nick_hwnd: ptr::null_mut(),
            nick_focused: false,
            suppress_edit_sync: false,
            scale,
            running: false,
            launch_game: false,
            tab: Tab::Play,
            focus: ID_HERO_PLAY,
            hover: -1,
            cfg,
            exe_dir: PathBuf::from("."),
            data_dir: PathBuf::from("."),
            ini_path: PathBuf::from("sp2-boot.ini"),
            snap: mock_snap,
            status_msg: String::new(),
            hits: Vec::new(),
            res,
            preview_mode: true,
        };

        let shots: [(&str, Tab, PlayMode, bool); 4] = [
            ("preview_play.png", Tab::Play, PlayMode::OfflineBots, false),
            ("preview_radmin.png", Tab::Play, PlayMode::RadminHost, true),
            ("preview_options.png", Tab::Options, PlayMode::OfflineBots, false),
            ("preview_saves.png", Tab::Saves, PlayMode::OfflineBots, false),
        ];

        let mut save_err: Option<String> = None;
        for (name, tab, mode, edit_focus) in shots {
            state.tab = tab;
            state.cfg.mode = mode;
            state.edit_focused = edit_focus;
            state.focus = match tab {
                Tab::Play => ID_HERO_PLAY,
                Tab::Options => ID_OPT_FRAME_GEN,
                Tab::Saves => ID_SAVE_BACKUP_BASE,
            };
            render_to_backbuffer(&mut state);
            let out_path = out_dir.join(name);
            let wide = wide_z(&out_path.to_string_lossy());
            let st = GdipSaveImageToFile(
                state.res.back_buf,
                wide.as_ptr(),
                &CLSID_ENCODER_PNG,
                ptr::null(),
            );
            if st != 0 {
                save_err = Some(format!(
                    "GdipSaveImageToFile failed ({}) for {}",
                    st,
                    out_path.display()
                ));
                break;
            }
        }

        state.res.destroy();
        GdiplusShutdown(token);

        if let Some(e) = save_err {
            return Err(e);
        }
    }
    Ok(())
}

/// Shows the pre-boot launcher window.
/// Returns `Some(updated_config)` if the user clicked PLAY, or `None` if cancelled.
pub fn show_launcher(
    cfg: Config,
    exe_dir: PathBuf,
    data_dir: PathBuf,
    ini_path: PathBuf,
) -> Option<Config> {
    unsafe {
        enable_per_monitor_dpi_awareness();

        let mut token: ULONG_PTR = 0;
        let input = GdiplusStartupInput {
            GdiplusVersion: 1,
            DebugEventCallback: ptr::null(),
            SuppressBackgroundThread: 0,
            SuppressExternalCodecs: 0,
        };
        if GdiplusStartup(&mut token, &input, ptr::null_mut()) != 0 {
            return None;
        }

        let sys_dpi = get_dpi_for_system().max(96) as f32;
        let initial_scale = sys_dpi / 96.0;
        let res = GdiRes::create(initial_scale);
        let hicon = create_squid_icon();
        let snap = snapshot_status(&exe_dir, &data_dir);
        let mut state = Box::new(UiState {
            hwnd: ptr::null_mut(),
            edit_hwnd: ptr::null_mut(),
            edit_focused: false,
            nick_hwnd: ptr::null_mut(),
            nick_focused: false,
            suppress_edit_sync: false,
            scale: initial_scale,
            running: true,
            launch_game: false,
            tab: Tab::Play,
            focus: ID_HERO_PLAY,
            hover: -1,
            cfg,
            exe_dir,
            data_dir,
            ini_path,
            snap,
            status_msg: String::new(),
            hits: Vec::new(),
            res,
            preview_mode: false,
        });

        let inst = GetModuleHandleW(ptr::null());
        let cls_name = wide_z("SP2BootMenuRustClass");
        let title = wide_z("Splatoon 2 — Portable Launcher");

        let wc = WNDCLASSEXW {
            cbSize: std::mem::size_of::<WNDCLASSEXW>() as UINT,
            style: CS_HREDRAW | CS_VREDRAW,
            lpfnWndProc: Some(wnd_proc),
            cbClsExtra: 0,
            cbWndExtra: 0,
            hInstance: inst,
            hIcon: hicon,
            hCursor: LoadCursorW(ptr::null_mut(), IDC_ARROW),
            hbrBackground: ptr::null_mut(),
            lpszMenuName: ptr::null(),
            lpszClassName: cls_name.as_ptr(),
            hIconSm: hicon,
        };
        RegisterClassExW(&wc);

        let style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        let mut wr = RECT {
            left: 0,
            top: 0,
            right: (CLIENT_WF * initial_scale).round() as i32,
            bottom: (CLIENT_HF * initial_scale).round() as i32,
        };
        AdjustWindowRectEx(&mut wr, style, 0, 0);
        let win_w = wr.right - wr.left;
        let win_h = wr.bottom - wr.top;
        let scr_w = GetSystemMetrics(SM_CXSCREEN);
        let scr_h = GetSystemMetrics(SM_CYSCREEN);
        let pos_x = ((scr_w - win_w) / 2).max(0);
        let pos_y = ((scr_h - win_h) / 2).max(0);

        let hwnd = CreateWindowExW(
            0,
            cls_name.as_ptr(),
            title.as_ptr(),
            style,
            pos_x,
            pos_y,
            win_w,
            win_h,
            ptr::null_mut(),
            ptr::null_mut(),
            inst,
            (&mut *state) as *mut UiState as *mut c_void,
        );
        if hwnd.is_null() {
            state.res.destroy();
            if !hicon.is_null() {
                DestroyIcon(hicon);
            }
            UnregisterClassW(cls_name.as_ptr(), inst);
            GdiplusShutdown(token);
            return None;
        }
        state.hwnd = hwnd;

        enable_dark_titlebar(hwnd);

        // Reconcile actual monitor DPI if window spawned on a different DPI monitor
        let actual_dpi = get_dpi_for_window(hwnd).max(96) as f32;
        let actual_scale = actual_dpi / 96.0;
        if (actual_scale - state.scale).abs() > 0.01 {
            state.scale = actual_scale;
            state.res.rebuild_for_scale(actual_scale);
            let mut nwr = RECT {
                left: 0,
                top: 0,
                right: (CLIENT_WF * actual_scale).round() as i32,
                bottom: (CLIENT_HF * actual_scale).round() as i32,
            };
            AdjustWindowRectEx(&mut nwr, style, 0, 0);
            let nw = nwr.right - nwr.left;
            let nh = nwr.bottom - nwr.top;
            let nx = ((scr_w - nw) / 2).max(0);
            let ny = ((scr_h - nh) / 2).max(0);
            SetWindowPos(hwnd, ptr::null_mut(), nx, ny, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
        }

        // Borderless native Win32 Edit box centered inside GDI+ rounded container
        let edit_cls = wide_z("EDIT");
        let empty = wide_z("");
        let ex = (EDIT_LOG_X * state.scale).round() as INT;
        let ey = (EDIT_LOG_Y * state.scale).round() as INT;
        let ew = (EDIT_LOG_W * state.scale).round() as INT;
        let eh = (EDIT_LOG_H * state.scale).round() as INT;
        let edit_hwnd = CreateWindowExW(
            0,
            edit_cls.as_ptr(),
            empty.as_ptr(),
            WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
            ex,
            ey,
            ew,
            eh,
            hwnd,
            EDIT_ID as HMENU,
            inst,
            ptr::null_mut(),
        );
        if !edit_hwnd.is_null() {
            SendMessageW(edit_hwnd, WM_SETFONT, state.res.edit_font as WPARAM, 1);
            state.edit_hwnd = edit_hwnd;
        }
        let nx = (NICK_LOG_X * state.scale).round() as INT;
        let ny = (NICK_LOG_Y * state.scale).round() as INT;
        let nw = (NICK_LOG_W * state.scale).round() as INT;
        let nh = (NICK_LOG_H * state.scale).round() as INT;
        let nick_hwnd = CreateWindowExW(
            0,
            edit_cls.as_ptr(),
            empty.as_ptr(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            nx,
            ny,
            nw,
            nh,
            hwnd,
            NICK_EDIT_ID as HMENU,
            inst,
            ptr::null_mut(),
        );
        if !nick_hwnd.is_null() {
            SendMessageW(nick_hwnd, WM_SETFONT, state.res.edit_font as WPARAM, 1);
            SendMessageW(nick_hwnd, EM_SETLIMITTEXT, 10, 0);
            state.nick_hwnd = nick_hwnd;
        }
        state.sync_edit_box();

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        SetForegroundWindow(hwnd);

        let mut msg = std::mem::zeroed::<MSG>();
        while state.running && GetMessageW(&mut msg, ptr::null_mut(), 0, 0) > 0 {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        let result = if state.launch_game {
            Some(state.cfg.clone())
        } else {
            None
        };

        state.res.destroy();
        if !hicon.is_null() {
            DestroyIcon(hicon);
        }
        UnregisterClassW(cls_name.as_ptr(), inst);
        GdiplusShutdown(token);
        result
    }
}
