# Immutable upload hints and bounded loading diagnostics — local v1.0.6

Support blocks, driver-constant blocks and shader-owned constant data already have
immutable content and stable identities within a submit. The buffer builder still
looked up their existing upload slices through the general upload-dedup path even
when other draw inputs changed and the larger prepared-set snapshot could not
hit. The new fixed hints retain those borrowed slice descriptors directly.

## Scope and lifetime

Slots follow the existing 128 support blocks, 32 driver-constant blocks and six
shader stages: 166 entries, **10,624 bytes** on Windows x64. Each hit requires the
exact source pointer, byte count, padded size, upload invalidation epoch and submit
generation. A submit reset changes the generation; ring resets, list boundaries,
inline updates, dispatches and counter operations retain their existing epoch
invalidation. An allocation that crosses an epoch cannot publish its result under
the old one. No copied guest data or owning GPU resources are retained.

Null/empty sources, out-of-range slots, slow paths, disabled dedup and pending
GPU-written ranges take the original preparation path. Host scratch fallbacks do
not use these hints. Shader constant data uses the original `buffer_of` path on a
miss, including the GPU-written-range check. Host support/driver blocks use their
existing `dedup_upload` path on a miss. Dynamic offsets, texture readiness/layouts,
descriptor construction/binding, writeback and draw ordering are preserved.

The prototype is **Off by default** after the first gameplay comparison did not
establish an FPS benefit. Native research builds can enable it with
`NX_IMMUTABLE_UPLOAD_HINTS=1`. The portable helper clears inherited `NX_*`
experiments, so ordinary portable launches retain the earlier preparation path.
Normal close logs immutable-slice hits, original prepares and fixed metadata.

## Early loading gap

The previous normal run recorded a 3.229-second interval at frame 403, with only
ten draws, 0.27 ms replay and 1.02 ms submit work. That establishes a gap mostly
outside measured submission work; it does not identify its cause.

The new `SlowLoadScope` records elapsed time for first-use shader loading and the
Yaz0 snapshot/hash and validation/decode paths. It leaves the complete Yaz0
pre-write validation, protected source snapshot, hash, decoder checks and
concurrent-source-mutation checks active. Operations taking at least 100 ms log
their input and start/end frame, capped at 16 reports per category.

With Timing recording enabled, intervals of at least 250 ms also report the
change in cumulative shader/Yaz0 time and call counts since the preceding present,
including many individually fast operations. There are at most 16 gap reports.
This data includes completed work on other threads and can overlap renderer/GPU
work; the figures are not exclusive costs and must not be added into a frame
budget. Operations crossing an interval boundary are counted when they finish.
The first sample establishes a baseline. There is no retained per-asset history,
new worker or per-frame file write. Existing file reads already log when they take
at least 30 ms.

These diagnostics do not fix the unidentified loading gap; the next approved run
is needed to narrow its cause. No gameplay has run with this new candidate.

## Offline checks

- Extracted production immutable-hint, buffer-preparation and upload-dedup paths:
  **12,291 byte/padding/lifetime checks per mode**, identical data digest with
  hints enabled, disabled and dedup disabled. Cases include changed size/padding,
  source updates/invalidation, submit reset, ring rotation, null sources, invalid
  slots, slow paths and GPU-written data. Windows and Clang ASan/UBSan pass.
- Full extracted production builder/set resolver/binder: **25,407 checks** and
  1,938 draws per mode; identical output digest with immutable hints enabled or
  disabled, prepared-set reuse enabled or disabled, validation and no-dedup modes.
- Existing support-block suite: **9,250 checks**. Yaz0 Windows suite passes the
  patched wrapper, unreadable/freed/partially inaccessible sources, stream bounds,
  captures, concurrent mutation, host-filesystem correlation and canaries.
- Slow-load tests cover threshold, frame reporting, clock rollback, concurrent
  output caps, short-operation aggregation and independent categories. The actual
  frame recorder passes eight bounded-history/CSV/disabled scenarios.
- Native sets, shaders, recorder and Yaz0 objects compile and link. Prepared shader
  compatibility remains
  `sp2-shaders-v1:a386cf4760f090692561b648a407f34d875f2692ed1282c4b2d1827afa923ba2`.

Seven alternating Windows synthetic samples: one million pairs of immutable
uploads **16.741 → 8.744 ms** median. A 200,000-draw builder/binder fixture with
changing uniforms (outer prepared-set reuse misses) **45.746 → 42.926 ms**.
These are isolated CPU timings with simplified device/address lookup, not a
gameplay FPS prediction. Evidence is retained in
`D:\nintendo\sp2-immutable-uploads-20261208\validation.json`.

The preceding prepared-set optimization measured 52.44 FPS in interval-1 sections
and about 5.82 GB peak private memory. It is the comparison baseline, not evidence
of an FPS gain from this new immutable-upload change. Keep native handheld/FSR,
dynamic resolution Off and ultrawide Off for the next approved comparison. No
automatic game launch or shutdown; nothing pushed or published.

## First gameplay comparison and default rollback

The first approved prototype run closed normally at a reported 5.88 GB private
memory peak. It recorded 7,179,042 immutable-slice hits and 15,330,974 original
prepares. Interval-1 sections averaged 50.45 FPS, compared with 52.44 FPS in the
preceding normal run. The 1000–1499-draw group measured 49.32 FPS / 17.02 ms
replay versus 51.47 FPS / 16.19 ms. The captures differ and do not prove the
prototype caused the slowdown, but they do not establish a gameplay benefit.
The prototype was therefore made opt-in, with direct original call paths when
disabled. Earlier prepared-buffer-set reuse remains enabled.

The 3.209-second gap at frame 404 recorded 1.0 ms total submit time and zero
completed shader or Yaz0 calls during that interval. Its cause remains unknown;
the timed operations do not explain it. Separate asset work took 413.2 ms for
Yaz0 validation/decode of the effect archive and 324.8 ms for the plaza model,
while presentation advanced across those operations. Those durations cannot be
equated with a complete rendering stall. Full evidence is under
`D:\nintendo\sp2-immutable-uploads-20261208\run-20261208-203633-63fc2286`.

The rollback-default build keeps the bounded loading diagnostics and prepares a
sampled Detailed CPU run to rank the remaining costs. It does not launch that run
automatically. Diagnostic FPS is not a normal-mode performance comparison.
