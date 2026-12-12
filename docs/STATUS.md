# Status — sp2recomp v1.0.6

Updated 2026-12-13. **v1.0.6 is the PC release number. The supported game is USA v5.5.2.** This remains an experimental Windows x64 port.

Download the [v1.0.6 Windows release](https://github.com/bangmcpe3321/sp2recomp/releases/tag/v1.0.6). See the [release notes](releases/v1.0.6.md), [package validation](releases/v1.0.6-validation.json) and [player guide](../v552/docs/PORTABLE-WINDOWS.md).

## Verified release checks

- The ZIP passed CRC validation and SHA-256 comparison for all 243 packaged files. The uploaded ZIP and checksum were verified before publication.
- The packaged helper reports v1.0.6. RecompLauncher start and prepare entries both use `sp2recomp-helper.exe`.
- The rebuilt helper passed 188 offline startup/shader-preparation checks, 101 portable control checks and 28 ticket/import checks. These fixtures do not establish interactive Easy Setup or gameplay coverage.
- The package uses the previously gameplay-tested v1.0.6 renderer. Repeated manual Far-out Station tests on a Ryzen 5 5600H and RTX 3060 Laptop GPU confirmed normal textures, ink, lighting and UI for retained changes.
- A fresh interactive Easy Setup and gameplay session from the final release ZIP has not been performed. The older import test runner references unavailable fixture files. The available ticket/import suite passed.
- No game inputs, keys, extracted data, saves or player caches are included.

## Changes in v1.0.6

- Guarded reuse of uniform uploads, buffer ranges, texture-binding resolutions and command snapshots reduces repeated renderer preparation. Byte-identical CPU updates can retain existing snapshots after bounded checks. Source changes, GPU writes and upload lifetimes retain their required handling.
- Streaming upload copies use the retained 64 KiB SSE2 threshold. Staging buffers and image capability results can be reused. Stage exit skips disjoint retained-command scans and prefers smaller idle image allocations within the existing 128 MiB bound.
- Indexed prepared-shader storage, lossless CPU shader backing compression, cached module variants and hardware AES with a scalar fallback improve the startup and memory paths.
- Aspect-preserving fullscreen presentation and optional FSR 1 are available. Ctrl+F3 opens session display controls.
- Mouse capture is automatic while focused and releases for focus loss and settings. This addresses the old button-hold capture behavior. Vertical aiming or drift reported against v1.0.5 is not established as fixed.
- Tutorial skipping is optional and Off by default. Save modification requires a verified backup. Backup failure disables skipping for that launch and attempts normal startup.
- The old bundled launcher-window fallback is removed. Missing Easy Setup produces instructions and startup logs.
- Known-pipeline recipe recording/preparation and diagnostic workflows are opt-in. They do not guarantee precompilation of every pipeline.

The latest direct active-command index and command cleanup log-batching prototypes were excluded from the release. GPU-generated draws, parallel upload copying and other unproven shortcuts remain disabled by default. Shader-worker policy changes are deferred. DLSS, ray tracing, frame generation and 120 FPS simulation decoupling are unimplemented.

## Gameplay and remaining limitations

- Sustained 60 FPS and crash-free play in every stage are unverified. Heavy scenes can run below target. Manual routes differ, so measured improvements are not universal FPS promises.
- Stage-transition pauses remain. Seven known shader stage/header translation rejections occur in the tested workload. Full-game shader and pipeline coverage is unverified.
- Earlier mesh-pool crash reports and opaque terrain in the reveal-the-path Octo stage have no confirmed general fix.
- AMD Radeon gameplay and gameplay on an 8 GB system are unverified. Testing an AMD CPU with an NVIDIA GPU does not establish Radeon compatibility.
- Linux, Proton, Steam Deck, macOS and online/multiplayer behavior are unverified for this release.

## Setup, memory and saved data

Use **Easy Setup** in RecompLauncher **0.95.0-beta.1 or newer**. A NUP or merged folder must already contain USA v5.5.2. Encrypted base XCI/NSP inputs require the matching update and the player's console keys. Keys use per-game file selections. Select optional DLC under Add-ons.

Dynamic resolution and ultrawide default Off. The default private-memory guard is 10 GiB. Standard mode checks for 5 GiB free RAM before launch and uses a 2 GiB runtime free-RAM floor. Low memory mode checks for 2 GiB before launch and uses a 1 GiB runtime floor with the automatic setting. Configurable floors and presets do not establish an 8 GB gameplay guarantee.

Language selection remains available before Play. Files live under `recompdata`, including extracted content, saves, settings, logs and caches. Back up existing saves before upgrading. Standalone saves and AppData preferences are not automatically imported.

## Normal Play and manual verification

Normal Play checks a small completion record and saved cache stamps. Input-only changes do not invalidate compatible prepared shaders. Loading still validates shader data. Content/compiler changes or incomplete preparation trigger the appropriate preparation path. Canceled or partial preparation never receives a valid completion marker.

After editing game assets externally or suspecting cache damage, close the game and run **Verify Repair.cmd**. It validates cached shaders, preserves invalid entries under `recompdata/cache/shader-repair`, and rebuilds discoverable missing or damaged stages without starting gameplay. Shader/compiler compatibility changes preserve older outputs under `cache/shader-history`. `Prepare Shaders.cmd` remains available for an explicit preparation pass.

## Earlier evidence

The [v1.0.3 validation record](releases/v1.0.3-validation.json) and its compiler benchmarks describe that older release. They are historical evidence and do not replace the v1.0.6 package record.

- [Archived English documentation](README-history.md)
- [Archived Vietnamese documentation](README-history_vi.md)
- [Older reverse-engineering status](../doc/STATUS.md)
