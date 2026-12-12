# Descriptor input validation — local v1.0.6

This is the first implementation step from the
[Splatoon 3 renderer comparison](SPLATOON3-RENDERER-COMPARISON.md).
It measures opportunities to avoid repeated graphics buffer-descriptor preparation.
It does **not** itself skip uploads, descriptor construction, texture work or Vulkan calls.
No FPS improvement is claimed for this validation mode.

## Enable for an approved diagnostic run

In RecompLauncher, select **Diagnostics → Descriptor input validation →
Validate (research)**, or pass `--descriptor-memo=validate` to
`sp2recomp-helper.exe --play --data=<portable-data-folder>`.
Off (`--descriptor-memo=off`) is the default and clears inherited diagnostic state.
The helper accepts no `reuse` mode. This setting does not invalidate prepared
shaders or rebuild their indexed pack.

Play a representative heavy section, then close normally. `recompdata/logs/game.log`
records cumulative `descriptor input validation` counters periodically and on normal
close. Use Off for normal gameplay and FPS comparisons: validation adds work.

## Scope and invalidation

Only consecutive eligible vertex/fragment graphics draws are candidates. Storage
buffer bindings, storage images, pending GPU-written buffer regions, slow-path
experiments and uniform-dump/probe diagnostics exclude a draw. The supported
read-only sources are support data, shader constants, uniform blocks,
uniform-as-storage and driver constants, with single buffer descriptors in sets 0/1.

The key stores explicit scalar values for shader/program/layout identity, dynamic
binding mask, viewport width/height, all bound uniform/storage ranges, submit
generation, replay mark, resource incarnation and the conservative upload epoch.
List entry/exit (including nested lists), upload reset/invalidation, inline uniform
updates, compute dispatch and counter-write commands break candidate continuity.
An epoch or resource change during construction rejects that observation.

Every candidate still executes the original buffer builder. The comparison owns
copies of each output buffer handle, offset, range, set, binding, descriptor type,
dynamic offset and dynamic mask. It retains no scratch-vector pointers, guest
bytes, GPU images or per-draw history. One fixed-size input/output pair is retained;
the input key is not initialized or copied during normal Off-mode draws.

Texture gathering/readiness, feedback handling, image restoration/transitions,
render-pass ordering, descriptor-set caching and final binding remain active.
The existing GPU lock serializes replay and counter reporting.

The December 8 production optimization adds narrowly scoped read-only uniform
upload hints and direct texture-binding hints; see
[buffer/texture lookups](BUFFER-TEXTURE-LOOKUPS.md). Validation still executes the
current production buffer builder and all descriptor/image-state work. It does
not compare that builder against the older pre-hint implementation; the separate
byte/lifetime and routing fixtures cover those changes.

## Read the counters

- `attempts`: calls to the original descriptor builder during validation.
- `eligible`: calls inside the conservative scope above.
- `candidates`: consecutive eligible calls with equal input keys.
- `equal`: candidate output descriptors matched the preceding snapshot.
- `mismatches`: equal input keys produced different output descriptors. The original
  outputs are always used. The first eight mismatches log the frame, shader,
  source/index, changed tuple fields, old/new descriptor values, actual support/
  constants scratch-fallback flags, cache usage and upload-byte positions.
- `unstable`: construction crossed an invalidation boundary or exceeded the fixed
  output shape/size limits; no snapshot is retained for it.

Candidate/equal counts measure potential coverage and descriptor-output equivalence.
They do not prove guest bytes stayed immutable, establish every host-pointer
incarnation, measure saved milliseconds or establish a safe rendering shortcut.
Any future reuse implementation needs those conditions resolved and its own
gameplay/correctness evidence. Zero candidates would instead justify narrowing the
key or choosing another target; it is not a reason to bypass invalidation.

## Offline validation

The portable C++ test covers input-key changes, output differences, invalidation,
bounds and counters. The changed native translation units are compiled and linked.
The helper fixture verifies default/explicit modes, stale-environment removal,
invalid-mode rejection and unchanged prepared-cache reuse without starting gameplay.
Offline checks do not establish live candidate coverage or an FPS benefit.

## First approved run, December 7

The initial build closed normally after 14,234 recorded intervals (331.08 seconds).
Whole-session FPS was 42.99, including loading, menus and interval-2 sequences;
many slower 300-frame windows were around 38–46 FPS. Private memory logs reported
a 6.01 GB peak and 5.86 GB near exit, with no RAM-guard termination. Workload and
diagnostic overhead prevent a causal FPS comparison with the previous run.

Of 13,345,562 builds, 7,875,169 were eligible and 1,533,412 were candidates:
1,528,617 matched, 1,419 differed and 3,376 candidates became unstable. The overall
unstable count was 71,839, including non-candidate observations. Equal outputs
covered 11.45% of all builds, not 99% of rendering work.

Reuse remains disabled. The initial run recorded no old/new tuples, so its
mismatches cannot establish which allocation policy caused the differences.
Host-block fallback, dedup variants and shared-zero replacement are hypotheses.
The next build adds the bounded first-difference details described above; those
details still require an approved gameplay run.

## Detailed run and support cache change

The detailed run closed normally after 7,984 intervals (196.81 seconds), with
40.57 whole-session FPS and about 35–40 FPS in the higher-draw workload buckets.
The last memory samples reported a peak of 5.88 GB. Of 939,001 candidates,
935,927 matched, 1,044 differed and 2,030 became unstable. This is not a matched
performance comparison with the longer first run.

All eight bounded mismatch records were from frame 688. Their first differing
binding was the 1,392-byte support buffer at set 0/binding 0: only the dynamic
offset changed, the support cache was full at 32/32 and its scratch fallback was
active. The driver-constant cache was unused. Those records explain the sampled
mismatches; the remaining differences were not captured individually.

The next local build separates the viewport support cache from the driver-constant
limit: 128 immutable support blocks, retaining the existing 32 constant blocks.
An exact-bit last-hit check avoids repeated scans for consecutive identical
viewports. Entries retain stable addresses and are only recycled at the existing
submit reset boundary. At capacity, an unseen viewport still takes the original
fresh-copy path; no live entry is evicted or overwritten.

The support blocks occupy about 175 KiB at the new bound, approximately 131 KiB
more payload than the old limit (plus small pointer metadata). Validation logs
now include high-water, scratch-fallback and last-hit counts, and cumulative
mismatch categories for no scratch/support/constants/both fallbacks. Descriptor
skipping remains disabled. Byte-equivalence and cap/reset tests can validate this
cache change offline; its gameplay coverage and FPS impact still need measurement.
