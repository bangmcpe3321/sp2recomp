// Pre-boot Splatoon-styled launcher menu for sp2recomp v5.5.2.
// Antialiased double-buffered GDI+ + XInput + keyboard + mouse; zero extra DLLs.
// GPL-3.0-or-later.
#include "boot_menu.h"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <gdiplus.h>
#include <xinput.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "recomp_paths.h"

namespace nx::boot_menu {
namespace {

using namespace Gdiplus;
namespace fs = std::filesystem;

constexpr int kClientW = 1024;
constexpr int kClientH = 620;
constexpr UINT_PTR kPadTimerId = 1;
constexpr wchar_t kWindowClass[] = L"SP2RecompBootMenuClass";
constexpr wchar_t kWindowTitle[] = L"SP2RECOMP — Splatoon 2 on PC v1.0.7";
constexpr float kPi = 3.14159265358979323846f;

// Splatoon-inspired dark palette
const Color kColBg          (255, 0x14, 0x12, 0x1d);  // Deep charcoal
const Color kColSquid       (255, 0x1c, 0x19, 0x28);  // Subtle wallpaper silhouette
const Color kColSquidAlt    (255, 0x20, 0x1c, 0x2e);
const Color kColOutline     (255, 0x10, 0x0c, 0x1a);  // Thick dark cartoon outline
const Color kColShadow      (140, 0x08, 0x06, 0x10);  // Soft drop shadow
const Color kColPanel       (242, 0x1d, 0x19, 0x2b);  // Translucent card container
const Color kColCard        (255, 0x23, 0x1f, 0x35);  // Dark purple-navy pill
const Color kColCardHi      (255, 0x2e, 0x29, 0x45);
const Color kColPink        (255, 0xf0, 0x2d, 0x7d);  // Hot pink active / bottom wave
const Color kColPinkDark    (255, 0xa3, 0x18, 0x52);  // Depth wave
const Color kColCyan        (255, 0x2d, 0xe2, 0xe6);
const Color kColLime        (255, 0xd4, 0xff, 0x00);  // Hero ink splat lime
const Color kColYellow      (255, 0xe2, 0xff, 0x00);  // Logo '2' & Shaders status
const Color kColBorderDim   (255, 0x3c, 0x36, 0x56);
const Color kColWhite       (255, 0xf8, 0xf8, 0xff);
const Color kColMuted       (255, 0xb2, 0xad, 0xcc);
const Color kColDarkText    (255, 0x12, 0x10, 0x1c);
const Color kColGreen       (255, 0x4a, 0xe5, 0x8b);
const Color kColAmber       (255, 0xff, 0xbf, 0x47);

enum class Panel { Main, Saves, Shaders, Options };
enum class ModeId { OfflineBots = 0, PureOffline = 1, Rustendo = 2, ShoalLan = 3 };
enum class LangId { Vietnamese = 0, English = 1, Japanese = 2 };

struct HitItem {
    RectF rc{};
    int id = 0;
};

struct SlotInfo {
    bool exists = false;
    uint64_t bytes = 0;
    std::wstring label;
};

struct CacheStats {
    uint64_t recipes = 0;
    uint64_t pipeline_bytes = 0;
    uint64_t recipe_bytes = 0;
    int cache_files = 0;
    bool has_data = false;
    fs::path best_dir;
    std::wstring short_status;
    std::wstring detail_line;
};

struct State {
    HWND hwnd = nullptr;
    bool running = true;
    bool launch_game = false;

    Panel panel = Panel::Main;
    int focus = 0;

    // Game config state
    ModeId mode = ModeId::OfflineBots;
    LangId lang = LangId::English;
    bool prompts_kbm = false;
    bool mouse_gyro = true;
    bool frame_gen = false;
    bool fsr = false;
    bool fps_hud = false;
    bool fullscreen = false;

    std::string saved_nex_server = "127.0.0.1:60000";
    std::string saved_lan_peer = "127.0.0.1";

    // Cached save / shader / account info
    fs::path save_root;
    fs::path mods_root;
    fs::path cache_root;
    SlotInfo active_save{};
    std::array<SlotInfo, 3> slots{};
    CacheStats cache{};
    bool rustendo_signed_in = false;
    std::wstring status_msg;

    // Interactive layout hits (rebuilt during paint)
    std::vector<HitItem> hits;

    // XInput edge tracking
    WORD prev_pad_buttons = 0;
    int prev_stick_x = 0;
    int prev_stick_y = 0;

    // GDI+ resources (must be destroyed before GdiplusShutdown)
    std::unique_ptr<Bitmap> back_buf;
    std::unique_ptr<FontFamily> fam_title;
    std::unique_ptr<FontFamily> fam_body;
    std::unique_ptr<Font> f_sub;
    std::unique_ptr<Font> f_hero_card;
    std::unique_ptr<Font> f_btn;
    std::unique_ptr<Font> f_body;
    std::unique_ptr<Font> f_body_bold;
    std::unique_ptr<Font> f_small;
    std::unique_ptr<Font> f_small_bold;
    std::unique_ptr<Font> f_keycap;
};

bool env_is_one(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] == '1';
}

bool env_is_set_nonzero(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] != '\0' && std::strcmp(v, "0") != 0;
}

void set_env_str(const char* name, const char* value) {
    _putenv_s(name, value ? value : "");
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(size_t(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), needed);
    return out;
}

std::wstring format_commas(uint64_t n) {
    std::wstring digits = std::to_wstring(n);
    std::wstring out;
    out.reserve(digits.size() + digits.size() / 3);
    int len = int(digits.size());
    for (int i = 0; i < len; ++i) {
        if (i > 0 && (len - i) % 3 == 0) out.push_back(L',');
        out.push_back(digits[size_t(i)]);
    }
    return out;
}

std::wstring format_kb(uint64_t bytes) {
    wchar_t buf[64];
    uint64_t kb = (bytes + 512) / 1024;
    if (kb == 0 && bytes > 0) kb = 1;
    std::swprintf(buf, 64, L"%llu KB", (unsigned long long)kb);
    return buf;
}

std::wstring format_mb(uint64_t bytes) {
    wchar_t buf[64];
    double mb = double(bytes) / (1024.0 * 1024.0);
    if (mb >= 10.0) {
        std::swprintf(buf, 64, L"%.0f MB", mb);
    } else if (mb >= 1.0) {
        std::swprintf(buf, 64, L"%.1f MB", mb);
    } else if (bytes > 0) {
        uint64_t kb = std::max<uint64_t>(1, (bytes + 512) / 1024);
        std::swprintf(buf, 64, L"%llu KB", (unsigned long long)kb);
    } else {
        return L"0 MB";
    }
    return buf;
}

std::wstring format_file_time(const fs::path& p) {
    std::error_code ec;
    auto ftime = fs::last_write_time(p, ec);
    if (ec) return L"";
    auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    std::time_t tt = std::chrono::system_clock::to_time_t(sctp);
    std::tm tm_buf{};
    if (localtime_s(&tm_buf, &tt) != 0) return L"";
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d",
                  tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                  tm_buf.tm_hour, tm_buf.tm_min);
    return buf;
}

std::string timestamp_tag() {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &tt);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                  tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    return buf;
}

bool dir_exists(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec) && !ec;
}

bool file_exists_nonempty(const fs::path& p, uint64_t* out_size = nullptr) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec) || ec) return false;
    auto sz = fs::file_size(p, ec);
    if (ec) return false;
    if (out_size) *out_size = sz;
    return sz > 0;
}

uint32_t read_u32_le(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

// Reads SP2PIPE1 header from known-pipelines-v1.bin (bytes 16..19 = record count).
uint64_t read_recipe_count(const fs::path& file, uint64_t* out_bytes = nullptr) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || ec) return 0;
    uint64_t sz = fs::file_size(file, ec);
    if (ec || sz < 24) return 0;
    if (out_bytes) *out_bytes = sz;

    std::ifstream in(file, std::ios::binary);
    if (!in) return 0;
    uint8_t hdr[24]{};
    in.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    if (in.gcount() != std::streamsize(sizeof(hdr))) return 0;
    if (std::memcmp(hdr, "SP2PIPE1", 8) != 0) return 0;
    uint32_t count = read_u32_le(hdr + 16);
    if (count > 1000000) return 0;
    return count;
}

bool is_pipeline_cache_file(const fs::path& p) {
    std::string name = p.filename().string();
    return name.rfind("pipelines_", 0) == 0 &&
           name.size() > 14 &&
           name.compare(name.size() - 4, 4, ".bin") == 0;
}

