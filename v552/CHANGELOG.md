# Changes

## 1.0.7 — 2027-01-01

- **Online multiplayer (OpenPak)**: Add modular OAuth 2.0 PKCE + BAAS + BCAT + Legacy Pia/NEX online backend (`runtime/src/online_provider.{h,cpp}`, `local_nex.cpp`, `lan.cpp`, `svc_account.cpp`) with OpenPak (`recomp-sp2`) support alongside Offline and Radmin LAN modes, live 2-hour stage rotations, Splatfests, dual-IP NAT (`nncs1`/`nncs2`), and custom player nickname support.
- **Native Rust Boot Menu (`sp2-boot-menu`)**: Replace legacy settings flow with a native Win32 Rust launcher (`tools/rust/sp2-boot-menu`) supporting play modes, FSR 3.1 Frame Generation, handheld/ultrawide/fixed resolution, async replay, mouse gyro, Switch Pro toggle, language, button prompts, nickname, and fullscreen/FPS overlay.
- **FSR 3.1 Frame Generation**: Wire **AMD FidelityFX SDK v1.1.4** (MIT License) Optical Flow & Frame Interpolation (`FfxOpticalFlow` + `FfxFrameInterpolation`, hybrid depth + camera motion vectors + HUDless pass) for opt-in 2x frame generation (`NX_FRAME_GEN=1`).
- **NVN Renderer & 5-Wave FPS Optimizations (`-52.4%` frame time on NILS Statue)**:
  - Lock-free TLS GPU pool lookup, `guest_bytes()` cache, `memcmp` no-op state skips, `VK_EXT_extended_dynamic_state3` + `VK_EXT_vertex_input_dynamic_state`, direct-mapped `FastEds3Key` pipeline cache, 2048-slot layout cache, and 16-set descriptor slab allocation.
  - Persistent 64 MiB `HOST_CACHED` write-back ring for linear texture readbacks (`NX_ASYNC_LINEAR_READBACK=1`) with synchronized `gpu_wait()`/`gpu_serial()` retirement (fixes Hero Mode / DJ Octavio neon-magenta lighting).
  - Windows `MEM_WRITE_WATCH` ping-pong static GPU upload cache (ReBAR) + exact `g_tex_watches` tracker eliminating 99.5% of glyph-atlas CPU rescans.
  - In-pass occlusion queries (`nvn_counter_timestamps.h`) removing redundant render-pass breaks while keeping synchronous occlusion retirement (`NX_ASYNC_COUNTERS=0` default) so ink swimming and ink coverage remain 100% reliable.
  - Share Vulkan pipeline cache across non-shader mods (language/prompts) and bundle a `known-pipelines-v1.bin` seed.
- **Localization & Controls**:
  - Full 100% Vietnamese translation (330 `.msbt` files / 8,992 strings) with `.bfotf` font glyph support (`Tiếng Việt`).
  - PC button prompt packs (`Keyboard & Mouse`, `Xbox`, `PlayStation`; **Kenney Input Prompts 1.5A** CC0 1.0 icons with `PintoBeanV/Splat2nRecomp` `GambitPic.bffnt` layout).
  - Z-up Raw Input mouse gyro (`Rz(yaw)*Rx(pitch)` SixAxis math in `runtime/src/mouse_gyro.h`), credited to **`PintoBeanV/Splat2nRecomp`** (GPL-3.0).
- **Offline Bots, Dev Tools & Extras**:
  - Offline 4v4 Versus Recon Turf War AI bots with local NEX/BCAT (`tools/rust/sp2-local-nex`).
  - Dev-only `F8` Stage Jump Menu (`NX_DEV_MENU=1`, dormant by default).
  - Optional Windows Discord Rich Presence (defaults Off; see [setup notes](docs/DISCORD-PRESENCE.md)).
  - Opt-in single-peer Windows UDP [LAN backend](docs/LAN.md).
- **Licensing**: Project licensed under **GNU GPL v3.0** (`GPL-3.0-or-later`) while preserving upstream MIT attribution in `LICENSE-Wonder-MIT`.

## 1.0.6 — 2026-12-13

- Reduce image cleanup pauses at stage exit by keeping more small idle
  allocations within the existing 128 MiB limit and trimming excess gradually.

- Reduce stage exit stalls by skipping scans of retained command lists when
  no list can start inside the memory pool being released.

