# Repeated uniform preparation and texture-handle lookup — local v1.0.6

The December 8 capture found 22.8–26.0 ms of host renderer replay in heavier
frames, above the entire 16.67 ms budget for 60 FPS. Earlier sampled CPU categories
identified upload reuse/copy and texture-handle resolution as substantial costs.
This change targets repeated lookups within the existing lifetime rules; it does
not establish a whole-frame FPS gain.

## Read-only uniform upload hints

Each of the six NVN shader stages' 18 uniform slots can remember one prepared
upload slice. A hit requires the same freshly resolved source pointer, byte count,
zero-padded length and invalidation epoch. It reuses an existing read-only ring
slice instead of repeating `buffer_of → read_upload → dedup_upload` lookup work.
All descriptor construction, dynamic offsets and final Vulkan binding still run.

The existing conservative epoch changes on upload reset/invalidation, command-list
entry/exit, inline uniform updates, compute dispatch and counter-write commands.
Hints are also explicitly cleared at submit setup. A ring rotation during a miss
prevents publication of that result under the earlier epoch. GPU-written regions
exclude hints completely, so compute/readback composition follows `written_read`.
Null/zero sources, invalid stage/slot, `NX_NO_DEDUP` and slow-path experiments take
the original preparation path. `NX_UNIFORM_UPLOAD_HINTS=0` is an internal native
bisect switch. The ordinary helper clears inherited diagnostic environment state.

This retains metadata, not guest-byte copies or new GPU allocations. It relies on
the same source-immutability/invalidation contract as the existing upload dedup
cache. Source addresses are resolved each time; mutable descriptor outputs and
image states are not bypassed. The 108 hints total **6,048 bytes** on Windows x64.

## Texture binding hints

The six stages' 32 direct sampler bindings can remember pointers into the existing
fixed handle table. Each hit rechecks the full handle (with the original 32-bit
mask), texture pool, sampler pool and table generation, after replay-mark handling.
Mark/submit changes, changed handles/pools and slow-path modes therefore retain the
original resolution rules. Saturated-table misses remain uncached and clear that
binding's hint. The hint array occupies **1,536 bytes**.

This avoids hashing/probing an unchanged direct sampler binding. It does not cache
`sampled_ready_image`, texture uploads/restoration, depth/shadow decisions, feedback,
pending clears, image views or image layouts. Handle-in-uniform bindings still read
their guest handle and use the original table lookup. Texture and sampler snapshots
retain the same table lifetime and lookup rules as before.

Normal close logs uniform existing-slice hits/original prepares and texture
existing-slot hits. Optional renderer statistics retain their existing reports.
The new fixed metadata totals **7,584 bytes**; the ordered upload cache, its node
pool and its front table are unchanged. A separate node-index design was rejected
before installation because the node-heavy synthetic benchmark regressed.

## Verification and interpretation

- Production uniform hint, buffer preparation and upload-dedup code are extracted
  into a fixture: **52,166** byte/padding/lifetime/policy checks, with hints enabled,
  disabled and dedup disabled. Tests include source mutation/invalidation, changed
  padding, pool-pointer changes, GPU-written data, ring reset, invalid indices,
  null buffers and randomized mixed requests. Clang ASan/UBSan and Windows passed.
- Production texture handle routing is compared with its pre-change source:
  **359,900** equivalence checks. Pool/mark/generation changes, null objects,
  masked handles, slow paths, table saturation and randomized rebindings passed
  under sanitizers and Windows. Resolution calls and hit/miss counts agree.
- Existing support-cache tests pass (9,250 checks plus 36 old-cap reproduction
  checks). Native link, helper startup/input and shader-compatibility checks are
  required before installing the local package.

Windows synthetic medians: one million hot uniform requests approximately
5.21 → 4.72 ms; a deliberately colliding uniform workload 8.94 → 4.72 ms; two
million repeated texture routes 6.14 → 4.72 ms. The uniform fixture preserves the
production cross-translation-unit call boundaries for `read_upload`/`dedup_upload`;
it uses fake device state and does not model a full frame. These figures measure
isolated operations, **not a predicted FPS increase**. Low-reuse/miss-heavy paths
also incur hint checks; actual coverage and net benefit require gameplay timing.

The next approved comparison should use the same heavy area with descriptor
validation Off, temporal inventory Off and lightweight Timing recording. Dynamic
resolution and ultrawide remain Off. Full descriptor validation itself adds work.
Descriptor construction is never skipped by the validation mode, and a zero
mismatch result does not justify broader descriptor or image-state caching.

Nothing pushed or published. The updated local build remains v1.0.6.

The following local step adds earlier reuse of already resolved read-only buffer
sets, guarded by source/lifetime checks. See
[prepared buffer bindings](PREPARED-BUFFER-BINDINGS.md) for its separate validation
requirements. Its gameplay result must not be inferred from the preceding hints.
