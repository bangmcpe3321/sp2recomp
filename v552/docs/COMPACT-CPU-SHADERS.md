# Lossless CPU shader storage — local follow-up to v1.0.5

The measured gameplay run retained 513,001 KiB (about 501 MiB) of CPU SPIR-V.
This change compresses immutable shader words before publishing a cache record,
after reflection and binding masks are computed. Constants and reflection remain
available. A side table preserves the existing ShaderInfo layout and pointer
lifetime for recorded commands and pipelines.

Windows loads the existing package's `libzstd.dll` by its absolute executable
directory path, with dependency lookup restricted to that directory and System32.
If compression is unavailable, fails or saves less than 25%, the original vector
is retained. Small modules are left alone. `NX_SHADER_COMPACT=0` disables packing
for comparisons. No library is downloaded or installed.

Before releasing the source vector, packing restores and compares every byte.
Future reads restore into a temporary vector and check the original size and a
64-bit integrity hash. A failed restore aborts rather than using empty/corrupt
shader words. Readers share immutable compressed storage; each receives its own
temporary uncompressed words. Native modules, compiled pipelines and disk cache
files remain unchanged. Compression occurs before publication, not while another
thread is reading the record.

The compatibility-source normalizer excludes explicitly marked lossless-storage
fields/helpers and diagnostic code. Stripping these blocks reproduces the
published shader-format/reflection sources exactly. The helper's compatibility
identity matches the installed v1.0.5 helper, so this storage-only change does not
invalidate completed preparation. Actual shader/compiler changes remain tracked.

## Validation

The standalone `tools/tests/windows/packed-shader-words-test.cpp` fixture includes
the production storage header. Linux ASan/UBSan and the Windows build (using the
packaged DLL) passed byte-for-byte round trips for 512 local cached SPIR-V files,
400 concurrent restores, corrupted backing rejection, small-module bypass and
incompressible-data fallback. Of the sample, 480 modules compressed:

- Original: 36,475,040 bytes.
- Retained: 10,171,462 bytes, including uncompressed fallbacks.
- Reduction: about 72% for this sample, not the entire gameplay working set.

All three changed native units and the combined executable built. The helper's
91 synthetic startup checks passed. That fixture run bypassed the Standard
5 GiB host-RAM preflight for its tiny synthetic child because the host did not
have enough free RAM; real game settings/guards were unchanged.

Gameplay RAM savings, first-use decompression latency and long-session behavior
still need measurement. Sparse storage totals are logged at the first packed
stage and every 1,024 packed stages. Full owner sampling stays disabled locally
after its observed 8–11 ms collection cost. No release is published by this change.
