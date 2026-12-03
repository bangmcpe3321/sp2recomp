# Review: filesystem/Yaz0 diagnostics and runtime bundle

Reviewed locally on 2026-12-04. No gameplay or security scans were started.

## Follow-up verification: all three original findings resolved

Re-reviewed the revised source on 2026-12-04 and reran the checks locally:

- `test-patch-yaz0-guard.py`: PASS for two-file preflight, simulated write-failure
  rollback, idempotence and parity with the wrapper embedded in the C++ fixture.
- Rebuilt the revised Windows fixture with clang++ C++20 / O1 and ran it: PASS
  for the actual patched wrapper, inaccessible/freed/partially unmapped source,
  valid and malformed streams, portable/development captures, host filesystem
  correlation/concurrency and canaries.
- Source inspection confirms that `yaz0_enter(CPU&)` takes the bounded snapshot
  and redirects the wrapper's source pointer before its header reads; subsequent
  validation/decode use that same snapshot. Portable captures now resolve under
  `RECOMPLAUNCHER_DATA/logs`.

No remaining blocker was found in this follow-up for the three reported items.
The findings below are historical and describe the earlier implementation.
Full executable integration, interactive Open Logs and gameplay have not been
verified here. The original reported invalid-stream trigger remains unconfirmed;
do not close the GitHub crash issues based on offline tests alone.

## Original findings (resolved by the revised implementation)

1. **P1 — unreadable headers can still crash before the guarded copy.**
   `yaz0_enter()` in `v552/runtime/src/yaz0_guard.cpp:484` rejects null pointers
   and short lengths, but returns non-null unreadable pointers unchanged.
   The hook then executes the original wrapper's header loads before reaching
   `yaz0_guarded_decode()`. A freed/unmapped source can therefore fault before
   the `UnreadableSource` diagnostic. Safely snapshot/check the header at entry
   and make the original wrapper consume checked data, or route the complete
   wrapper through the guarded snapshot. Test the actual patched wrapper with
   an inaccessible source page; the current fixture calls guard APIs directly.

2. **P2 — applying the hook is not preflighted across both files.**
   `v552/patch_yaz0_guard.py:83` writes `code_529.cpp` before reading/checking
   `code_553.cpp`. An isolated test with a changed second-file anchor confirmed
   the first file is modified before the script rejects the second. Read and
   transform both files successfully before writing either; use rollback or
   recoverable atomic replacements for write failures. Keep the NSO version/hash
   checks and idempotence checks.

3. **P2 — portable captures land outside the launcher logs directory.**
   `v552/runtime/src/yaz0_guard.cpp:282` uses `data_root().parent_path()/logs`.
   Portable `data_root()` is `recompdata/game/content-<id>`, so captures go to
   `recompdata/game/logs` instead of `recompdata/logs`. Use the portable
   `RECOMPLAUNCHER_DATA` root when available, retain the development fallback,
   and test both layouts. Validate that Open Logs exposes the resulting capture.

## Checks that passed

- Compiled and ran the partner's real Yaz0/host-FS fixture on Windows. It passed
  valid streams, malformed/truncated streams, output canaries, capture bounds,
  file-read correlation and concurrency checks. Local tutorial asset files were
  available at the fixture's expected paths.
- The real generated-code hook transforms are idempotent and reject changed
  instruction anchors. The failed second-file preflight finding above was
  reproduced on copies, without editing the private generated build.
- Largest compressed `.szs` in the local prepared game was 62,901,349 bytes,
  below the guard's 64 MiB staging limit. This does not prove every supported
  input is below that limit; profile loading cost before shipping always-on
  copying, SHA-256, validation, and the second source copy.

Passing these tests does not prove the original GitHub crash trigger is fixed.
The snapshot/pre-write validation prevents malformed streams from causing the
identified output overrun, but field evidence is still needed for its origin.

## Shader compiler deployment work

The native backend now prefers a private `runtime/dotnet.exe` beside the shader
tools. A bundled-runtime manifest with a missing host fails explicitly; legacy
unbundled installs retain the system-host fallback. The packaging scripts stage
the .NET 10 base runtime, licenses and dependencies, then check file hashes.
The compiler remains C#; players need no separate .NET installation.

Four real shaders passed the native compiler/validator/cache backend with system
.NET paths invalidated and PATH excluding dotnet. All four SPIR-V outputs matched
the system-runtime baseline byte-for-byte. See `v552/docs/BUNDLED-SHADER-RUNTIME.md`.

Local build/test evidence: `D:\nintendo\sp2-private-runtime-20261204`.
The existing private-runtime native candidate rebuilds only the shader compiler
object on the v1.0.3 baseline. It was created before this follow-up and still
excludes the partner's filesystem/Yaz0 changes. A new integrated build is needed
to combine both sets of changes. Nothing from this work has been published.