void scan_cache_dir(const fs::path& dir, CacheStats& best) {
    if (!dir_exists(dir)) return;
    std::error_code ec;
    uint64_t recipes = 0;
    uint64_t recipe_bytes = 0;
    uint64_t pipe_bytes = 0;
    int files = 0;

    fs::path recipe_file = dir / "known-pipelines-v1.bin";
    if (fs::is_regular_file(recipe_file, ec) && !ec) {
        recipes = read_recipe_count(recipe_file, &recipe_bytes);
    }
    ec.clear();
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        if (is_pipeline_cache_file(entry.path())) {
            uint64_t sz = entry.file_size(ec);
            if (!ec) {
                pipe_bytes += sz;
                ++files;
            }
        }
    }

    if (recipes == 0 && pipe_bytes == 0) return;

    // Prefer the directory with more recipes, breaking ties by larger pipeline cache.
    bool better = !best.has_data ||
                  recipes > best.recipes ||
                  (recipes == best.recipes && pipe_bytes > best.pipeline_bytes);
    if (better) {
        best.has_data = true;
        best.recipes = recipes;
        best.recipe_bytes = recipe_bytes;
        best.pipeline_bytes = pipe_bytes;
        best.cache_files = files;
        best.best_dir = dir;
    }
}

void refresh_cache_stats(State& s) {
    s.cache = {};
    scan_cache_dir(s.cache_root, s.cache);

    std::error_code ec;
    fs::path mods_cache = s.cache_root / "mods";
    if (dir_exists(mods_cache)) {
        for (const auto& entry : fs::directory_iterator(mods_cache, ec)) {
            if (ec) break;
            if (entry.is_directory(ec)) {
                scan_cache_dir(entry.path(), s.cache);
            }
        }
    }

    // Also probe %APPDATA%/sp2recomp if cache_root differs (e.g. portable override unset).
    if (const char* ap = std::getenv("APPDATA"); ap && *ap) {
        fs::path alt = fs::path(ap) / "sp2recomp";
        if (alt != s.cache_root) {
            scan_cache_dir(alt, s.cache);
            fs::path alt_mods = alt / "mods";
            if (dir_exists(alt_mods)) {
                ec.clear();
                for (const auto& entry : fs::directory_iterator(alt_mods, ec)) {
                    if (ec) break;
                    if (entry.is_directory(ec)) {
                        scan_cache_dir(entry.path(), s.cache);
                    }
                }
            }
        }
    }

    if (s.cache.has_data) {
        if (s.cache.recipes > 0 && s.cache.pipeline_bytes > 0) {
            s.cache.short_status = format_commas(s.cache.recipes) + L" recipes • " +
                                   format_mb(s.cache.pipeline_bytes) + L" ready";
        } else if (s.cache.recipes > 0) {
            s.cache.short_status = format_commas(s.cache.recipes) + L" recipes ready";
        } else {
            s.cache.short_status = format_mb(s.cache.pipeline_bytes) + L" cache ready";
        }
        s.cache.detail_line = format_commas(s.cache.recipes) + L" pipeline recipes  •  " +
                              format_mb(s.cache.pipeline_bytes) + L" Vulkan cache (" +
                              std::to_wstring(s.cache.cache_files) + L" file" +
                              (s.cache.cache_files == 1 ? L")" : L"s)");
    } else {
        s.cache.short_status = L"Warm cache on first run";
        s.cache.detail_line = L"No known-pipelines-v1.bin or pipelines_*.bin found yet.";
    }
}

void toggle_mod_dir(const fs::path& mods_root, const char* enabled_name,
                    const char* disabled_name, const char* alt_disabled_name,
                    bool enable) {
    std::error_code ec;
    if (!dir_exists(mods_root)) return;
    fs::path en = mods_root / enabled_name;
    fs::path dis = mods_root / disabled_name;
    fs::path alt = alt_disabled_name ? (mods_root / alt_disabled_name) : fs::path{};

    if (enable) {
        if (dir_exists(en)) return;
        if (dir_exists(dis)) {
            fs::rename(dis, en, ec);
        } else if (!alt.empty() && dir_exists(alt)) {
            fs::rename(alt, en, ec);
        }
    } else {
        if (!dir_exists(en)) return;
        if (!dir_exists(dis)) {
            fs::rename(en, dis, ec);
        } else if (!alt.empty() && !dir_exists(alt)) {
            fs::rename(en, alt, ec);
        }
    }
}

void refresh_saves(State& s) {
    std::error_code ec;
    fs::path active = s.save_root / "save.dat";
    s.active_save = {};
    if (fs::is_regular_file(active, ec) && !ec) {
        uint64_t sz = fs::file_size(active, ec);
        if (!ec) {
            s.active_save.exists = true;
            s.active_save.bytes = sz;
            std::wstring ts = format_file_time(active);
            s.active_save.label = L"Exists (" + format_kb(sz) + L")";
            if (!ts.empty()) s.active_save.label += L"  •  " + ts;
        }
    }
    if (!s.active_save.exists) {
        s.active_save.label = L"Fresh / New Save";
    }

    fs::path slots_dir = s.save_root / "slots";
    for (int i = 0; i < 3; ++i) {
        s.slots[i] = {};
        fs::path sp = slots_dir / ("slot" + std::to_string(i + 1) + ".dat");
        ec.clear();
        if (fs::is_regular_file(sp, ec) && !ec) {
            uint64_t sz = fs::file_size(sp, ec);
            if (!ec) {
                s.slots[i].exists = true;
                s.slots[i].bytes = sz;
                std::wstring ts = format_file_time(sp);
                s.slots[i].label = format_kb(sz);
                if (!ts.empty()) s.slots[i].label += L"  •  " + ts;
            }
        }
        if (!s.slots[i].exists) {
            s.slots[i].label = L"Empty";
        }
    }
}

bool backup_active_to_timestamp(State& s, fs::path* out_path = nullptr) {
    std::error_code ec;
    fs::path active = s.save_root / "save.dat";
    if (!fs::is_regular_file(active, ec) || ec) return false;
    fs::path slots_dir = s.save_root / "slots";
    fs::create_directories(slots_dir, ec);
    if (ec) return false;
    fs::path dst = slots_dir / ("backup_" + timestamp_tag() + ".dat");
    int suffix = 1;
    while (fs::exists(dst, ec) && !ec) {
        dst = slots_dir / ("backup_" + timestamp_tag() + "_" + std::to_string(suffix++) + ".dat");
    }
    fs::rename(active, dst, ec);
    if (ec) {
        ec.clear();
        fs::copy_file(active, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) return false;
        fs::remove(active, ec);
    }
    if (out_path) *out_path = dst;
    return true;
}

void do_backup_slot(State& s, int idx) {
    std::error_code ec;
    fs::path active = s.save_root / "save.dat";
    if (!fs::is_regular_file(active, ec) || ec) {
        s.status_msg = L"No active save.dat to back up.";
        return;
    }
    fs::path slots_dir = s.save_root / "slots";
    fs::create_directories(slots_dir, ec);
    if (ec) {
        s.status_msg = L"Failed to create slots folder.";
        return;
    }
    fs::path dst = slots_dir / ("slot" + std::to_string(idx + 1) + ".dat");
    fs::copy_file(active, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        s.status_msg = L"Backup to Slot " + std::to_wstring(idx + 1) + L" failed.";
        return;
    }
    refresh_saves(s);
    s.status_msg = L"Backed up current save.dat to Slot " + std::to_wstring(idx + 1) + L".";
}

void do_load_slot(State& s, int idx) {
    std::error_code ec;
    fs::path sp = s.save_root / "slots" / ("slot" + std::to_string(idx + 1) + ".dat");
    if (!fs::is_regular_file(sp, ec) || ec) {
        s.status_msg = L"Slot " + std::to_wstring(idx + 1) + L" is empty.";
        return;
    }
    fs::path active = s.save_root / "save.dat";
    fs::create_directories(s.save_root, ec);
    fs::path prev_backup;
    bool backed_up = backup_active_to_timestamp(s, &prev_backup);
    ec.clear();
    fs::copy_file(sp, active, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        s.status_msg = L"Failed to load Slot " + std::to_wstring(idx + 1) + L".";
        return;
    }
    refresh_saves(s);
    if (backed_up) {
        s.status_msg = L"Loaded Slot " + std::to_wstring(idx + 1) + L" (previous saved to " +
                       prev_backup.filename().wstring() + L").";
    } else {
        s.status_msg = L"Loaded Slot " + std::to_wstring(idx + 1) + L".";
    }
}

void do_fresh_save(State& s) {
    fs::path active = s.save_root / "save.dat";
    std::error_code ec;
    if (!fs::is_regular_file(active, ec) || ec) {
        s.status_msg = L"Already on a fresh / new save.";
        return;
    }
    fs::path prev_backup;
    if (!backup_active_to_timestamp(s, &prev_backup)) {
        s.status_msg = L"Failed to back up existing save.dat.";
        return;
    }
    refresh_saves(s);
    s.status_msg = L"Fresh save ready! Old save moved to " + prev_backup.filename().wstring() + L".";
}

