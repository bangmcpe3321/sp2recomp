# Changes

## 1.0.5 — Unreleased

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
  unverified. This version has not been published.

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
