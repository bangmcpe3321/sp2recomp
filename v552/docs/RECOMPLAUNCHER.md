# RecompLauncher integration — PC v1.0.7

The local build exposes **Diagnostics → Descriptor input validation** (Off by
default). Its research mode compares the original buffer-descriptor outputs;
it enables no skipping or FPS optimization. See
[descriptor input validation](DESCRIPTOR-INPUT-VALIDATION.md) for scope and logs.

This package targets **Windows x64 and USA game v5.5.2**. Its manifest follows
the upstream [integration guide](https://github.com/elripalda/RecompLauncher/blob/main/docs/ADD-SUPPORT.md)
and requires **RecompLauncher 0.95.0-beta.1 or newer** for this manifest.
This is the SDK version validated here; compatibility with earlier versions is
not claimed. Published packages retain the manifest shipped with that package.

## Entry points and files

Both `start.program` and `prepare.program` select the separate
`sp2recomp-helper.exe`. `--prepare` verifies/imports the player's copy;
`--play` builds the game process environment and runs `sp2-v552.exe` directly.
The original standalone launcher is neither invoked nor installed over.
The integration helper does not open the legacy launcher window. Starting it
without Easy Setup arguments exits with code 1 and instructions to complete
Easy Setup in RecompLauncher. The message is saved in `logs/startup-error.log`
and appended to `logs/launch-progress.log`; no compiler/game child is started.

The ZIP contains the game program, separate launcher, SDL3/zstd, native hactool,
shader-translation dependencies, module metadata, instructions and notices.
Player inputs, saves, keys and generated caches are excluded. The package does
not download or install its Windows/.NET prerequisites.

## Inputs and published-app compatibility

A v5.5.2 NUP or merged ExeFS/RomFS folder is keyless. Base XCI/NSP input takes the
v5.5.2 update plus the player's `prod.keys`. The importer reads matching common
tickets bundled in NSP/XCI archives, including update and DLC tickets. Their
encrypted title keys go directly to native hactool for decryption with the
player's keys; they are not printed or added to the shared `title.keys` file.
An explicit matching `title.keys` entry takes precedence and is required for
personalized tickets or content without a usable bundled ticket. Two optional
NSP inputs cover Octo Expansion and bonus Octo gear. Setup checks the resulting
module build/hash.

The manifest declares `prod.keys` and `title.keys` as per-game key-file inputs.
Only encrypted XCI/NSP formats require them; NUP and extracted-folder input remain
keyless. Select the update for encrypted base input; leave it empty for NUP/folder
input. The game input checks USA base ID `01003BC0000A0000` and update ID
`01003BC0000A0800`; setup still verifies the resulting v5.5.2 module build/hash.
An unreadable title ID is not proof of a matching game.

Beta.70 predates these declarations. Update RecompLauncher before using this
manifest. No keys are supplied or downloaded by this project; bundled tickets
are read only from the player's selected files.

## Settings and input bindings

**General → Skip opening tutorial** is optional and defaults to **Off**. Turn it
on before Play to advance the opening tutorial goals through the game's normal
transitions. The helper must first create and byte-verify a save backup under
`{data}/tutorial-skip-backups/`. Portable backups copy the actual `{data}/saves/`
folder. If backup creation or verification fails, skipping is disabled for that
launch and normal startup is attempted without tutorial-skip changes to saves
or tutorial goals. The warning is recorded in the native game log. Changing
this setting does not invalidate the shader cache.

**Display → Graphics preset** selects Enhanced (existing behavior) or Performance
(original game sizing/filtering). **Diagnostics → Renderer recording** defaults
to bounded Timing capture. Close normally to save `logs/performance-frames.csv`.
See [heavy-stage profiling](RENDERER-PERFORMANCE.md) for comparison instructions,
recording limits and the distinction between host wait time and GPU execution.

The local v1.0.6 build also exposes **Display → FSR 1 upscaling** (off by default)
while retaining the game's original rendering dimensions. Presentation preserves the selected game
aspect with black bars. See [FSR and aspect validation](FSR-ASPECT.md) for limits.
Press **Ctrl+F3** while playing for session-only FSR, sharpening, fullscreen and
FPS/RAM controls. The panel blocks game input but does not pause the game.
Startup-only settings remain in RecompLauncher and require a restart.

Choose **Game Settings → General → Game language** before pressing Play. The
selection is saved by RecompLauncher and applies on the next launch; English (US)
is the default. Available choices match the USA dump's message assets: English
(US/UK), French (France/Canada), Spanish (Spain/Latin America), Japanese, German,
Italian, Dutch and Russian, plus the optional **Tiếng Việt** (Vietnamese) UI/HUD
Phase 1 overlay with `.bfotf` font glyph support. This does not change save data.

The game page exposes window mode, dynamic resolution, ultrawide, FPS/RAM overlay,
Switch Pro input, mouse aiming and twenty keyboard/mouse actions. Native binding
chips write human-readable names to `{data}/controls.json`. The portable launch
path translates them to the game's `NX_BIND_*` virtual-key values on every start.
Up to four keys/buttons per action are supported; clearing all chips unbinds it.
F3/F11 are reserved; F1 is available for normal bindings. Mouse aim captures
automatically while focused, releases for Alt-Tab or the Ctrl+F3 settings panel,
and recaptures on return/panel close. Right mouse does not control capture.
The runtime does not support mouse-wheel bindings.

Setup initializes this file from this edition's `launcher/settings.xml`, if
present. Existing standalone AppData preferences remain separate. Invalid input
configuration reports an error and is not silently rewritten.

## Portable data and launch limits

`RECOMPLAUNCHER_DATA` / `--data` select one `recompdata` root. It contains saves,
retained extraction, cache, logs, launcher preferences and control mappings.
An already-built setup exits with `progress 1 Already built`; retained input can
rebuild missing module images without the original archive. Invalid new input
preserves the last valid setup receipt. Setup/game access uses a per-data lock.

Dynamic resolution and ultrawide default off. The launch path retains a 10 GiB
private-memory guard. Standard defaults to a 2 GiB free-system-memory floor;
Low memory defaults to 1 GiB. It does not add
a timed shutdown or automatic game input.

Under **Game Settings → Memory**, Low memory targets 8 GB testing by lowering
the image residency target from 1536 to 768 MiB, retained command-list budget
from 256 to 64 MiB, and shader-module cache cap from 256 to 128, with two shader
preparation workers. These are cache targets, not a total process-memory cap.
More cache eviction can increase disk access and stutter, especially on an HDD.
The startup free-RAM requirement is 2 GiB in Low memory and 5 GiB in Standard.

**Minimum free system RAM** offers Auto, 2 GiB, 1 GiB and Off. Off disables the
startup free-RAM requirement and the runtime free-RAM floor, while retaining the
10 GiB private-commit guard. The overlay shows the selected floor (0.0 for Off).
Low-memory options do not invalidate shader preparation. Windows guard boundary
and parser checks, startup threshold checks and 85 synthetic startup checks pass;
8 GB gameplay and performance have not been validated.

## Shader preparation before Play

The portable `--play` path runs `sp2-v552.exe --compile-shaders-only` before
starting gameplay when preparation is missing or stale. Both phases use the same
portable asset root, compiler tools and `recompdata/cache/spirv` cache. The helper
waits for the precompiler to exit. Cancel/fatal errors prevent gameplay; partial
results retain asynchronous first-use fallback and retry on the next launch.
Successful preparation records validated cache entries against shader assets,
compiler files and runtime/module identity. Current preparation is reused.

`Prepare Shaders.cmd` calls the helper's `--compile-shaders-only` mode with the
same portable settings, without starting gameplay. Preparation has its own
`recompdata/logs/shader-preparation.log`; gameplay retains `game.log`.

## Validation and limits

The per-game key manifest passes the RecompLauncher 0.95.0-beta.1 SDK schema.
Both manifest copies match. Configuration checks cover keyless NUP/folder input,
encrypted base/update/DLC key dependencies, USA IDs and CLI key forwarding.
Twenty-two upstream Easy Setup UI regression checks and twenty-eight installed
helper ticket/import checks pass. These are automated checks; interactive Easy
Setup with this manifest and a full encrypted import have not been rerun.

Fifty-nine portable input checks cover migration, changed/cleared bindings,
separate data roots, invalid configuration and a real environment-capture child.
Twenty-eight ticket/import checks cover ticket layouts and malformed input,
base/update/DLC extraction, exact rights matching, explicit-key fallback,
personalized tickets, conflicting tickets and log redaction. Run them with
`tools/tests/windows/test-ticket-import.ps1 -Launcher <built-helper.exe>`.
Thirty-four subprocess checks exercise the actual portable CLI with a synthetic
native child, proving precompile-before-game ordering, cache reuse/invalidation,
manual preparation, cancellation/fatal errors and partial-result retry.
Synthetic NUP setup, retained rebuild and invalid-input recovery are checked on
the packaged executable. The current manifest is checked against the SDK schema
from RecompLauncher 0.95.0-beta.1. Earlier installed-app checks accepted the legacy
setup manifest and displayed the binding editor;
interactive rebinding was not counted as a completed UI test.

Full encrypted import was not rerun during v1.0 release preparation. The
subsequent ticket fix was checked with a USA base XCI, v5.5.2 update NSP, Octo
Expansion and bonus gear NSPs: all three imports used bundled common tickets,
both module images passed verification and setup reached `Ready to play`.
Live gameplay, non-Windows platforms and online behavior were not rerun.
Existing gameplay limitations remain:
see [current status](https://github.com/bangmcpe3321/sp2recomp/blob/main/docs/STATUS.md)
and [release validation](https://github.com/bangmcpe3321/sp2recomp/blob/main/docs/releases/v1.0.3-validation.json).

Portable Play uses one progress window through cache indexing and game-window
startup. The native compiler-only child streams `SP2_SHADER_PROGRESS` lines
when `NX_SHADER_PREPARATION_PROGRESS=1`; a fresh per-launch cancellation file
lets the helper stop its owned precompiler. These flags are removed before
gameplay. Direct native preparation keeps its original dialog. Automation may
set `SP2_LAUNCH_PROGRESS=0` to keep status logging without opening the helper UI.
Status is written to `recompdata/logs/launch-progress.log`.

## Normal Play and manual Verify / Repair

Completed shader caches are consolidated once into a read-only indexed file for
runtime loading. This first, cancellable pass can take several minutes on HDD
and needs additional disk space. Later Play checks a small pack receipt rather
than rebuilding it. See [indexed shader storage](INDEXED-SHADER-CACHE.md).

Normal portable Play checks a small completion record and the saved index's
file stamp, rather than opening every shader file. An existing completed index
is adopted once after a bounded structure check. The renderer retains its
validation when shaders are loaded. Shader compatibility has its own identity,
generated from shader-related source files when building the launcher. Replacing
the game executable for mouse/input changes does not invalidate shaders.
Known setup/content, shader/compiler or index changes trigger preparation again;
shader/compiler changes preserve the old cache under `cache/shader-history`
before preparing and validating compatible outputs. Canceled or partial
preparation is not marked complete. Direct edits to individual game assets are
not detected by this quick path: run manual verification after those edits.

For a full check, close the game and run **Verify Repair.cmd** in the installed
folder. RecompLauncher also offers **Open Verify / Repair** under Game Settings;
this opens the maintenance folder containing the same shortcut. The supported
launcher action API opens folders rather than executing arbitrary commands.

Manual verification runs the shipped SPIR-V validator over cached shaders,
preserves invalid entries under `recompdata/cache/shader-repair`, and rebuilds
missing or damaged stages discoverable in game/DLC assets. It never starts the
game. Cancel stops owned compiler work. Saves and game inputs are not changed.
`Prepare Shaders.cmd` remains available for an explicit asset/precompile pass.

The helper CLI is `--verify-shaders --data=<portable-data-folder>`. Normal Play
does not perform the full integrity scan. See the
[manual verification record](https://github.com/bangmcpe3321/sp2recomp/blob/main/docs/releases/v1.0.3-manual-verify.json)
for test scope. Cold HDD launch time and gameplay FPS have not been measured.