void refresh_rustendo_status(State& s) {
    const char* ap = std::getenv("APPDATA");
    fs::path base = (ap && *ap) ? (fs::path(ap) / "sp2recomp" / "rustendo")
                                : (fs::u8path(plat::data_root()) / "rustendo");
    s.rustendo_signed_in = file_exists_nonempty(base / "tokens_live.dat");
}

void apply_mode_env(State& s) {
    switch (s.mode) {
        case ModeId::OfflineBots:
            set_env_str("NX_LOCAL_NEX_SERVER",
                        s.saved_nex_server.empty() ? "127.0.0.1:60000" : s.saved_nex_server.c_str());
            set_env_str("NX_VERSUS_RECON_BOTS", "1");
            set_env_str("NX_LAN_PEER", "");
            set_env_str("NX_RUSTENDO", "");
            break;
        case ModeId::PureOffline:
            set_env_str("NX_LOCAL_NEX_SERVER", "");
            set_env_str("NX_VERSUS_RECON_BOTS", "");
            set_env_str("NX_LAN_PEER", "");
            set_env_str("NX_RUSTENDO", "");
            break;
        case ModeId::Rustendo:
            set_env_str("NX_RUSTENDO", "1");
            set_env_str("NX_LOCAL_NEX_SERVER", "");
            set_env_str("NX_VERSUS_RECON_BOTS", "");
            set_env_str("NX_LAN_PEER", "");
            break;
        case ModeId::ShoalLan:
            set_env_str("NX_LAN_PEER",
                        s.saved_lan_peer.empty() ? "127.0.0.1" : s.saved_lan_peer.c_str());
            set_env_str("NX_LOCAL_NEX_SERVER", "");
            set_env_str("NX_VERSUS_RECON_BOTS", "");
            set_env_str("NX_RUSTENDO", "");
            break;
    }
}

void apply_lang_env(State& s) {
    switch (s.lang) {
        case LangId::Vietnamese:
            set_env_str("NX_LANGUAGE", "en-US");
            toggle_mod_dir(s.mods_root, "vn-phase1", ".vn-phase1", ".vn-phase1-disabled", true);
            break;
        case LangId::English:
            set_env_str("NX_LANGUAGE", "en-US");
            toggle_mod_dir(s.mods_root, "vn-phase1", ".vn-phase1", ".vn-phase1-disabled", false);
            break;
        case LangId::Japanese:
            set_env_str("NX_LANGUAGE", "ja");
            toggle_mod_dir(s.mods_root, "vn-phase1", ".vn-phase1", ".vn-phase1-disabled", false);
            break;
    }
}

void apply_prompts_env(State& s) {
    toggle_mod_dir(s.mods_root, "prompts-pc", ".prompts-pc", ".prompts-pc-disabled", s.prompts_kbm);
}

void apply_option_env(State& s) {
    set_env_str("NX_MOUSE_GYRO", s.mouse_gyro ? "1" : "0");
    set_env_str("NX_FRAME_GEN", s.frame_gen ? "1" : "0");
    set_env_str("NX_FSR", s.fsr ? "1" : "0");
    set_env_str("NX_FPS_OVERLAY", s.fps_hud ? "1" : "0");
    set_env_str("NX_FULLSCREEN", s.fullscreen ? "1" : "0");
}

void init_state_from_env(State& s) {
    s.save_root = fs::u8path(plat::save_root());
    s.mods_root = plat::mods_root();
    s.cache_root = fs::u8path(plat::cache_root());

    if (const char* nex = std::getenv("NX_LOCAL_NEX_SERVER"); nex && *nex)
        s.saved_nex_server = nex;
    if (const char* peer = std::getenv("NX_LAN_PEER"); peer && *peer)
        s.saved_lan_peer = peer;

    if (env_is_set_nonzero("NX_RUSTENDO")) {
        s.mode = ModeId::Rustendo;
    } else if (const char* peer = std::getenv("NX_LAN_PEER"); peer && *peer) {
        s.mode = ModeId::ShoalLan;
    } else if (const char* nex = std::getenv("NX_LOCAL_NEX_SERVER"); nex && *nex) {
        s.mode = ModeId::OfflineBots;
    } else {
        s.mode = ModeId::PureOffline;
    }

    if (dir_exists(s.mods_root / "vn-phase1")) {
        s.lang = LangId::Vietnamese;
    } else if (const char* l = std::getenv("NX_LANGUAGE");
               l && (std::strncmp(l, "ja", 2) == 0)) {
        s.lang = LangId::Japanese;
    } else {
        s.lang = LangId::English;
    }

    s.prompts_kbm = dir_exists(s.mods_root / "prompts-pc");

    const char* gyro = std::getenv("NX_MOUSE_GYRO");
    s.mouse_gyro = !(gyro && gyro[0] == '0');
    s.frame_gen = env_is_one("NX_FRAME_GEN");
    s.fsr = env_is_one("NX_FSR");
    s.fps_hud = env_is_one("NX_FPS_OVERLAY");
    s.fullscreen = env_is_one("NX_FULLSCREEN");

    refresh_saves(s);
    refresh_cache_stats(s);
    refresh_rustendo_status(s);
}

const wchar_t* mode_short_label(ModeId m) {
    switch (m) {
        case ModeId::OfflineBots: return L"4v4 AI Bots";
        case ModeId::PureOffline: return L"Pure Offline";
        case ModeId::Rustendo:    return L"Rustendo Online";
        case ModeId::ShoalLan:    return L"Shoal LAN";
    }
    return L"";
}

const wchar_t* lang_label(LangId l) {
    switch (l) {
        case LangId::Vietnamese: return L"Tiếng Việt";
        case LangId::English:    return L"English (US)";
        case LangId::Japanese:   return L"日本語";
    }
    return L"";
}

std::wstring build_hero_subtitle(const State& s) {
    return std::wstring(L"Mode: ") + mode_short_label(s.mode) +
           L"  •  " + lang_label(s.lang) +
           L"  •  " + (s.prompts_kbm ? L"KBM" : L"Switch") +
           L"  •  Gyro " + (s.mouse_gyro ? L"ON" : L"OFF") +
           (s.frame_gen ? L"  •  FSR3 FG" : L"");
}

// ---- GDI+ Helpers ----

void build_round_rect(GraphicsPath& path, const RectF& r, float radius) {
    float max_r = std::min(r.Width, r.Height) * 0.5f;
    float rad = std::min(radius, max_r);
    if (rad <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    float d = rad * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void draw_pill(Graphics& g, const RectF& r, float radius, const Color& fill,
               const Color& border, float border_w, bool shadow = true,
               const Color* inner_rim = nullptr, float inner_w = 0.0f) {
    if (shadow) {
        RectF sr(r.X, r.Y + 4.5f, r.Width, r.Height);
        GraphicsPath sp;
        build_round_rect(sp, sr, radius);
        SolidBrush sb(kColShadow);
        g.FillPath(&sb, &sp);
    }

    GraphicsPath path;
    build_round_rect(path, r, radius);
    SolidBrush fb(fill);
    g.FillPath(&fb, &path);

    if (inner_rim && inner_w > 0.0f) {
        float inset = border_w * 0.5f + inner_w * 0.5f - 0.5f;
        RectF ir(r.X + inset, r.Y + inset,
                 std::max(1.0f, r.Width - inset * 2.0f),
                 std::max(1.0f, r.Height - inset * 2.0f));
        GraphicsPath ip;
        build_round_rect(ip, ir, std::max(1.0f, radius - inset));
        Pen ipen(*inner_rim, inner_w);
        ipen.SetLineJoin(LineJoinRound);
        g.DrawPath(&ipen, &ip);
    }

    if (border_w > 0.0f) {
        Pen bp(border, border_w);
        bp.SetLineJoin(LineJoinRound);
        g.DrawPath(&bp, &path);
    }
}

void draw_text_gdi(Graphics& g, const std::wstring& txt, const Font& font,
                   const RectF& rc, const Color& color,
                   StringAlignment halign, StringAlignment valign,
                   bool wrap = false) {
    StringFormat fmt;
    fmt.SetAlignment(halign);
    fmt.SetLineAlignment(valign);
    if (!wrap) {
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    }
    SolidBrush br(color);
    g.DrawString(txt.c_str(), int(txt.size()), &font, rc, &fmt, &br);
}

void draw_outlined_text(Graphics& g, const std::wstring& txt,
                        const FontFamily& fam, INT style, float em_size,
                        const RectF& rc, const Color& fill,
                        const Color& outline, float outline_w,
                        StringAlignment halign, StringAlignment valign,
                        float shadow_dy = 3.0f) {
    StringFormat fmt;
    fmt.SetAlignment(halign);
    fmt.SetLineAlignment(valign);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);

    if (shadow_dy > 0.0f) {
        GraphicsPath sp;
        RectF src(rc.X, rc.Y + shadow_dy, rc.Width, rc.Height);
        sp.AddString(txt.c_str(), int(txt.size()), &fam, style, em_size, src, &fmt);
        Pen s_pen(kColShadow, outline_w + 1.0f);
        s_pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&s_pen, &sp);
        SolidBrush sb(kColShadow);
        g.FillPath(&sb, &sp);
    }

    GraphicsPath path;
    path.AddString(txt.c_str(), int(txt.size()), &fam, style, em_size, rc, &fmt);
    if (outline_w > 0.0f) {
        Pen pen(outline, outline_w);
        pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&pen, &path);
    }
    SolidBrush fb(fill);
    g.FillPath(&fb, &path);
}