- Reuse uploaded uniform data after byte-identical CPU updates. Keep the
  original invalidation path for changed bytes, uncertain ranges and GPU writes.

- Tighten upload invalidation scans using conservative source-page start bounds.
  Keep exact erasure, source synchronization and fallback behavior. Retain the
  64-KiB SSE2 streaming threshold; page-based uniform epochs remain excluded
  after their same-build gameplay comparison showed no benefit.


- Integrate the measured renderer candidate into the local Windows v1.0.6
  helper: enable exact-bound streaming upload copies at 64 KiB alongside the
  validated cache defaults. The same-build manual comparison recorded 54.9 vs
  50.9 FPS in comparable-draw samples on the test PC; routes vary and sustained
  60 FPS remains unmet. Keep GPU-generated draws, parallel copying, position
  hints and other unproven shortcuts off. Preserve saved graphics/input choices
  and prepared-shader compatibility. This remains an experimental release.

- Make skipping the opening tutorial optional and Off by default. Back up the
  actual portable save folder; if verification fails, disable skipping for that
  launch and attempt normal startup instead of terminating.

- Reuse already prepared read-only uniform upload slices within the existing
  invalidation boundaries, and hint unchanged direct texture-handle bindings.
  Keep GPU-written buffer handling and image readiness/transitions active.

- Give the immutable viewport support-buffer cache its own 128-entry bound and
  exact last-hit lookup. Preserve the 32-entry driver-constant cache and fresh-copy
  overflow fallback; gameplay FPS impact still requires measurement.

- Add opt-in descriptor-input validation for renderer research. Compare original
  buffer outputs with bounded snapshots; keep all rendering work and default Off.

- Use a bounded node allocator for the per-submit upload cache. Preserve snapshot
  bytes and invalidation behavior; real FPS benefit remains unmeasured.

- Fix temporal-inventory index churn and moved-descriptor metadata; sample one
  frame per 120 and retain representative image uses. Leave diagnostics off for FPS tests.

- Add an opt-in game-native handheld 720p profile, preserving coordinated
  render/UI sizing and existing simulation timing. Native docked remains default.
- Add a bounded, metadata-only temporal-input inventory for DLSS research;
  DLSS, ray tracing and 120 FPS interpolation remain unimplemented.

- Consolidate prepared shaders once into a read-only indexed cache, reducing
  individual file opens during HDD loading while preserving cache compatibility,
  validation, fallback and RAM limits. No gameplay timing improvement is yet measured.

- Automatically capture mouse aim while focused; release for Alt-Tab, system
  move/menu loops and the settings panel. Remove the F1 and right-button capture
  shortcuts; F1 can be bound normally. Preserve native Pro gyro when mouse gyro is off.

- Add optional Enhanced/Performance graphics presets and bounded renderer timing
  recordings; preserve dynamic-resolution, aspect and prepared shader behavior.
- Document that gameplay on AMD Radeon GPUs is untested.

- Add Ctrl+F3 in-game session controls for FSR, sharpening, fullscreen and the
  FPS/RAM display. Startup-only settings stay labeled as requiring a restart.

- Preserve the selected game aspect ratio in fullscreen/windowed presentation.
- Expose optional FSR 1 while retaining the game's original rendering dimensions.
  Remove the incomplete fixed-resolution override that cropped the picture; saved
  experimental resolution arguments are ignored without invalidating shaders.

- Rename the integration helper to sp2recomp-helper.exe. Remove the legacy
  launcher-window fallback; skipped Easy Setup exits with setup instructions.
- Save actionable startup failures to startup-error.log and launch-progress.log.
- Compress immutable CPU shader backing losslessly, restoring checked words
  when needed without invalidating prepared disk shaders.
- Release idle image allocations and paging scratch after ten seconds.
- Add opt-in memory-owner measurements; sampling remains off by default.
- Local compression gameplay reached a 6.09 GiB process peak and closed normally;
  workloads differ, so this is not a controlled comparison or an 8 GB guarantee.
- See the v1.0.6 release notes for remaining limitations.

## 1.0.5 — 2026-12-05

- Add a saved game-language selection before Play, covering the 11 language
  variants present in the USA v5.5.2 message assets. English (US) remains default.
- Add an experimental Low memory preset with smaller renderer caches and two
  shader workers. Lower its startup free-RAM requirement to 2 GiB.
