// Pre-boot Splatoon-styled launcher menu for sp2recomp v5.5.2.
// GPL-3.0-or-later.
#pragma once

namespace nx::boot_menu {

// Displays the pre-boot launcher menu on Windows before runtime/network init.
// Returns true to proceed launching the game, or false if the user chose Quit.
// Returns true immediately without creating a window when NX_SKIP_MENU=1,
// NX_PIPELINE_PREPARE_ONLY=1, or NX_HEADLESS is set (and non-0), or on
// non-Windows platforms.
#ifdef _WIN32
bool show();
#else
inline bool show() { return true; }
#endif

}  // namespace nx::boot_menu