void draw_squid_icon(Graphics& g, float cx, float cy, float scale,
                     float angle_deg, const Color& col) {
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.RotateTransform(angle_deg);
    g.ScaleTransform(scale, scale);

    SolidBrush br(col);

    // Classic Splatoon squid arrow mantle
    PointF head[] = {
        {0.0f, -26.0f}, {19.0f, 1.0f}, {11.0f, 5.0f},
        {9.0f, 11.0f}, {-9.0f, 11.0f}, {-11.0f, 5.0f}, {-19.0f, 1.0f}
    };
    g.FillClosedCurve(&br, head, 7, FillModeAlternate, 0.25f);

    // Four sleek tentacles
    PointF t1[] = {{-10.0f, 9.0f}, {-6.5f, 9.0f}, {-11.0f, 25.0f}, {-14.5f, 22.0f}};
    PointF t2[] = {{10.0f, 9.0f}, {6.5f, 9.0f}, {11.0f, 25.0f}, {14.5f, 22.0f}};
    PointF t3[] = {{-4.0f, 10.0f}, {-1.0f, 10.0f}, {-2.5f, 23.0f}, {-5.5f, 21.5f}};
    PointF t4[] = {{4.0f, 10.0f}, {1.0f, 10.0f}, {2.5f, 23.0f}, {5.5f, 21.5f}};
    g.FillPolygon(&br, t1, 4);
    g.FillPolygon(&br, t2, 4);
    g.FillPolygon(&br, t3, 4);
    g.FillPolygon(&br, t4, 4);

    g.Restore(st);
}

void draw_ink_splat_badge(Graphics& g, float cx, float cy, float radius, bool is_new_save) {
    GraphicsPath splat;
    constexpr int kPts = 48;
    std::array<PointF, kPts> pts{};
    for (int i = 0; i < kPts; ++i) {
        float a = (float(i) / float(kPts)) * 2.0f * kPi;
        // Organic irregular ink-splat wobble
        float r = radius * (0.86f
                            + 0.16f * std::sin(a * 5.0f + 0.4f)
                            + 0.11f * std::cos(a * 7.0f - 0.9f)
                            + 0.06f * std::sin(a * 11.0f + 1.3f));
        pts[size_t(i)] = PointF(cx + std::cos(a) * r, cy + std::sin(a) * r);
    }
    splat.AddClosedCurve(pts.data(), kPts, 0.35f);

    // Shadow
    GraphicsState st = g.Save();
    g.TranslateTransform(0.0f, 3.0f);
    SolidBrush sh_br(kColShadow);
    g.FillPath(&sh_br, &splat);
    g.Restore(st);

    // Satellite droplets
    auto drop = [&](float ox, float oy, float dr) {
        SolidBrush lb(kColLime);
        Pen op(kColOutline, 3.0f);
        g.FillEllipse(&lb, cx + ox - dr, cy + oy - dr, dr * 2.0f, dr * 2.0f);
        g.DrawEllipse(&op, cx + ox - dr, cy + oy - dr, dr * 2.0f, dr * 2.0f);
    };
    drop(radius * 0.95f, -radius * 0.72f, 5.5f);
    drop(-radius * 0.98f, radius * 0.65f, 4.5f);
    drop(radius * 0.75f, radius * 0.92f, 3.5f);

    // Main lime splat fill + dark cartoon stroke
    SolidBrush lime_br(kColLime);
    g.FillPath(&lime_br, &splat);
    Pen outline_pen(kColOutline, 4.0f);
    outline_pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&outline_pen, &splat);

    // Bold '+' (new save) or '▶' (continue) glyph centered inside splat
    if (is_new_save) {
        float arm = radius * 0.38f;
        float thick = 8.0f;
        RectF hbar(cx - arm, cy - thick * 0.5f, arm * 2.0f, thick);
        RectF vbar(cx - thick * 0.5f, cy - arm, thick, arm * 2.0f);
        GraphicsPath hp, vp;
        build_round_rect(hp, hbar, thick * 0.4f);
        build_round_rect(vp, vbar, thick * 0.4f);
        SolidBrush db(kColOutline);
        g.FillPath(&db, &hp);
        g.FillPath(&db, &vp);
    } else {
        float s = radius * 0.36f;
        PointF tri[3] = {
            {cx - s * 0.68f, cy - s * 0.92f},
            {cx + s * 1.05f, cy},
            {cx - s * 0.68f, cy + s * 0.92f}
        };
        GraphicsPath tp;
        tp.AddPolygon(tri, 3);
        SolidBrush db(kColOutline);
        g.FillPath(&db, &tp);
        Pen round_join(kColOutline, 4.5f);
        round_join.SetLineJoin(LineJoinRound);
        g.DrawPath(&round_join, &tp);
    }
}

void draw_background(Graphics& g) {
    // Deep charcoal base
    g.Clear(kColBg);

    // Diagonal tiled squid silhouette wallpaper
    const float spacing_x = 128.0f;
    const float spacing_y = 104.0f;
    for (int row = -1; row < 8; ++row) {
        float y = float(row) * spacing_y + 20.0f;
        float offset_x = (row % 2 == 0) ? 0.0f : spacing_x * 0.5f;
        for (int col = -1; col < 10; ++col) {
            float x = float(col) * spacing_x + offset_x;
            float angle = ((row + col) % 2 == 0) ? -22.0f : 18.0f;
            float scale = ((row * 3 + col) % 3 == 0) ? 0.95f : 0.78f;
            const Color& c = ((row + col) % 2 == 0) ? kColSquid : kColSquidAlt;
            draw_squid_icon(g, x, y, scale, angle, c);
        }
    }

    // Subtle neon accent dots for depth
    auto dot = [&](float x, float y, float r, BYTE a, BYTE rr, BYTE gg, BYTE bb) {
        SolidBrush b(Color(a, rr, gg, bb));
        g.FillEllipse(&b, x - r, y - r, r * 2.0f, r * 2.0f);
    };
    dot(76.0f, 92.0f, 8.0f, 95, 0xd4, 0xff, 0x00);
    dot(948.0f, 76.0f, 10.0f, 90, 0xf0, 0x2d, 0x7d);
    dot(920.0f, 114.0f, 5.0f, 110, 0x2d, 0xe2, 0xe6);
    dot(64.0f, 340.0f, 12.0f, 70, 0x2d, 0xe2, 0xe6);
    dot(958.0f, 310.0f, 14.0f, 65, 0xe2, 0xff, 0x00);
    dot(102.0f, 376.0f, 6.0f, 85, 0xf0, 0x2d, 0x7d);

    // Jagged hot-pink ink-spike wave along the bottom edge (2 layers for depth)
    std::vector<PointF> back_wave;
    std::vector<PointF> front_wave;
    back_wave.reserve(40);
    front_wave.reserve(44);

    // Depth wave (darker magenta)
    const int b_segs = 28;
    for (int i = 0; i <= b_segs; ++i) {
        float t = float(i) / float(b_segs);
        float x = t * float(kClientW);
        float spike = (i % 2 == 0) ? -14.0f : 10.0f;
        float wave = 6.0f * std::sin(t * kPi * 3.0f + 0.5f);
        back_wave.push_back(PointF(x, 548.0f + spike + wave));
    }
    back_wave.push_back(PointF(float(kClientW), float(kClientH)));
    back_wave.push_back(PointF(0.0f, float(kClientH)));
    SolidBrush back_br(kColPinkDark);
    g.FillPolygon(&back_br, back_wave.data(), int(back_wave.size()));

    // Front bright hot-pink jagged spikes
    const int f_segs = 32;
    for (int i = 0; i <= f_segs; ++i) {
        float t = float(i) / float(f_segs);
        float x = t * float(kClientW);
        float h_mod = std::sin(float(i) * 1.9f) * 5.0f;
        float spike = (i % 2 == 0) ? (-13.0f - std::fabs(h_mod)) : (11.0f + h_mod * 0.4f);
        front_wave.push_back(PointF(x, 560.0f + spike));
    }
    front_wave.push_back(PointF(float(kClientW), float(kClientH)));
    front_wave.push_back(PointF(0.0f, float(kClientH)));

    GraphicsPath fw_path;
    fw_path.AddPolygon(front_wave.data(), int(front_wave.size()));
    Pen fw_outline(kColOutline, 5.0f);
    fw_outline.SetLineJoin(LineJoinRound);
    g.DrawPath(&fw_outline, &fw_path);
    SolidBrush front_br(kColPink);
    g.FillPath(&front_br, &fw_path);
}

