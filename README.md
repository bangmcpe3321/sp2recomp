# sp2recomp

**English** · [Tiếng Việt](README_vi.md)

<a href="https://recomplauncher.com/game/sp2recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/3672-splatoon-2/)

A native **Splatoon 2** recompilation for Windows x64, using an NVN-on-Vulkan
renderer. The v1.0.7 experimental release targets your own **USA game v5.5.2** copy, with
optional Octo Expansion support.

## Status

**v1.0.7** adds optional **OpenPak** online multiplayer (OAuth 2.0 PKCE, BAAS, live
BCAT rotations/Splatfests, Legacy Pia/NEX), a native Rust boot menu (`sp2-boot-menu`),
**AMD FidelityFX FSR 3.1 Frame Generation**, 5-wave NVN renderer optimizations
(EDS3, dynamic vertex input, ReBAR + `MEM_WRITE_WATCH` static cache, in-pass occlusion
queries, Hero Mode lighting & ink-swimming fixes), 100% Vietnamese UI translation,
PC button prompts, Z-up mouse gyro, offline 4v4 Versus Recon bots, and
[experimental LAN play](v552/docs/LAN.md).

See [status and known issues](docs/STATUS.md) for verified behavior, performance
limits and test coverage. This remains an experimental port; a steady 60 FPS
and crash-free play in every stage are not established.

**v1.0.6** improved renderer preparation, stage-exit cleanup, startup diagnostics,
mouse capture and fullscreen presentation, and added optional FSR 1 and in-game
session controls. See the [v1.0.6 release notes](docs/releases/v1.0.6.md).

## Play

1. Download the [v1.0.7 Windows x64 release](https://github.com/bangmcpe3321/sp2recomp/releases/tag/v1.0.7) and unzip it.
2. In RecompLauncher, use **Developer → Add a build**, select the folder containing
   `recomplauncher.json`, then **Set Up** your own USA v5.5.2 NUP or merged folder.
   Encrypted base XCI/NSP files need the v5.5.2 update and your console's keys;
   optional DLC is selected under **Add-ons**.
3. Set your bindings under **Game Settings → Controls**, then press **Play**.

This release requires **RecompLauncher 0.95.0-beta.1 or
newer**. Choose your language under **Game Settings → General** and the
optional Low memory preset under **Game Settings → Memory**.
8 GB gameplay is not yet verified.

Windows 10 x64, a Vulkan 1.3 driver and .NET Framework 4.8 are required.
The v1.0.6 package bundles its shader compiler’s .NET runtime. Dynamic resolution and ultrawide default **off**. See the
[player guide](v552/docs/PORTABLE-WINDOWS.md) for controls, setup and memory limits.

## Layout

| Path | Contents |
| --- | --- |
| `v552/` | Current runtime/recompiler source and Windows release tools |
| `docs/` | Current status, release notes and archived development history |
| `doc/` | Reverse-engineering and platform reference documents |
| `port/` | Earlier engine reconstruction and tests |
| `tools/` | Earlier analysis tools, runtime patches and standalone launcher |

Game inputs, keys, saves, generated game C++, caches and build output are kept
outside version control.

## Build

See [building and packaging v5.5.2](v552/README.md). The release uses the separate
`sp2recomp-helper.exe`; existing standalone launcher installations retain
their own executable and preferences.

## Tested PC

This is the development PC, not a verified minimum specification.

**AMD Radeon GPUs have not been tested for gameplay.** Gameplay testing uses the
NVIDIA GPU listed below; the AMD Ryzen CPU and integrated Radeon listed in this
PC do not establish AMD GPU compatibility.

| Component | Specification |
| --- | --- |
| CPU | AMD Ryzen 5 5600H, 6 cores / 12 threads |
| GPU | NVIDIA GeForce RTX 3060 Laptop GPU, 6 GB VRAM |
| Integrated GPU | AMD Radeon Graphics |
| RAM | 16 GiB installed, about 15.4 GiB usable |
| OS | Windows 10 IoT Enterprise LTSC, build 19044, x64 |
| NVIDIA driver | 617.42 |

## License and credits

Use your own game dump. Game assets, keys and saves are not supplied. Splatoon 2
and Nintendo Switch belong to Nintendo; this project is unaffiliated with Nintendo.
The repository's original tooling and notes are licensed under the
[GNU General Public License v3](LICENSE). The imported runtime and recompiler
retain their [upstream MIT notice](v552/LICENSE-Wonder-MIT), and launcher
components that provide their own license retain those terms. Supplied launcher
artwork is separate from the source-code licenses.

### Credits

- **[Azlekayn](https://github.com/azlekayn)** ([Inksplash2](https://github.com/azlekayn/Inksplash2)) — Linux and Steam Deck port, runtime and recompiler fixes, PC input and scripted-input tooling, boot and tutorial-flow testing, Vulkan rendering investigations, and network-stack research.
- **[PintoBeanV](https://github.com/PintoBeanV/Splat2nRecomp)** (`Splat2nRecomp`, GPL-3.0) — Z-up Raw Input mouse gyro (`Rz(yaw)*Rx(pitch)` SixAxis math in `v552/runtime/src/mouse_gyro.h`) and `GambitPic.bffnt` button-prompt cell layout.
- **[OpenPak](https://openpak.org)** (**`tobagin`**) — optional online multiplayer collaboration (`recomp-sp2`), OAuth 2.0 PKCE / BAAS / BCAT Recomp API, dual-IP NAT check, and Legacy Pia/NEX Switch cross-play support.
- **Upstream NVN/recompiler runtime** — imported static recompiler and NVN-on-Vulkan runtime ([MIT License](v552/LICENSE-Wonder-MIT)).
- **[AMD FidelityFX SDK v1.1.4](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)** (MIT License) — FSR 3.1 Optical Flow and Frame Interpolation (`FfxOpticalFlow` + `FfxFrameInterpolation`).
- **[Kenney Input Prompts 1.5A](https://kenney.nl/assets/input-prompts)** (CC0 1.0) — Keyboard & Mouse, Xbox, and PlayStation button prompt icons.
- **RecompLauncher**, **SDL3**, and **zstd** — Windows launcher integration, windowing/input, and compression.

See also the [archived research and contributor history](docs/README-history.md#contributors).
