# RomFS mods (development source, not released)

Production filesystem HLE passes the standalone Windows fixture with metadata
fast mode both off and on, including junction-escape rejection and byte-based
cache invalidation. An isolated full executable linked successfully; gameplay
is not verified. The current release does not acquire this feature from source
edits.

Integration candidate: `v552/build/mods/local-delivery-20261221/candidate/sp2-v552-mods-bcat.exe`,
SHA-256 `419bbc92bfcbfdf2af588e077cd4db9f3bd39e9ad740f7b0e1c86588b69b86f1`.

The first approved run detected GAMBIT's 436 RomFS files and cache identity
`98ae58d4d7cada8985daafc4795ad6422d683551`, then aborted during BCAT startup,
before gameplay. Empty-cache service initialization is corrected and regression
tested in `candidate-startup-fix/sp2-v552-mods-bcat.exe` beside the first candidate
(SHA-256 `d208898480e61b7931821c59bbe236c08291f22b93864073c805c0b87870b263`).
The corrected binary has not been launched; fresh approval is required.
Its private `BUILD.json` records source hashes and unchanged original objects.
The existing stutter-test executable and shared sources were not replaced.

## Folders

Place each mod under `<portable data>/mods/<name>/romfs/`, preserving the game's
relative paths, for example `mods/90-textures/romfs/Model/Player00.Nin_NX_NVN.szs`.
With no `RECOMPLAUNCHER_DATA`, use `<game data root>/mods/`.
`NX_MODS_ROOT` selects a different mods directory. An extracted USA Atmosphere
layout also works: `<name>/atmosphere/contents/01003BC0000A0000/romfs/`.
If both layouts exist in one mod, the direct `romfs` directory wins.

Names sort in descending path order: `90-textures` takes priority over
`10-textures`. Prefix names with numbers to make priority explicit. Names starting
with `.` are disabled. Restart after adding, changing, removing or disabling mods;
do not edit active mod files while the game runs.

Only the main game's RomFS mount is overlaid. Missing files fall back to the
original dump; directory listings merge base and mod entries without duplicates.
Unreadable or escaping overrides fail instead of silently using a lower layer.
Traversal, drive/stream paths and symlink/junction escapes are rejected. Linked
content inside a mod is unsupported for cache fingerprinting. Initialization
errors stop mod initialization and are logged; mods never write into the base
dump, saves or DLC.

Pipeline recipes, Vulkan pipeline caches and transformed module caches use
`<cache>/mods/<content fingerprint>/`. The fingerprint includes ordered mod paths,
file names and all file bytes; changing bytes invalidates it even if size and
timestamps are unchanged. Base translated shader bundles remain shared because
the existing lookup keys identify the actual shader bytes. No existing cache is
deleted. Hashing large mods adds startup I/O; the first modded run needs its own
pipeline warmup.

## Downloaded mods

After a verified build, set the environment in the process that starts the game:

```powershell
$env:NX_MODS_ROOT = 'C:\Users\Hexa\Downloads\mods'
```

This recognizes GAMBIT's USA RomFS assets without moving or changing the download.
It does **not** apply `Gamblitz Patches/*.ips`, ExeFS binaries or Atmosphere host
files. EUR(0.8.0) has ExeFS modules but no supported RomFS directory, so it is not
loaded. GAMBIT's gameplay features may depend on its executable patches; loading
its assets alone does not establish compatibility or supply offline bots.

Packed files are replaced whole. An individual member inside `Pack/Map.pack`
cannot be replaced separately by this overlay. Mods must match USA game v5.5.2.
There is no native-code plugin loader, IPS conversion or automatic save migration.

## Offline checks

Close the active game normally, then run from the checkout:

```powershell
python v552/tools/tests/windows/test-romfs-mods.py
```

This builds production filesystem HLE against isolated synthetic files and checks
priority, base fallback, merged directories, invalid paths, read-only access,
DLC/save isolation and fresh-process cache invalidation. It does not boot the
game. File-symlink coverage reports a skip if Windows does not permit fixture
creation; the Windows junction check passed separately. The runner refuses to
compile while a game/driver process is present.

## Splatfest

Archived festival delivery data is not a ready-to-use RomFS mod. The separate local
BCAT service and event-preparation tool pass offline fixtures; festival activation
and local matches remain unverified. See [Splatfest scope and evidence](SPLATFEST.md).

Offline bot matches remain unimplemented. Existing LAN transport and read-only
AI probes do not establish an offline match session, spawning, navigation or
player-controller ABI. See [AI hook evidence](AI-HOOKS.md); no private server,
authentication bypass or fabricated bot controls are introduced here.