void draw_logo(Graphics& g, const State& s, bool compact) {
    float cx = float(kClientW) * 0.5f;
    float cy = compact ? 44.0f : 102.0f;
    float em = compact ? 42.0f : 76.0f;
    float stroke = compact ? 7.0f : 11.0f;

    struct Part {
        const wchar_t* text;
        Color color;
    };
    const Part parts[3] = {
        {L"SP",     kColWhite},
        {L"2",      kColYellow},
        {L"RECOMP", kColCyan},
    };

    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);

    Font measure_font(s.fam_title.get(), em, FontStyleBold, UnitPixel);
    float widths[3]{};
    float total_w = 0.0f;
    for (int i = 0; i < 3; ++i) {
        RectF bound;
        g.MeasureString(parts[i].text, -1, &measure_font, PointF(0.0f, 0.0f), &fmt, &bound);
        widths[i] = bound.Width;
        total_w += bound.Width;
    }

    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.RotateTransform(compact ? -1.4f : -2.5f);

    float start_x = -total_w * 0.5f;
    float base_y = -em * 0.58f;

    // Pass 1: thick shadow + dark cartoon outline behind ALL letters so joins overlap cleanly
    GraphicsPath combined;
    float x = start_x;
    for (int i = 0; i < 3; ++i) {
        combined.AddString(parts[i].text, -1, s.fam_title.get(), FontStyleBold,
                           em, PointF(x, base_y), &fmt);
        x += widths[i];
    }

    GraphicsState sh = g.Save();
    g.TranslateTransform(0.0f, compact ? 4.0f : 6.0f);
    Pen sh_pen(kColShadow, stroke + 2.0f);
    sh_pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&sh_pen, &combined);
    SolidBrush sh_br(kColShadow);
    g.FillPath(&sh_br, &combined);
    g.Restore(sh);

    Pen out_pen(kColOutline, stroke);
    out_pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&out_pen, &combined);

    // Pass 2: vibrant multicolor fill
    x = start_x;
    for (int i = 0; i < 3; ++i) {
        GraphicsPath gp;
        gp.AddString(parts[i].text, -1, s.fam_title.get(), FontStyleBold,
                     em, PointF(x, base_y), &fmt);
        SolidBrush fb(parts[i].color);
        g.FillPath(&fb, &gp);
        x += widths[i];
    }

    g.Restore(st);

    if (!compact) {
        RectF sub_rc(0.0f, 146.0f, float(kClientW), 28.0f);
        draw_outlined_text(g, L"Splatoon 2 on PC  •  v1.0.7",
                           *s.fam_body, FontStyleBold, 17.5f, sub_rc,
                           kColWhite, kColOutline, 4.0f,
                           StringAlignmentCenter, StringAlignmentCenter, 2.0f);
    }
}

void draw_keycap_bar(Graphics& g, const State& s,
                     const wchar_t* k1, const wchar_t* l1,
                     const wchar_t* k2, const wchar_t* l2,
                     const wchar_t* k3, const wchar_t* l3) {
    struct Entry { const wchar_t* key; const wchar_t* lbl; };
    const Entry items[3] = {{k1, l1}, {k2, l2}, {k3, l3}};

    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);

    float cap_w[3]{};
    float lbl_w[3]{};
    float total_w = 0.0f;
    for (int i = 0; i < 3; ++i) {
        RectF bk, bl;
        g.MeasureString(items[i].key, -1, s.f_keycap.get(), PointF(0, 0), &fmt, &bk);
        g.MeasureString(items[i].lbl, -1, s.f_small_bold.get(), PointF(0, 0), &fmt, &bl);
        cap_w[i] = std::max(30.0f, bk.Width + 18.0f);
        lbl_w[i] = bl.Width + 4.0f;
        total_w += cap_w[i] + 8.0f + lbl_w[i];
        if (i < 2) total_w += 28.0f;
    }

    float x = (float(kClientW) - total_w) * 0.5f;
    const float y = 576.0f;
    const float h = 28.0f;
    for (int i = 0; i < 3; ++i) {
        RectF cap_rc(x, y, cap_w[i], h);
        draw_pill(g, cap_rc, 7.0f, kColBg, kColWhite, 2.0f, true);
        draw_text_gdi(g, items[i].key, *s.f_keycap, cap_rc, kColWhite,
                      StringAlignmentCenter, StringAlignmentCenter);
        x += cap_w[i] + 8.0f;

        RectF lbl_rc(x, y, lbl_w[i] + 6.0f, h);
        draw_outlined_text(g, items[i].lbl, *s.fam_body, FontStyleBold, 14.5f,
                           lbl_rc, kColWhite, kColOutline, 3.8f,
                           StringAlignmentNear, StringAlignmentCenter, 1.5f);
        x += lbl_w[i] + 28.0f;
    }
}

void draw_main_panel(Graphics& g, State& s) {
    draw_logo(g, s, false);

    // Big rounded hero card (focus id 0)
    const RectF hero_rc(182.0f, 212.0f, 660.0f, 128.0f);
    const bool hero_focus = (s.focus == 0);
    const bool is_new_save = !s.active_save.exists;

    if (hero_focus) {
        RectF glow_rc(hero_rc.X - 4.0f, hero_rc.Y - 4.0f,
                      hero_rc.Width + 8.0f, hero_rc.Height + 8.0f);
        draw_pill(g, glow_rc, 30.0f, Color(0, 0, 0, 0), kColPink, 7.0f, false);
        draw_pill(g, hero_rc, 26.0f, kColCardHi, kColPink, 4.5f, true, &kColWhite, 2.8f);
    } else {
        draw_pill(g, hero_rc, 26.0f, kColCard, kColOutline, 4.5f, true, &kColBorderDim, 1.5f);
    }

    // Left lime-yellow ink splat badge
    draw_ink_splat_badge(g, hero_rc.X + 78.0f, hero_rc.Y + hero_rc.Height * 0.5f,
                         40.0f, is_new_save);

    // Hero title + live subtitle
    std::wstring hero_title = is_new_save ? L"Start a New Save" : L"Continue";
    RectF title_rc(hero_rc.X + 144.0f, hero_rc.Y + 24.0f, hero_rc.Width - 166.0f, 48.0f);
    draw_outlined_text(g, hero_title, *s.fam_title, FontStyleBold, 34.0f,
                       title_rc, hero_focus ? kColYellow : kColWhite,
                       kColOutline, 5.5f,
                       StringAlignmentNear, StringAlignmentCenter, 2.5f);

    RectF sub_rc(hero_rc.X + 146.0f, hero_rc.Y + 74.0f, hero_rc.Width - 168.0f, 30.0f);
    draw_text_gdi(g, build_hero_subtitle(s), *s.f_body_bold, sub_rc,
                  hero_focus ? kColWhite : kColMuted,
                  StringAlignmentNear, StringAlignmentCenter);

    s.hits.push_back({hero_rc, 0});

    // 4 Sleek pill buttons: Save Files | Shaders | Options | Exit
    const wchar_t* labels[4] = {L"Save Files", L"Shaders", L"Options", L"Exit"};
    const float btn_w = 190.0f;
    const float gap = 22.0f;
    const float total_w = btn_w * 4.0f + gap * 3.0f;
    float x = (float(kClientW) - total_w) * 0.5f;
    const float y = 394.0f;
    const float h = 64.0f;

    for (int i = 0; i < 4; ++i) {
        int id = i + 1;
        RectF rc(x, y, btn_w, h);
        bool focused = (s.focus == id);
        if (focused) {
            draw_pill(g, rc, 32.0f, kColPink, kColOutline, 4.0f, true, &kColWhite, 3.5f);
        } else {
            draw_pill(g, rc, 32.0f, kColCard, kColOutline, 4.0f, true, &kColBorderDim, 1.2f);
        }
        draw_outlined_text(g, labels[i], *s.fam_body, FontStyleBold, 21.0f,
                           rc, kColWhite, kColOutline, 4.0f,
                           StringAlignmentCenter, StringAlignmentCenter, 1.5f);
        s.hits.push_back({rc, id});

        // Live shader/pipeline cache caption right under Shaders button
        if (i == 1) {
            RectF stat_rc(x - 42.0f, y + h + 8.0f, btn_w + 84.0f, 26.0f);
            draw_outlined_text(g, s.cache.short_status, *s.fam_body, FontStyleBold, 13.5f,
                               stat_rc, s.cache.has_data ? kColYellow : kColMuted,
                               kColOutline, 3.5f,
                               StringAlignmentCenter, StringAlignmentCenter, 1.2f);
        }
        x += btn_w + gap;
    }

    draw_keycap_bar(g, s,
                    L"↑↓", L"Choose",
                    L"ENTER", L"Select",
                    L"ESC", L"Quit");
}

