# Status — sp2recomp v1.0.7

Updated 2027-01-01. **v1.0.7 is the PC release number. The supported game is USA v5.5.2 (with optional Octo Expansion).** This remains an experimental Windows x64 port.

Download the [v1.0.7 Windows release](https://github.com/bangmcpe3321/sp2recomp/releases/tag/v1.0.7). See the [changelog](../CHANGELOG.md) and [player guide](../v552/docs/PORTABLE-WINDOWS.md).

## Verified release checks

- **Portable Windows x64 package (`sp2recomp-v1.0.7-Windows-x64.zip`)**: passed PE audit (`DllCharacteristics 0x8140`, zero `VCRUNTIME140`/`XINPUT1_3` imports), portable ISA audit (`0` AVX2 `ymm` instructions across all `30` portable `.o` objects), `ffx_smoke_test.exe` (`4/4 PASS`, `0` errors), and hygiene audit (`0` game dumps, keys, saves, logs, or user caches included).
- **Fresh RecompLauncher Easy Setup & Tutorial**: verified end-to-end on a short install path (e.g. `C:\sp2recomp-v1.0.7-Windows-x64`) with USA v5.5.2 extraction, shader preparation (`29,741` shaders built, `0` failed), Rust Boot Menu launch, Vietnamese UI (`Tiếng Việt`), PC prompts, FSR 3.1 Frame Generation (`~118–121 FPS`), and reliable ink swimming.
- **Gameplay & Performance (RTX 3060 Laptop GPU + Ryzen 5 5600H)**:
  - **NILS Statue final fight (`Fld_OctBoss_OctMsn`)**: 5-wave NVN optimizations reduced steady-state `replay + fence` time by **-52.4%** (`10.38 ms/f` -> `4.94 ms/f`, `0` Vulkan/FFX errors).
  - **Hero Mode / DJ Octavio (`Fld_BossLastKing_Msn`)**: verified crisp dark-arena lighting (`0` magenta blowout) over a 10+ minute manual playtest.
  - **Tutorial, Octo Canyon, Weapon Test Range, Salmon Run, Inkopolis Square, Octo Expansion**: verified normal rendering, controls, and 100% reliable ink swimming.
  - **OpenPak online backend (`recomp-sp2`)**: OAuth 2.0 PKCE login, live BCAT stage rotations, dual-IP NAT check, and matchmaking lobby entry verified; live full-match P2P cross-play depends on active player pool and UDP firewall/NAT traversal.

## Changes in v1.0.7

- **OpenPak Online Multiplayer (optional)**: modular OAuth 2.0 PKCE + BAAS + BCAT + Legacy Pia/NEX online backend (`v552/runtime/src/online_provider.{h,cpp}`, `local_nex.cpp`, `lan.cpp`, `svc_account.cpp`) with live 2-hour stage rotations, Splatfests, dual-IP NAT (`nncs1`/`nncs2`), and custom player nickname support alongside Offline and Radmin LAN modes.
- **Native Rust Boot Menu (`sp2-boot-menu`)**: native Win32 Rust launcher (`v552/tools/rust/sp2-boot-menu`) for play mode (Offline / Radmin LAN / OpenPak), FSR 3.1 Frame Gen, handheld/ultrawide/fixed resolution, async replay, mouse gyro, Switch Pro toggle, language, PC button prompts, nickname, fullscreen, and FPS overlay.
- **AMD FidelityFX FSR 3.1 Frame Generation**: wired FidelityFX SDK v1.1.4 Optical Flow + Frame Interpolation (`FfxOpticalFlow` + `FfxFrameInterpolation`, hybrid depth + camera motion vectors + HUDless pass) for opt-in 2x frame generation (`NX_FRAME_GEN=1`).
- **5-Wave NVN Renderer Optimizations**:
  - `VK_EXT_extended_dynamic_state3`, `VK_EXT_vertex_input_dynamic_state`, direct-mapped `FastEds3Key` pipeline cache, 2048-slot layout cache, lock-free TLS pool snapshot, `guest_bytes()` cache, `memcmp` state skips, and 16-set descriptor slabs.
  - Persistent 64 MiB `HOST_CACHED` write-back ring for linear texture readbacks (`NX_ASYNC_LINEAR_READBACK=1`) with pipelined `gpu_wait()`/`gpu_serial()` synchronization (fixes Hero Mode / DJ Octavio neon-magenta lighting).
  - Windows `MEM_WRITE_WATCH` ping-pong ReBAR static upload cache + exact `g_tex_watches` tracker skipping 99.5% of glyph-atlas CPU scans.
  - In-pass occlusion queries (`nvn_counter_timestamps.h`) removing redundant render-pass breaks while keeping synchronous occlusion retirement (`NX_ASYNC_COUNTERS=0` default) for 100% reliable ink swimming.
  - Shared Vulkan pipeline cache across non-shader mods (language/prompts) + bundled `known-pipelines-v1.bin` seed.
- **Localization, Controls & Extras**:
  - Full 100% Vietnamese translation (330 `.msbt` files / 8,992 strings) with `.bfotf` font support (`Tiếng Việt`).
  - PC button prompt packs (`Keyboard & Mouse`, `Xbox`, `PlayStation`; Kenney Input Prompts 1.5A + `PintoBeanV/Splat2nRecomp` layout).
  - Z-up Raw Input mouse gyro (`v552/runtime/src/mouse_gyro.h`, credited to `PintoBeanV/Splat2nRecomp`).
  - Offline 4v4 Versus Recon Turf War AI bots with local NEX/BCAT (`v552/tools/rust/sp2-local-nex`), optional Windows Discord Rich Presence (Off by default), and dev-only `F8` Stage Jump Menu (`NX_DEV_MENU=1`, dormant by default).

## Gameplay and remaining limitations

- **Install path length**: Extract the Windows ZIP to a short path (for example `C:\sp2recomp-v1.0.7-Windows-x64`) before running RecompLauncher Easy Setup so `hactool.exe` does not hit Windows' 260-character `MAX_PATH` limit.
- **Performance & stability**: Sustained native 60 FPS (without Frame Gen) and crash-free play across every single stage/mode are not guaranteed. First-visit shader/pipeline compilation stutters can still occur on unseen stages (such as Salmon Run maps) until cached.
- **Known translation rejections**: Seven known non-fatal shader stage/header translation rejections remain in the tested workload.
- **Hardware / OS coverage**: AMD Radeon GPUs, Intel GPUs, 8 GB RAM systems, Linux/Proton/Steam Deck, and macOS are unverified for this Windows build.
- **Online multiplayer**: OpenPak online play is optional and experimental; Windows Firewall must allow UDP for P2P Pia sockets, and Switch cross-play stability is still under live testing.

## Setup, memory and saved data

Use **Easy Setup** in RecompLauncher **0.95.0-beta.1 or newer** after extracting to a short path. A NUP or merged folder must already contain USA v5.5.2. Encrypted base XCI/NSP files need the matching v5.5.2 update and your console's keys; optional Octo Expansion DLC is selected under **Add-ons**.

All player data lives under `recompdata\` (`game`, `saves`, `cache`, `logs`, `mods`). Back up `recompdata\saves\` before upgrading. If you suspect cache corruption after changing game assets, close the game and run **Verify Repair.cmd** (or **Prepare Shaders.cmd** for an explicit shader pass).

## Earlier evidence

- [v1.0.6 release notes](releases/v1.0.6.md) and [v1.0.6 validation record](releases/v1.0.6-validation.json)
- [v1.0.3 validation record](releases/v1.0.3-validation.json) (historical)
- [Archived English documentation](README-history.md)
- [Archived Vietnamese documentation](README-history_vi.md)
- [Older reverse-engineering status](../doc/STATUS.md)
