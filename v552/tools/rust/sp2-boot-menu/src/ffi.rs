// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 sp2recomp contributors

//! Minimal Win32, DWM, and GDI+ Flat API FFI bindings (zero external crates).

#![allow(non_snake_case, non_camel_case_types, dead_code)]

use std::ffi::c_void;
use std::ptr;

pub type BOOL = i32;
pub type UINT = u32;
pub type INT = i32;
pub type DWORD = u32;
pub type WORD = u16;
pub type ATOM = u16;
pub type WPARAM = usize;
pub type LPARAM = isize;
pub type LRESULT = isize;
pub type HANDLE = *mut c_void;
pub type HMODULE = *mut c_void;
pub type HWND = *mut c_void;
pub type HDC = *mut c_void;
pub type HINSTANCE = *mut c_void;
pub type HICON = *mut c_void;
pub type HCURSOR = *mut c_void;
pub type HBRUSH = *mut c_void;
pub type HMENU = *mut c_void;
pub type HFONT = *mut c_void;
pub type HGDIOBJ = *mut c_void;
pub type LPCWSTR = *const u16;
pub type LPWSTR = *mut u16;
pub type LPCSTR = *const u8;
pub type ULONG_PTR = usize;
pub type COLORREF = u32;

pub type GpStatus = i32;
pub type GpGraphics = c_void;
pub type GpBitmap = c_void;
pub type GpImage = c_void;
pub type GpBrush = c_void;
pub type GpSolidFill = c_void;
pub type GpLineGradient = c_void;
pub type GpPen = c_void;
pub type GpPath = c_void;
pub type GpFontFamily = c_void;
pub type GpFont = c_void;
pub type GpStringFormat = c_void;

pub type WNDPROC = Option<unsafe extern "system" fn(HWND, UINT, WPARAM, LPARAM) -> LRESULT>;

pub const WS_OVERLAPPED: DWORD = 0x0000_0000;
pub const WS_CAPTION: DWORD = 0x00C0_0000;
pub const WS_SYSMENU: DWORD = 0x0008_0000;
pub const WS_MINIMIZEBOX: DWORD = 0x0002_0000;
pub const WS_CHILD: DWORD = 0x4000_0000;
pub const WS_VISIBLE: DWORD = 0x1000_0000;
pub const WS_BORDER: DWORD = 0x0080_0000;
pub const WS_TABSTOP: DWORD = 0x0001_0000;
pub const ES_AUTOHSCROLL: DWORD = 0x0080;

pub const CS_HREDRAW: UINT = 0x0002;
pub const CS_VREDRAW: UINT = 0x0001;

pub const WM_CREATE: UINT = 0x0001;
pub const WM_DESTROY: UINT = 0x0002;
pub const WM_PAINT: UINT = 0x000F;
pub const WM_CLOSE: UINT = 0x0010;
pub const WM_ERASEBKGND: UINT = 0x0014;
pub const WM_SETFONT: UINT = 0x0030;
pub const WM_NCCREATE: UINT = 0x0081;
pub const WM_KEYDOWN: UINT = 0x0100;
pub const WM_COMMAND: UINT = 0x0111;
pub const WM_CTLCOLOREDIT: UINT = 0x0133;
pub const WM_MOUSEMOVE: UINT = 0x0200;
pub const WM_LBUTTONUP: UINT = 0x0202;
pub const WM_DPICHANGED: UINT = 0x02E0;

pub const EN_CHANGE: u16 = 0x0300;
pub const EN_SETFOCUS: u16 = 0x0100;
pub const EN_KILLFOCUS: u16 = 0x0200;
pub const EM_SETLIMITTEXT: UINT = 0x00C5;

pub const VK_BACK: WPARAM = 0x08;
pub const VK_TAB: WPARAM = 0x09;
pub const VK_RETURN: WPARAM = 0x0D;
pub const VK_SHIFT: INT = 0x10;
pub const VK_ESCAPE: WPARAM = 0x1B;
pub const VK_SPACE: WPARAM = 0x20;
pub const VK_LEFT: WPARAM = 0x25;
pub const VK_UP: WPARAM = 0x26;
pub const VK_RIGHT: WPARAM = 0x27;
pub const VK_DOWN: WPARAM = 0x28;
pub const VK_1: WPARAM = 0x31;
pub const VK_2: WPARAM = 0x32;
pub const VK_3: WPARAM = 0x33;