void draw_panel_header(Graphics& g, const State& s, const std::wstring& title, const Color& accent) {
    draw_logo(g, s, true);
    RectF sub_rc(0.0f, 76.0f, float(kClientW), 32.0f);
    draw_outlined_text(g, title, *s.fam_title, FontStyleBold, 22.0f,
                       sub_rc, accent, kColOutline, 5.0f,
                       StringAlignmentCenter, StringAlignmentCenter, 2.0f);
}

void draw_action_pill(Graphics& g, State& s, const RectF& rc, int id,
                      const std::wstring& label, bool focused,
                      const Color& active_fill) {
    if (focused) {
        draw_pill(g, rc, rc.Height * 0.5f, active_fill, kColOutline, 3.5f, true, &kColWhite, 2.8f);
    } else {
        draw_pill(g, rc, rc.Height * 0.5f, kColCard, kColOutline, 3.0f, true, &kColBorderDim, 1.2f);
    }
    const Color txt_col = (focused && (active_fill.GetG() > 210 && active_fill.GetR() > 180))
                          ? kColDarkText : kColWhite;
    draw_text_gdi(g, label, *s.f_body_bold, rc, txt_col,
                  StringAlignmentCenter, StringAlignmentCenter);
    s.hits.push_back({rc, id});
}

void draw_saves_panel(Graphics& g, State& s) {
    draw_panel_header(g, s, L"SAVE FILES", kColCyan);

    RectF box(80.0f, 118.0f, float(kClientW) - 160.0f, 412.0f);
    draw_pill(g, box, 24.0f, kColPanel, kColOutline, 4.0f, true, &kColBorderDim, 1.2f);

    // Active save banner
    RectF act(108.0f, 138.0f, float(kClientW) - 216.0f, 52.0f);
    draw_pill(g, act, 16.0f, kColCard, kColCyan, 2.5f, false);
    RectF act_l(132.0f, 138.0f, 220.0f, 52.0f);
    RectF act_r(360.0f, 138.0f, float(kClientW) - 492.0f, 52.0f);
    draw_text_gdi(g, L"Active save.dat", *s.f_body_bold, act_l, kColCyan,
                  StringAlignmentNear, StringAlignmentCenter);
    draw_text_gdi(g, s.active_save.label, *s.f_body_bold, act_r,
                  s.active_save.exists ? kColGreen : kColAmber,
                  StringAlignmentFar, StringAlignmentCenter);

    // 3 Slots
    for (int i = 0; i < 3; ++i) {
        float y = 204.0f + float(i) * 62.0f;
        RectF row(108.0f, y, float(kClientW) - 216.0f, 50.0f);
        draw_pill(g, row, 15.0f, kColCard, kColOutline, 2.5f, false, &kColBorderDim, 1.0f);

        RectF lbl(132.0f, y, 110.0f, 50.0f);
        RectF info(242.0f, y, 360.0f, 50.0f);
        draw_text_gdi(g, L"Slot " + std::to_wstring(i + 1), *s.f_body_bold, lbl, kColWhite,
                      StringAlignmentNear, StringAlignmentCenter);
        draw_text_gdi(g, s.slots[i].label, *s.f_body, info,
                      s.slots[i].exists ? kColLime : kColMuted,
                      StringAlignmentNear, StringAlignmentCenter);

        RectF bkp_rc(622.0f, y + 6.0f, 134.0f, 38.0f);
        RectF ld_rc(768.0f, y + 6.0f, 134.0f, 38.0f);
        draw_action_pill(g, s, bkp_rc, i * 2, L"Backup", s.focus == i * 2, kColPink);
        draw_action_pill(g, s, ld_rc, i * 2 + 1, L"Load Slot", s.focus == i * 2 + 1, kColLime);
    }

    // Fresh New Save + Back
    RectF fresh_rc(108.0f, 404.0f, 312.0f, 48.0f);
    draw_action_pill(g, s, fresh_rc, 6, L"Start Fresh New Save", s.focus == 6, kColPink);

    RectF back_rc(float(kClientW) - 268.0f, 404.0f, 160.0f, 48.0f);
    draw_action_pill(g, s, back_rc, 7, L"← Back", s.focus == 7, kColCyan);

    // Status message
    RectF msg_rc(108.0f, 464.0f, float(kClientW) - 216.0f, 54.0f);
    std::wstring note = s.status_msg.empty()
        ? (L"Slots stored safely in " + s.save_root.wstring() + L"\\slots  (never deletes saves)")
        : s.status_msg;
    draw_text_gdi(g, note, *s.f_small_bold, msg_rc,
                  s.status_msg.empty() ? kColMuted : kColLime,
                  StringAlignmentCenter, StringAlignmentCenter, true);

    draw_keycap_bar(g, s,
                    L"↑↓←→", L"Choose",
                    L"ENTER", L"Apply",
                    L"ESC", L"Back");
}

void draw_shaders_mode_panel(Graphics& g, State& s) {
    draw_panel_header(g, s, L"SHADERS & MODE", kColYellow);

    RectF box(80.0f, 118.0f, float(kClientW) - 160.0f, 412.0f);
    draw_pill(g, box, 24.0f, kColPanel, kColOutline, 4.0f, true, &kColBorderDim, 1.2f);

    // Top warm cache status banner
    RectF cache_rc(108.0f, 136.0f, float(kClientW) - 216.0f, 70.0f);
    draw_pill(g, cache_rc, 18.0f, kColCard, kColYellow, 2.5f, false);
    RectF c_title(132.0f, 144.0f, float(kClientW) - 264.0f, 26.0f);
    RectF c_sub(132.0f, 172.0f, float(kClientW) - 264.0f, 24.0f);
    draw_text_gdi(g, L"Pipeline & Shader Cache  —  " + s.cache.detail_line,
                  *s.f_body_bold, c_title, kColYellow,
                  StringAlignmentNear, StringAlignmentCenter);
    std::wstring cache_dir_txt = s.cache.has_data
        ? (L"Source: " + s.cache.best_dir.wstring())
        : (L"Cache root: " + s.cache_root.wstring());
    draw_text_gdi(g, cache_dir_txt, *s.f_small, c_sub, kColMuted,
                  StringAlignmentNear, StringAlignmentCenter);

    // Mode switcher rows (ids 0..3)
    struct ModeEntry {
        ModeId id;
        std::wstring title;
        std::wstring desc;
    };
    const std::wstring rustendo_desc = s.rustendo_signed_in
        ? L"NX_RUSTENDO=1  •  Signed in (tokens_live.dat found)"
        : L"NX_RUSTENDO=1  •  Not signed in (no tokens_live.dat)";
    const ModeEntry entries[4] = {
        {ModeId::OfflineBots, L"Offline + 4v4 AI Bots",
         L"Local NEX (" + utf8_to_wide(s.saved_nex_server) + L") + NX_VERSUS_RECON_BOTS=1"},
        {ModeId::PureOffline, L"Pure Offline",
         L"Single-player / Octo / Hero Mode — no local NEX, LAN, or Rustendo hooks"},
        {ModeId::Rustendo, L"Rustendo Online (Hexa)", rustendo_desc},
        {ModeId::ShoalLan, L"Shoal LAN",
         L"Local wireless/LAN peer: " + utf8_to_wide(s.saved_lan_peer)},
    };

    for (int i = 0; i < 4; ++i) {
        float y = 220.0f + float(i) * 62.0f;
        RectF rc(108.0f, y, float(kClientW) - 216.0f, 52.0f);
        bool focused = (s.focus == i);
        bool active = (s.mode == entries[i].id);

        if (focused) {
            draw_pill(g, rc, 18.0f, kColPink, kColOutline, 3.5f, true, &kColWhite, 2.8f);
        } else {
            draw_pill(g, rc, 18.0f, kColCard, active ? kColLime : kColOutline,
                      active ? 3.0f : 2.5f, false, &kColBorderDim, active ? 0.0f : 1.0f);
        }

        RectF t_rc(134.0f, y + 6.0f, float(kClientW) - 380.0f, 24.0f);
        RectF d_rc(134.0f, y + 29.0f, float(kClientW) - 380.0f, 18.0f);
        draw_text_gdi(g, entries[i].title, *s.f_body_bold, t_rc,
                      focused ? kColWhite : (active ? kColLime : kColWhite),
                      StringAlignmentNear, StringAlignmentCenter);
        draw_text_gdi(g, entries[i].desc, *s.f_small, d_rc,
                      focused ? Color(255, 0xff, 0xe4, 0xf0) : kColMuted,
                      StringAlignmentNear, StringAlignmentCenter);

        if (active) {
            RectF badge(float(kClientW) - 228.0f, y + 12.0f, 98.0f, 28.0f);
            draw_pill(g, badge, 14.0f, kColLime, kColOutline, 2.0f, false);
            draw_text_gdi(g, L"ACTIVE", *s.f_small_bold, badge, kColDarkText,
                          StringAlignmentCenter, StringAlignmentCenter);
        }
        s.hits.push_back({rc, i});
    }

    RectF back_rc(float(kClientW) * 0.5f - 90.0f, 474.0f, 180.0f, 44.0f);
    draw_action_pill(g, s, back_rc, 4, L"← Back", s.focus == 4, kColPink);

    draw_keycap_bar(g, s,
                    L"↑↓", L"Choose",
                    L"ENTER", L"Select Mode",
                    L"ESC", L"Back");
}