- Make the free-system-RAM floor selectable: Auto, 2 GiB, 1 GiB or Off. Off skips
  startup/runtime free-RAM checks; the 10 GiB private-memory guard remains.
- Keep prepared shaders when changing language or memory options.
- Adopt per-game Switch key-file inputs and USA base/update title-ID checks
  from PR #11. Validate against RecompLauncher 0.95.0-beta.1.
- Automated startup checks pass; 8 GB gameplay and all-language gameplay remain
  unverified.

## 1.0.4 Hotfix — 2026-12-04

- Bundle a private .NET 10 shader runtime so players do not need a separate
  runtime installation. Verify bundled file hashes during packaging.
- Snapshot Yaz0 input before wrapper header reads, validate stream bounds before
  output writes, and capture bounded diagnostics for malformed or unreadable input.
- Correlate filesystem reads with asset buffers and report invalid/short reads.
- Keep generated Yaz0 hooks version-checked, preflight both files, and roll back
  changes on write failure. Portable captures use recompdata/logs.
- These changes harden the reported crash path and improve diagnostics; the
  original invalid-stream trigger and live crash resolution remain unconfirmed.

## 1.0.3 — 2026-12-04

- Track shader compatibility separately from the native executable. Input/window
  updates retain the completion record; shader/compiler changes preserve the old
  cache and prepare compatible stages. Normal Play never checks each shader.

- Confine the cursor to the game client area while mouse lock is active, so fast
  flicks cannot escape between recenter messages. Release on unlock/focus loss,
  minimize, window move/resize operations and exit; refresh bounds after resize.

- Use a quick completion record on repeat Play instead of checking every shader
  file. Keep on-use renderer validation and reprepare after known install changes.
- Add manual Verify / Repair: validate cached SPIR-V, preserve damaged entries
  in quarantine, rebuild missing stages and exit without starting gameplay.
- Ship `Verify Repair.cmd` and expose its maintenance folder in RecompLauncher.

- Keep one launch window visible through asset checks, shader preparation,
  cache verification and the appearance of the game window. Show elapsed time,
  checked-file counts and cancellation throughout startup.
- Reduce repeated filesystem queries during cache verification while retaining
  SPIR-V header, size, timestamp, metadata and linked-path checks.

- Batch up to 16 shader stages per startup translator process, with a 16 MiB
  input bound, individual validation/publication and individual failure retries.
- Avoid redundant input copies on supported filesystems. Keep the runtime
  first-use compiler, cancellation and memory guards in place.
- A mixed 192-stage compiler benchmark averaged 3.27x faster with identical
  output. This does not claim a gameplay FPS gain or full-game timing.

## 1.0.2 — 2026-12-03

- Restore the existing compiler-only shader preparation before RecompLauncher
  starts the game. Wait for it to exit; cancel/failure prevents game launch.
- Reuse completed preparation, invalidate it when shader assets/compiler or
  cached output changes, and retain first-use fallback for partial preparation.
- Include `Prepare Shaders.cmd` for preparation without starting gameplay.

## 1.0.1 Hotfix — 2026-12-03

- Fix encrypted archive import stopping with a missing title-key error when the
  selected archive already includes a matching common ticket. Covers game,
  update and DLC imports; explicit `title.keys` entries remain the fallback.
- Check ticket structure, exact rights matching, personalized-ticket errors and
  key redaction. Verify full USA base XCI + v5.5.2 update + both DLC import.
- Document beta.70 setup requirements and recovery for imported library entries
  with a blank release version. The native game binary and gameplay defaults
  are unchanged.

## 1.0 — 2026-12-03

- Package the USA game v5.5.2 port for Windows x64 with a separate RecompLauncher
  executable and portable setup/data paths.
- Support published RecompLauncher beta.70 inputs, keyless NUP/folder setup and
  encrypted base/update/DLC extraction with user-supplied keys.
- Expose 20 keyboard/mouse actions and load saved bindings on every portable
  launch. Preserve existing standalone launchers and preferences.
- Keep dynamic resolution and ultrawide off by default and retain memory guards.
- Move dated status/research out of the README into docs, retain the tested PC,
  and publish the current v5.5.2 runtime/recompiler/tool sources separately from
  the older game 1.0.0 work.

See [status](docs/STATUS.md) for unresolved gameplay issues and validation limits.