pub const GWLP_USERDATA: INT = -21;
pub const SM_CXSCREEN: INT = 0;
pub const SM_CYSCREEN: INT = 1;
pub const SW_SHOW: INT = 5;
pub const SW_HIDE: INT = 0;
pub const IDC_ARROW: LPCWSTR = 32512 as LPCWSTR;
pub const IDC_HAND: LPCWSTR = 32649 as LPCWSTR;
pub const SWP_NOZORDER: UINT = 0x0004;
pub const SWP_NOACTIVATE: UINT = 0x0010;

pub const DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2: *mut c_void = -4isize as *mut c_void;
pub const DWMWA_USE_IMMERSIVE_DARK_MODE: DWORD = 20;

pub const PIXEL_FORMAT_32BPP_ARGB: i32 = 0x0026_200A;
pub const SMOOTHING_MODE_ANTIALIAS: i32 = 4;
pub const TEXT_RENDERING_HINT_CLEARTYPE: i32 = 5;
pub const INTERPOLATION_MODE_HIGH_QUALITY_BICUBIC: i32 = 7;
pub const PIXEL_OFFSET_MODE_HIGH_QUALITY: i32 = 2;
pub const UNIT_PIXEL: i32 = 2;
pub const FONT_STYLE_REGULAR: i32 = 0;
pub const FONT_STYLE_BOLD: i32 = 1;
pub const LINE_JOIN_ROUND: i32 = 2;
pub const FILL_MODE_ALTERNATE: i32 = 0;
pub const STRING_ALIGN_NEAR: i32 = 0;
pub const STRING_ALIGN_CENTER: i32 = 1;
pub const STRING_ALIGN_FAR: i32 = 2;
pub const STRING_FORMAT_FLAGS_NO_WRAP: i32 = 0x0000_1000;
pub const STRING_TRIMMING_ELLIPSIS_CHAR: i32 = 3;
pub const STRING_TRIMMING_ELLIPSIS_WORD: i32 = 4;
pub const COMBINE_MODE_REPLACE: i32 = 0;
pub const LINEAR_GRADIENT_MODE_HORIZONTAL: i32 = 0;
pub const LINEAR_GRADIENT_MODE_VERTICAL: i32 = 1;
pub const LINEAR_GRADIENT_MODE_FORWARD_DIAGONAL: i32 = 2;
pub const WRAP_MODE_TILE_FLIP_XY: i32 = 3;

pub const FW_BOLD: INT = 700;
pub const DEFAULT_CHARSET: DWORD = 1;
pub const DEFAULT_QUALITY: DWORD = 0;
pub const DEFAULT_PITCH: DWORD = 0;
pub const OUT_DEFAULT_PRECIS: DWORD = 0;
pub const CLIP_DEFAULT_PRECIS: DWORD = 0;

pub const CREATE_NO_WINDOW: u32 = 0x0800_0000;

pub const MB_OK: UINT = 0x0000_0000;
pub const MB_YESNO: UINT = 0x0000_0004;
pub const MB_ICONERROR: UINT = 0x0000_0010;
pub const MB_ICONWARNING: UINT = 0x0000_0030;
pub const IDYES: INT = 6;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct GUID {
    pub data1: u32,
    pub data2: u16,
    pub data3: u16,
    pub data4: [u8; 8],
}

/// GDI+ PNG encoder CLSID `{557CF406-1A04-11D3-9A73-0000F81EF32E}`.
pub const CLSID_ENCODER_PNG: GUID = GUID {
    data1: 0x557C_F406,
    data2: 0x1A04,
    data3: 0x11D3,
    data4: [0x9A, 0x73, 0x00, 0x00, 0xF8, 0x1E, 0xF3, 0x2E],
};