void draw_options_panel(Graphics& g, State& s) {
    draw_panel_header(g, s, L"OPTIONS", kColPink);

    RectF box(80.0f, 118.0f, float(kClientW) - 160.0f, 412.0f);
    draw_pill(g, box, 24.0f, kColPanel, kColOutline, 4.0f, true, &kColBorderDim, 1.2f);

    struct OptRow {
        std::wstring label;
        std::wstring value;
        std::wstring note;
        bool on_highlight;
    };
    const bool has_vn = dir_exists(s.mods_root / "vn-phase1") ||
                        dir_exists(s.mods_root / ".vn-phase1") ||
                        dir_exists(s.mods_root / ".vn-phase1-disabled");
    const bool has_prompts = dir_exists(s.mods_root / "prompts-pc") ||
                             dir_exists(s.mods_root / ".prompts-pc") ||
                             dir_exists(s.mods_root / ".prompts-pc-disabled");

    const OptRow rows[7] = {
        {L"Language", lang_label(s.lang),
         has_vn ? L"Mod toggle: vn-phase1 ↔ .vn-phase1" : L"Sets NX_LANGUAGE",
         s.lang == LangId::Vietnamese},
        {L"Button Prompts", s.prompts_kbm ? L"KBM" : L"Switch",
         has_prompts ? L"Mod toggle: prompts-pc ↔ .prompts-pc" : L"prompts-pc folder not in mods/",
         s.prompts_kbm},
        {L"Mouse Gyro", s.mouse_gyro ? L"ON" : L"OFF", L"NX_MOUSE_GYRO", s.mouse_gyro},
        {L"FSR 3.1 Frame Gen (2x)", s.frame_gen ? L"ON" : L"OFF", L"NX_FRAME_GEN (optical flow)", s.frame_gen},
        {L"FSR Upscaling", s.fsr ? L"ON" : L"OFF", L"NX_FSR", s.fsr},
        {L"FPS HUD", s.fps_hud ? L"ON" : L"OFF", L"NX_FPS_OVERLAY", s.fps_hud},
        {L"Fullscreen", s.fullscreen ? L"ON" : L"OFF", L"NX_FULLSCREEN", s.fullscreen},
    };

    for (int i = 0; i < 7; ++i) {
        float y = 132.0f + float(i) * 47.0f;
        RectF rc(108.0f, y, float(kClientW) - 216.0f, 40.0f);
        bool focused = (s.focus == i);
        if (focused) {
            draw_pill(g, rc, 15.0f, kColPink, kColOutline, 3.5f, true, &kColWhite, 2.5f);
        } else {
            draw_pill(g, rc, 15.0f, kColCard, kColOutline, 2.5f, false, &kColBorderDim, 1.0f);
        }

        RectF lbl(134.0f, y, 220.0f, 40.0f);
        RectF note(358.0f, y, 330.0f, 40.0f);
        draw_text_gdi(g, rows[i].label, *s.f_body_bold, lbl, kColWhite,
                      StringAlignmentNear, StringAlignmentCenter);
        draw_text_gdi(g, rows[i].note, *s.f_small, note,
                      focused ? Color(255, 0xff, 0xe4, 0xf0) : kColMuted,
                      StringAlignmentNear, StringAlignmentCenter);

        RectF val_rc(704.0f, y + 5.0f, 188.0f, 30.0f);
        draw_pill(g, val_rc, 15.0f,
                  rows[i].on_highlight ? kColLime : kColBg,
                  rows[i].on_highlight ? kColOutline : kColWhite,
                  2.0f, false);
        draw_text_gdi(g, rows[i].value, *s.f_body_bold, val_rc,
                      rows[i].on_highlight ? kColDarkText : kColWhite,
                      StringAlignmentCenter, StringAlignmentCenter);

        s.hits.push_back({rc, i});
    }

    RectF back_rc(float(kClientW) * 0.5f - 90.0f, 470.0f, 180.0f, 44.0f);
    draw_action_pill(g, s, back_rc, 7, L"← Back", s.focus == 7, kColPink);

    draw_keycap_bar(g, s,
                    L"↑↓", L"Choose",
                    L"ENTER", L"Toggle",
                    L"ESC", L"Back");
}

void paint_window(State& s) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(s.hwnd, &ps);

    if (s.back_buf) {
        Graphics g(s.back_buf.get());
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.SetCompositingQuality(CompositingQualityHighQuality);

        s.hits.clear();
        draw_background(g);
        switch (s.panel) {
            case Panel::Main:    draw_main_panel(g, s); break;
            case Panel::Saves:   draw_saves_panel(g, s); break;
            case Panel::Shaders: draw_shaders_mode_panel(g, s); break;
            case Panel::Options: draw_options_panel(g, s); break;
        }

        Graphics screen(hdc);
        screen.SetCompositingMode(CompositingModeSourceCopy);
        screen.DrawImage(s.back_buf.get(), 0, 0, kClientW, kClientH);
    }

    EndPaint(s.hwnd, &ps);
}

void request_redraw(State& s) {
    if (s.hwnd) InvalidateRect(s.hwnd, nullptr, FALSE);
}

void switch_panel(State& s, Panel p) {
    s.panel = p;
    s.focus = 0;
    s.status_msg.clear();
    if (p == Panel::Saves) refresh_saves(s);
    if (p == Panel::Shaders) {
        refresh_cache_stats(s);
        refresh_rustendo_status(s);
    }
    request_redraw(s);
}

void activate_item(State& s, int id, int dir = 1) {
    switch (s.panel) {
        case Panel::Main:
            if (id == 0) {
                s.launch_game = true;
                s.running = false;
                DestroyWindow(s.hwnd);
            } else if (id == 1) {
                switch_panel(s, Panel::Saves);
            } else if (id == 2) {
                switch_panel(s, Panel::Shaders);
            } else if (id == 3) {
                switch_panel(s, Panel::Options);
            } else if (id == 4) {
                s.launch_game = false;
                s.running = false;
                DestroyWindow(s.hwnd);
            }
            break;

        case Panel::Saves:
            if (id >= 0 && id <= 5) {
                int slot = id / 2;
                if (id % 2 == 0) do_backup_slot(s, slot);
                else do_load_slot(s, slot);
                request_redraw(s);
            } else if (id == 6) {
                do_fresh_save(s);
                request_redraw(s);
            } else if (id == 7) {
                switch_panel(s, Panel::Main);
            }
            break;

        case Panel::Shaders:
            if (id >= 0 && id <= 3) {
                s.mode = static_cast<ModeId>(id);
                apply_mode_env(s);
                refresh_rustendo_status(s);
                request_redraw(s);
            } else if (id == 4) {
                switch_panel(s, Panel::Main);
            }
            break;

        case Panel::Options:
            if (id == 0) {
                int v = (static_cast<int>(s.lang) + dir + 3) % 3;
                s.lang = static_cast<LangId>(v);
                apply_lang_env(s);
                request_redraw(s);
            } else if (id == 1) {
                s.prompts_kbm = !s.prompts_kbm;
                apply_prompts_env(s);
                request_redraw(s);
            } else if (id == 2) {
                s.mouse_gyro = !s.mouse_gyro;
                apply_option_env(s);
                request_redraw(s);
            } else if (id == 3) {
                s.frame_gen = !s.frame_gen;
                apply_option_env(s);
                request_redraw(s);
            } else if (id == 4) {
                s.fsr = !s.fsr;
                apply_option_env(s);
                request_redraw(s);
            } else if (id == 5) {
                s.fps_hud = !s.fps_hud;
                apply_option_env(s);
                request_redraw(s);
            } else if (id == 6) {
                s.fullscreen = !s.fullscreen;
                apply_option_env(s);
                request_redraw(s);
            } else if (id == 7) {
                switch_panel(s, Panel::Main);
            }
            break;
    }
}