#[repr(C)]
pub struct RECT {
    pub left: i32,
    pub top: i32,
    pub right: i32,
    pub bottom: i32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct POINT {
    pub x: i32,
    pub y: i32,
}

#[repr(C)]
pub struct MSG {
    pub hwnd: HWND,
    pub message: UINT,
    pub wParam: WPARAM,
    pub lParam: LPARAM,
    pub time: DWORD,
    pub pt: POINT,
    pub lPrivate: DWORD,
}

#[repr(C)]
pub struct WNDCLASSEXW {
    pub cbSize: UINT,
    pub style: UINT,
    pub lpfnWndProc: WNDPROC,
    pub cbClsExtra: INT,
    pub cbWndExtra: INT,
    pub hInstance: HINSTANCE,
    pub hIcon: HICON,
    pub hCursor: HCURSOR,
    pub hbrBackground: HBRUSH,
    pub lpszMenuName: LPCWSTR,
    pub lpszClassName: LPCWSTR,
    pub hIconSm: HICON,
}

#[repr(C)]
pub struct CREATESTRUCTW {
    pub lpCreateParams: *mut c_void,
    pub hInstance: HINSTANCE,
    pub hMenu: HMENU,
    pub hwndParent: HWND,
    pub cy: INT,
    pub cx: INT,
    pub y: INT,
    pub x: INT,
    pub style: i32,
    pub lpszName: LPCWSTR,
    pub lpszClass: LPCWSTR,
    pub dwExStyle: DWORD,
}

#[repr(C)]
pub struct PAINTSTRUCT {
    pub hdc: HDC,
    pub fErase: BOOL,
    pub rcPaint: RECT,
    pub fRestore: BOOL,
    pub fIncUpdate: BOOL,
    pub rgbReserved: [u8; 32],
}

#[repr(C)]
pub struct GdiplusStartupInput {
    pub GdiplusVersion: u32,
    pub DebugEventCallback: *const c_void,
    pub SuppressBackgroundThread: BOOL,
    pub SuppressExternalCodecs: BOOL,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct PointF {
    pub x: f32,
    pub y: f32,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct RectF {
    pub x: f32,
    pub y: f32,
    pub w: f32,
    pub h: f32,
}

impl RectF {
    pub const fn new(x: f32, y: f32, w: f32, h: f32) -> Self {
        Self { x, y, w, h }
    }

    pub fn contains(&self, px: f32, py: f32) -> bool {
        px >= self.x && px <= self.x + self.w && py >= self.y && py <= self.y + self.h
    }
}

pub const fn argb(a: u8, r: u8, g: u8, b: u8) -> u32 {
    ((a as u32) << 24) | ((r as u32) << 16) | ((g as u32) << 8) | (b as u32)
}

pub const fn rgb_ref(r: u8, g: u8, b: u8) -> COLORREF {
    (r as u32) | ((g as u32) << 8) | ((b as u32) << 16)
}

pub fn wide_z(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(std::iter::once(0)).collect()
}

pub fn wide_no_z(s: &str) -> Vec<u16> {
    s.encode_utf16().collect()
}

pub fn ascii_z(s: &str) -> Vec<u8> {
    s.bytes().chain(std::iter::once(0)).collect()
}

#[link(name = "kernel32")]
extern "system" {
    pub fn GetModuleHandleW(lpModuleName: LPCWSTR) -> HINSTANCE;
    pub fn LoadLibraryW(lpLibFileName: LPCWSTR) -> HMODULE;
    pub fn GetProcAddress(hModule: HMODULE, lpProcName: LPCSTR) -> *mut c_void;
    pub fn FreeLibrary(hLibModule: HMODULE) -> BOOL;
}

#[link(name = "user32")]
extern "system" {
    pub fn RegisterClassExW(lpwcx: *const WNDCLASSEXW) -> ATOM;
    pub fn UnregisterClassW(lpClassName: LPCWSTR, hInstance: HINSTANCE) -> BOOL;
    pub fn CreateWindowExW(
        dwExStyle: DWORD,
        lpClassName: LPCWSTR,
        lpWindowName: LPCWSTR,
        dwStyle: DWORD,
        X: INT,
        Y: INT,
        nWidth: INT,
        nHeight: INT,
        hWndParent: HWND,
        hMenu: HMENU,
        hInstance: HINSTANCE,
        lpParam: *mut c_void,
    ) -> HWND;
    pub fn DestroyWindow(hWnd: HWND) -> BOOL;
    pub fn DestroyIcon(hIcon: HICON) -> BOOL;
    pub fn ShowWindow(hWnd: HWND, nCmdShow: INT) -> BOOL;
    pub fn UpdateWindow(hWnd: HWND) -> BOOL;
    pub fn SetForegroundWindow(hWnd: HWND) -> BOOL;
    pub fn SetFocus(hWnd: HWND) -> HWND;
    pub fn GetFocus() -> HWND;
    pub fn SetWindowPos(
        hWnd: HWND,
        hWndInsertAfter: HWND,
        X: INT,
        Y: INT,
        cx: INT,
        cy: INT,
        uFlags: UINT,
    ) -> BOOL;
    pub fn SetWindowTextW(hWnd: HWND, lpString: LPCWSTR) -> BOOL;
    pub fn GetWindowTextLengthW(hWnd: HWND) -> INT;
    pub fn GetWindowTextW(hWnd: HWND, lpString: LPWSTR, nMaxCount: INT) -> INT;
    pub fn InvalidateRect(hWnd: HWND, lpRect: *const RECT, bErase: BOOL) -> BOOL;
    pub fn BeginPaint(hWnd: HWND, lpPaint: *mut PAINTSTRUCT) -> HDC;
    pub fn EndPaint(hWnd: HWND, lpPaint: *const PAINTSTRUCT) -> BOOL;
    pub fn GetMessageW(lpMsg: *mut MSG, hWnd: HWND, wMsgFilterMin: UINT, wMsgFilterMax: UINT) -> BOOL;
    pub fn TranslateMessage(lpMsg: *const MSG) -> BOOL;
    pub fn DispatchMessageW(lpMsg: *const MSG) -> LRESULT;
    pub fn PostQuitMessage(nExitCode: INT);
    pub fn DefWindowProcW(hWnd: HWND, Msg: UINT, wParam: WPARAM, lParam: LPARAM) -> LRESULT;
    pub fn GetWindowLongPtrW(hWnd: HWND, nIndex: INT) -> isize;
    pub fn SetWindowLongPtrW(hWnd: HWND, nIndex: INT, dwNewLong: isize) -> isize;
    pub fn LoadCursorW(hInstance: HINSTANCE, lpCursorName: LPCWSTR) -> HCURSOR;
    pub fn SetCursor(hCursor: HCURSOR) -> HCURSOR;
    pub fn AdjustWindowRectEx(lpRect: *mut RECT, dwStyle: DWORD, bMenu: BOOL, dwExStyle: DWORD) -> BOOL;
    pub fn GetSystemMetrics(nIndex: INT) -> INT;
    pub fn GetKeyState(nVirtKey: INT) -> i16;
    pub fn SendMessageW(hWnd: HWND, Msg: UINT, wParam: WPARAM, lParam: LPARAM) -> LRESULT;
    pub fn MessageBoxW(hWnd: HWND, lpText: LPCWSTR, lpCaption: LPCWSTR, uType: UINT) -> INT;
}

#[link(name = "gdi32")]
extern "system" {
    pub fn CreateSolidBrush(color: COLORREF) -> HBRUSH;
    pub fn DeleteObject(ho: HGDIOBJ) -> BOOL;
    pub fn SetTextColor(hdc: HDC, color: COLORREF) -> COLORREF;
    pub fn SetBkColor(hdc: HDC, color: COLORREF) -> COLORREF;
    pub fn CreateFontW(
        cHeight: INT,
        cWidth: INT,
        cEscapement: INT,
        cOrientation: INT,
        cWeight: INT,
        bItalic: DWORD,
        bUnderline: DWORD,
        bStrikeOut: DWORD,
        iCharSet: DWORD,
        iOutPrecision: DWORD,
        iClipPrecision: DWORD,
        iQuality: DWORD,
        iPitchAndFamily: DWORD,
        pszFaceName: LPCWSTR,
    ) -> HFONT;
}

#[link(name = "shell32")]
extern "system" {
    pub fn ShellExecuteW(
        hwnd: HWND,
        lpOperation: LPCWSTR,
        lpFile: LPCWSTR,
        lpParameters: LPCWSTR,
        lpDirectory: LPCWSTR,
        nShowCmd: INT,
    ) -> HINSTANCE;
}

#[link(name = "gdiplus")]
extern "system" {
    pub fn GdiplusStartup(
        token: *mut ULONG_PTR,
        input: *const GdiplusStartupInput,
        output: *mut c_void,
    ) -> GpStatus;
    pub fn GdiplusShutdown(token: ULONG_PTR);

    pub fn GdipCreateBitmapFromScan0(
        width: INT,
        height: INT,
        stride: INT,
        format: i32,
        scan0: *mut u8,
        bitmap: *mut *mut GpBitmap,
    ) -> GpStatus;
    pub fn GdipCreateHICONFromBitmap(bitmap: *mut GpBitmap, hbmReturn: *mut HICON) -> GpStatus;
    pub fn GdipSaveImageToFile(
        image: *mut GpImage,
        filename: LPCWSTR,
        clsidEncoder: *const GUID,
        encoderParams: *const c_void,
    ) -> GpStatus;
    pub fn GdipDisposeImage(image: *mut GpImage) -> GpStatus;
    pub fn GdipGetImageGraphicsContext(image: *mut GpImage, graphics: *mut *mut GpGraphics) -> GpStatus;
    pub fn GdipCreateFromHDC(hdc: HDC, graphics: *mut *mut GpGraphics) -> GpStatus;
    pub fn GdipDeleteGraphics(graphics: *mut GpGraphics) -> GpStatus;
    pub fn GdipSetSmoothingMode(graphics: *mut GpGraphics, smoothingMode: i32) -> GpStatus;
    pub fn GdipSetTextRenderingHint(graphics: *mut GpGraphics, mode: i32) -> GpStatus;
    pub fn GdipSetInterpolationMode(graphics: *mut GpGraphics, interpolationMode: i32) -> GpStatus;
    pub fn GdipSetPixelOffsetMode(graphics: *mut GpGraphics, pixelOffsetMode: i32) -> GpStatus;
    pub fn GdipGraphicsClear(graphics: *mut GpGraphics, color: u32) -> GpStatus;
    pub fn GdipDrawImageI(graphics: *mut GpGraphics, image: *mut GpImage, x: INT, y: INT) -> GpStatus;
    pub fn GdipSaveGraphics(graphics: *mut GpGraphics, state: *mut u32) -> GpStatus;
    pub fn GdipRestoreGraphics(graphics: *mut GpGraphics, state: u32) -> GpStatus;
    pub fn GdipSetClipPath(graphics: *mut GpGraphics, path: *mut GpPath, combineMode: i32) -> GpStatus;
    pub fn GdipResetClip(graphics: *mut GpGraphics) -> GpStatus;
    pub fn GdipTranslateWorldTransform(graphics: *mut GpGraphics, dx: f32, dy: f32, order: i32) -> GpStatus;
    pub fn GdipRotateWorldTransform(graphics: *mut GpGraphics, angle: f32, order: i32) -> GpStatus;
    pub fn GdipScaleWorldTransform(graphics: *mut GpGraphics, sx: f32, sy: f32, order: i32) -> GpStatus;

    pub fn GdipCreateSolidFill(color: u32, brush: *mut *mut GpSolidFill) -> GpStatus;
    pub fn GdipCreateLineBrushFromRect(
        rect: *const RectF,
        color1: u32,
        color2: u32,
        mode: i32,
        wrapMode: i32,
        lineGradient: *mut *mut GpLineGradient,
    ) -> GpStatus;
    pub fn GdipDeleteBrush(brush: *mut GpBrush) -> GpStatus;
    pub fn GdipCreatePen1(color: u32, width: f32, unit: i32, pen: *mut *mut GpPen) -> GpStatus;
    pub fn GdipSetPenLineJoin(pen: *mut GpPen, lineJoin: i32) -> GpStatus;
    pub fn GdipDeletePen(pen: *mut GpPen) -> GpStatus;

    pub fn GdipCreatePath(fillMode: i32, path: *mut *mut GpPath) -> GpStatus;
    pub fn GdipDeletePath(path: *mut GpPath) -> GpStatus;
    pub fn GdipAddPathArc(
        path: *mut GpPath,
        x: f32,
        y: f32,
        width: f32,
        height: f32,
        startAngle: f32,
        sweepAngle: f32,
    ) -> GpStatus;
    pub fn GdipAddPathRectangle(path: *mut GpPath, x: f32, y: f32, width: f32, height: f32) -> GpStatus;
    pub fn GdipClosePathFigure(path: *mut GpPath) -> GpStatus;
    pub fn GdipFillPath(graphics: *mut GpGraphics, brush: *mut GpBrush, path: *mut GpPath) -> GpStatus;
    pub fn GdipDrawPath(graphics: *mut GpGraphics, pen: *mut GpPen, path: *mut GpPath) -> GpStatus;
    pub fn GdipFillRectangle(
        graphics: *mut GpGraphics,
        brush: *mut GpBrush,
        x: f32,
        y: f32,
        width: f32,
        height: f32,
    ) -> GpStatus;
    pub fn GdipFillEllipse(
        graphics: *mut GpGraphics,
        brush: *mut GpBrush,
        x: f32,
        y: f32,
        width: f32,
        height: f32,
    ) -> GpStatus;
    pub fn GdipDrawEllipse(
        graphics: *mut GpGraphics,
        pen: *mut GpPen,
        x: f32,
        y: f32,
        width: f32,
        height: f32,
    ) -> GpStatus;
    pub fn GdipFillPolygon(
        graphics: *mut GpGraphics,
        brush: *mut GpBrush,
        points: *const PointF,
        count: INT,
        fillMode: i32,
    ) -> GpStatus;
    pub fn GdipFillClosedCurve2(
        graphics: *mut GpGraphics,
        brush: *mut GpBrush,
        points: *const PointF,
        count: INT,
        tension: f32,
        fillMode: i32,
    ) -> GpStatus;
    pub fn GdipDrawLine(graphics: *mut GpGraphics, pen: *mut GpPen, x1: f32, y1: f32, x2: f32, y2: f32) -> GpStatus;

    pub fn GdipCreateFontFamilyFromName(
        name: LPCWSTR,
        fontCollection: *mut c_void,
        fontFamily: *mut *mut GpFontFamily,
    ) -> GpStatus;
    pub fn GdipGetGenericFontFamilySansSerif(nativeFamily: *mut *mut GpFontFamily) -> GpStatus;
    pub fn GdipDeleteFontFamily(fontFamily: *mut GpFontFamily) -> GpStatus;
    pub fn GdipCreateFont(
        fontFamily: *mut GpFontFamily,
        emSize: f32,
        style: i32,
        unit: i32,
        font: *mut *mut GpFont,
    ) -> GpStatus;
    pub fn GdipDeleteFont(font: *mut GpFont) -> GpStatus;

    pub fn GdipCreateStringFormat(
        formatAttributes: i32,
        language: u16,
        format: *mut *mut GpStringFormat,
    ) -> GpStatus;
    pub fn GdipSetStringFormatAlign(format: *mut GpStringFormat, align: i32) -> GpStatus;
    pub fn GdipSetStringFormatLineAlign(format: *mut GpStringFormat, align: i32) -> GpStatus;
    pub fn GdipSetStringFormatFlags(format: *mut GpStringFormat, flags: i32) -> GpStatus;
    pub fn GdipSetStringFormatTrimming(format: *mut GpStringFormat, trimming: i32) -> GpStatus;
    pub fn GdipDeleteStringFormat(format: *mut GpStringFormat) -> GpStatus;
    pub fn GdipDrawString(
        graphics: *mut GpGraphics,
        string: LPCWSTR,
        length: INT,
        font: *mut GpFont,
        layoutRect: *const RectF,
        stringFormat: *mut GpStringFormat,
        brush: *mut GpBrush,
    ) -> GpStatus;
    pub fn GdipAddPathString(
        path: *mut GpPath,
        string: LPCWSTR,
        length: INT,
        family: *mut GpFontFamily,
        style: i32,
        emSize: f32,
        layoutRect: *const RectF,
        format: *mut GpStringFormat,
    ) -> GpStatus;
}

/// Enable Per-Monitor DPI Awareness V2 (falling back to `SetProcessDPIAware`).
/// Must be called once at startup before any window creation.
pub unsafe fn enable_per_monitor_dpi_awareness() {
    let mod_name = wide_z("user32.dll");
    let user32 = GetModuleHandleW(mod_name.as_ptr());
    if user32.is_null() {
        return;
    }
    let fn_v2 = ascii_z("SetProcessDpiAwarenessContext");
    let proc = GetProcAddress(user32, fn_v2.as_ptr());
    if !proc.is_null() {
        let f: unsafe extern "system" fn(*mut c_void) -> BOOL = std::mem::transmute(proc);
        if f(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != 0 {
            return;
        }
    }
    let fn_legacy = ascii_z("SetProcessDPIAware");
    let proc_legacy = GetProcAddress(user32, fn_legacy.as_ptr());
    if !proc_legacy.is_null() {
        let f: unsafe extern "system" fn() -> BOOL = std::mem::transmute(proc_legacy);
        let _ = f();
    }
}

/// Query system DPI (defaults to 96 if `GetDpiForSystem` is unavailable).
pub unsafe fn get_dpi_for_system() -> u32 {
    let mod_name = wide_z("user32.dll");
    let user32 = GetModuleHandleW(mod_name.as_ptr());
    if !user32.is_null() {
        let fn_name = ascii_z("GetDpiForSystem");
        let proc = GetProcAddress(user32, fn_name.as_ptr());
        if !proc.is_null() {
            let f: unsafe extern "system" fn() -> UINT = std::mem::transmute(proc);
            let dpi = f();
            if dpi > 0 {
                return dpi;
            }
        }
    }
    96
}

/// Query window DPI (defaults to 96 if `GetDpiForWindow` is unavailable).
pub unsafe fn get_dpi_for_window(hwnd: HWND) -> u32 {
    if hwnd.is_null() {
        return get_dpi_for_system();
    }
    let mod_name = wide_z("user32.dll");
    let user32 = GetModuleHandleW(mod_name.as_ptr());
    if !user32.is_null() {
        let fn_name = ascii_z("GetDpiForWindow");
        let proc = GetProcAddress(user32, fn_name.as_ptr());
        if !proc.is_null() {
            let f: unsafe extern "system" fn(HWND) -> UINT = std::mem::transmute(proc);
            let dpi = f(hwnd);
            if dpi > 0 {
                return dpi;
            }
        }
    }
    get_dpi_for_system()
}

/// Enable Windows 10/11 immersive dark titlebar (graceful no-op if unavailable).
pub unsafe fn enable_dark_titlebar(hwnd: HWND) {
    if hwnd.is_null() {
        return;
    }
    let dll = wide_z("dwmapi.dll");
    let hmod = LoadLibraryW(dll.as_ptr());
    if hmod.is_null() {
        return;
    }
    let fn_name = ascii_z("DwmSetWindowAttribute");
    let proc = GetProcAddress(hmod, fn_name.as_ptr());
    if !proc.is_null() {
        let f: unsafe extern "system" fn(HWND, DWORD, *const c_void, DWORD) -> i32 =
            std::mem::transmute(proc);
        let dark: BOOL = 1;
        let _ = f(
            hwnd,
            DWMWA_USE_IMMERSIVE_DARK_MODE,
            &dark as *const BOOL as *const c_void,
            std::mem::size_of::<BOOL>() as DWORD,
        );
    }
    let _ = FreeLibrary(hmod);
}

pub unsafe fn get_window_text_utf8(hwnd: HWND) -> String {
    let len = GetWindowTextLengthW(hwnd);
    if len <= 0 {
        return String::new();
    }
    let mut buf = vec![0u16; (len + 1) as usize];
    let copied = GetWindowTextW(hwnd, buf.as_mut_ptr(), buf.len() as INT);
    if copied <= 0 {
        return String::new();
    }
    String::from_utf16_lossy(&buf[..copied as usize])
}

pub unsafe fn set_window_text_utf8(hwnd: HWND, text: &str) {
    let w = wide_z(text);
    SetWindowTextW(hwnd, w.as_ptr());
}

pub unsafe fn message_box(hwnd: HWND, title: &str, text: &str, flags: UINT) -> INT {
    let t = wide_z(title);
    let m = wide_z(text);
    MessageBoxW(hwnd, m.as_ptr(), t.as_ptr(), flags)
}

pub fn loword(l: usize) -> u16 {
    (l & 0xFFFF) as u16
}

pub fn hiword(l: usize) -> u16 {
    ((l >> 16) & 0xFFFF) as u16
}

pub fn get_x_lparam(lp: LPARAM) -> i32 {
    (lp & 0xFFFF) as u16 as i16 as i32
}

pub fn get_y_lparam(lp: LPARAM) -> i32 {
    ((lp >> 16) & 0xFFFF) as u16 as i16 as i32
}

pub fn null_ptr<T>() -> *mut T {
    ptr::null_mut()
}