void move_focus(State& s, int dx, int dy) {
    if (s.panel == Panel::Main) {
        if (dy < 0) {
            s.focus = 0;
        } else if (dy > 0) {
            if (s.focus == 0) s.focus = 1;
        } else if (dx != 0) {
            if (s.focus == 0) {
                s.focus = (dx > 0) ? 1 : 4;
            } else {
                int row = s.focus - 1;
                row = (row + dx + 4) % 4;
                s.focus = row + 1;
            }
        }
    } else if (s.panel == Panel::Saves) {
        int row = s.focus / 2;
        int col = s.focus % 2;
        row = (row + dy + 4) % 4;
        col = (col + dx + 2) % 2;
        s.focus = row * 2 + col;
    } else if (s.panel == Panel::Shaders) {
        int delta = dy != 0 ? dy : dx;
        s.focus = (s.focus + delta + 5) % 5;
    } else if (s.panel == Panel::Options) {
        if (dy != 0) {
            s.focus = (s.focus + dy + 8) % 8;
        } else if (dx != 0 && s.focus < 7) {
            activate_item(s, s.focus, dx > 0 ? 1 : -1);
            return;
        }
    }
    request_redraw(s);
}

void handle_back(State& s) {
    if (s.panel == Panel::Main) {
        s.launch_game = false;
        s.running = false;
        DestroyWindow(s.hwnd);
    } else {
        switch_panel(s, Panel::Main);
    }
}

void poll_xinput(State& s) {
    XINPUT_STATE xs{};
    if (XInputGetState(0, &xs) != ERROR_SUCCESS) {
        s.prev_pad_buttons = 0;
        s.prev_stick_x = 0;
        s.prev_stick_y = 0;
        return;
    }
    WORD cur = xs.Gamepad.wButtons;
    WORD pressed = WORD(cur & ~s.prev_pad_buttons);
    s.prev_pad_buttons = cur;

    int sx = (xs.Gamepad.sThumbLX > 16000) ? 1 : (xs.Gamepad.sThumbLX < -16000 ? -1 : 0);
    int sy = (xs.Gamepad.sThumbLY > 16000) ? -1 : (xs.Gamepad.sThumbLY < -16000 ? 1 : 0);
    int dx = (sx != s.prev_stick_x) ? sx : 0;
    int dy = (sy != s.prev_stick_y) ? sy : 0;
    s.prev_stick_x = sx;
    s.prev_stick_y = sy;

    if ((pressed & XINPUT_GAMEPAD_DPAD_UP) || dy < 0) move_focus(s, 0, -1);
    else if ((pressed & XINPUT_GAMEPAD_DPAD_DOWN) || dy > 0) move_focus(s, 0, 1);
    else if ((pressed & XINPUT_GAMEPAD_DPAD_LEFT) || dx < 0) move_focus(s, -1, 0);
    else if ((pressed & XINPUT_GAMEPAD_DPAD_RIGHT) || dx > 0) move_focus(s, 1, 0);
    else if (pressed & XINPUT_GAMEPAD_A) activate_item(s, s.focus, 1);
    else if (pressed & XINPUT_GAMEPAD_B) handle_back(s);
}

int hit_test(const State& s, int x, int y) {
    float fx = float(x);
    float fy = float(y);
    for (auto it = s.hits.rbegin(); it != s.hits.rend(); ++it) {
        if (it->rc.Contains(fx, fy)) return it->id;
    }
    return -1;
}

std::unique_ptr<FontFamily> pick_font_family(std::initializer_list<const wchar_t*> candidates) {
    for (const wchar_t* name : candidates) {
        auto fam = std::make_unique<FontFamily>(name);
        if (fam->IsAvailable()) return fam;
    }
    return std::unique_ptr<FontFamily>(FontFamily::GenericSansSerif()->Clone());
}

void create_gdip_resources(State& s) {
    s.back_buf = std::make_unique<Bitmap>(kClientW, kClientH, PixelFormat32bppARGB);
    s.fam_title = pick_font_family({L"Segoe UI Black", L"Arial Black", L"Segoe UI"});
    s.fam_body  = pick_font_family({L"Segoe UI", L"Arial"});

    s.f_sub        = std::make_unique<Font>(s.fam_body.get(), 17.5f, FontStyleBold, UnitPixel);
    s.f_hero_card  = std::make_unique<Font>(s.fam_title.get(), 34.0f, FontStyleBold, UnitPixel);
    s.f_btn        = std::make_unique<Font>(s.fam_body.get(), 20.0f, FontStyleBold, UnitPixel);
    s.f_body       = std::make_unique<Font>(s.fam_body.get(), 16.0f, FontStyleRegular, UnitPixel);
    s.f_body_bold  = std::make_unique<Font>(s.fam_body.get(), 16.5f, FontStyleBold, UnitPixel);
    s.f_small      = std::make_unique<Font>(s.fam_body.get(), 13.5f, FontStyleRegular, UnitPixel);
    s.f_small_bold = std::make_unique<Font>(s.fam_body.get(), 13.5f, FontStyleBold, UnitPixel);
    s.f_keycap     = std::make_unique<Font>(s.fam_body.get(), 12.5f, FontStyleBold, UnitPixel);
}

void destroy_gdip_resources(State& s) {
    s.f_keycap.reset();
    s.f_small_bold.reset();
    s.f_small.reset();
    s.f_body_bold.reset();
    s.f_body.reset();
    s.f_btn.reset();
    s.f_hero_card.reset();
    s.f_sub.reset();
    s.fam_body.reset();
    s.fam_title.reset();
    s.back_buf.reset();
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* s = reinterpret_cast<State*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            if (s) paint_window(*s);
            return 0;
        case WM_TIMER:
            if (s && wp == kPadTimerId) poll_xinput(*s);
            return 0;
        case WM_MOUSEMOVE:
            if (s) {
                int hit = hit_test(*s, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
                if (hit >= 0 && hit != s->focus) {
                    s->focus = hit;
                    request_redraw(*s);
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (s) {
                int hit = hit_test(*s, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
                if (hit >= 0) {
                    s->focus = hit;
                    activate_item(*s, hit, 1);
                }
            }
            return 0;
        case WM_KEYDOWN:
            if (!s) return 0;
            switch (wp) {
                case VK_UP: case 'W':    move_focus(*s, 0, -1); break;
                case VK_DOWN: case 'S':  move_focus(*s, 0, 1); break;
                case VK_LEFT: case 'A':  move_focus(*s, -1, 0); break;
                case VK_RIGHT: case 'D': move_focus(*s, 1, 0); break;
                case VK_TAB:             move_focus(*s, (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1, 0); break;
                case VK_RETURN: case VK_SPACE: activate_item(*s, s->focus, 1); break;
                case VK_ESCAPE: case VK_BACK:  handle_back(*s); break;
                default: break;
            }
            return 0;
        case WM_CLOSE:
            if (s) {
                s->launch_game = false;
                s->running = false;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kPadTimerId);
            if (s) s->running = false;
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

}  // namespace

bool show() {
    // CRITICAL: Never block automated prewarm / headless / skip-menu runs.
    if (env_is_one("NX_SKIP_MENU") ||
        env_is_one("NX_PIPELINE_PREPARE_ONLY") ||
        env_is_set_nonzero("NX_HEADLESS")) {
        return true;
    }

    ULONG_PTR gdip_token = 0;
    GdiplusStartupInput gdip_input{};
    if (GdiplusStartup(&gdip_token, &gdip_input, nullptr) != Ok) {
        return true;
    }

    State s{};
    init_state_from_env(s);
    create_gdip_resources(s);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{0, 0, kClientW, kClientH};
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int win_w = wr.right - wr.left;
    int win_h = wr.bottom - wr.top;
    int scr_w = GetSystemMetrics(SM_CXSCREEN);
    int scr_h = GetSystemMetrics(SM_CYSCREEN);
    int pos_x = (scr_w - win_w) / 2;
    int pos_y = std::max(0, (scr_h - win_h) / 2);

    s.hwnd = CreateWindowExW(0, kWindowClass, kWindowTitle, style,
                             pos_x, pos_y, win_w, win_h,
                             nullptr, nullptr, inst, &s);
    if (!s.hwnd) {
        destroy_gdip_resources(s);
        UnregisterClassW(kWindowClass, inst);
        GdiplusShutdown(gdip_token);
        return true;
    }

    SetTimer(s.hwnd, kPadTimerId, 50, nullptr);
    ShowWindow(s.hwnd, SW_SHOW);
    UpdateWindow(s.hwnd);
    SetForegroundWindow(s.hwnd);

    MSG msg{};
    while (s.running && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    bool launch = s.launch_game;
    destroy_gdip_resources(s);
    UnregisterClassW(kWindowClass, inst);
    GdiplusShutdown(gdip_token);
    return launch;
}

}  // namespace nx::boot_menu

#endif  // _WIN32
