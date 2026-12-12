# Splatoon 3 renderer reuse review — 7 December 2026

Reviewed the current local `D:/nintendo/Inksplash3-recomp` working tree, including
its uncommitted renderer changes. HEAD is
`1d03c30d4b1384a7155c38dc55927e23f998948d`. The v12.0.0 work directory's
`build-vk/build.ninja` points its device/exec/textures objects to this repository.
This is a local source review, not verification of the latest remote repository
or a performance comparison of the two games. No Splatoon 3 files were changed,
and no game was launched. This report does not implement the candidates below.

## Architecture and practical limits

Both backends translate NVN rendering to Vulkan, but S3 uses the vendored
TotK/LASRecomp C backend and its Maxwell-to-GLSL/shaderc path. S2 uses its C++
NVN replay backend and separate prepared shader translator. Object layouts,
descriptor bindings, resource lifetimes, command recording and shader keys differ.
Use the ideas with S2-specific implementation and tests; copying the whole backend
would replace substantial working code and would not establish better FPS.

The S3 project's performance documentation itself records a warm Splatsville
capture near 58–61 ms/frame, around 51 ms renderer execution, and OS memory-budget
pressure. That scene and older build are not comparable with S2's stage test, but
they rule out assuming that S3's renderer is universally faster.

S2's focused run measured roughly 6.02 ms upload reuse/copy out of 24.76 ms
exclusive host time across 743 sampled heavy frames. Traversal averaged 2.38 ms,
texture handle resolution 1.96 ms and descriptor preparation 1.21 ms. Instrumented
host categories include their measurement/lock costs and are not GPU timestamps.
The upload allocator microbenchmark and latest gameplay runs do not establish a
controlled causal FPS improvement; target repeated resource work next.

## Candidates, in recommended order

### 1. Cache unchanged descriptor-building inputs

S3 `runtime/nvn/vulkan/exec.c:6305` (`stage_set`) has a per-stage input memo.
Its key checks program/layout, submission/list/frame, descriptor-pool and image-view
generations, bound textures, uniform/storage ranges, constants and dynamic offsets.
On a valid hit it returns the already-built set and offsets without rebuilding
all writes. Storage images, global-memory shaders and special feedback cases are
excluded. Its diagnostic mode can rebuild the would-be hit and report mismatches.

S2 `nvn_sets.cpp:393` already caches finished descriptor writes; however,
`build_sets` at line 473 still resolves and stages many inputs before that cache
can hit. A guarded input memo could avoid some of the measured upload, handle and
descriptor work, rather than only avoiding native descriptor updates afterward.

Suggested first implementation: count potential hits while still doing the full
existing path, compare descriptors AND dynamic offsets, then enable skipping for
proven read-only graphics bindings. Include inline uniform updates, compute
writes, range invalidation, ring rotation, resource incarnation, texture uploads,
image layout transitions and pool reuse in invalidation. Equal binding addresses
alone are insufficient: their bytes can change mid-submit. Avoid suppressing
writeback, clear/transition, image-residency or other per-draw side effects. Keep
fixed bounded metadata and an opt-out. This is the preferred near-term FPS target.

### 2. Record complete pipeline recipes and warm previously seen variants

S3 `exec.c:3473` records program code/content keys plus graphics pipeline state in
`cache/precompile.bin` and rebuilds previously seen programs/pipelines ahead of
use. Graphics and compute variants are recorded separately; a raw driver cache
does not itself recreate live VkPipeline handles. Its background history writer
(`cache_writer.h`, `docs/PERFORMANCE.md:192`) owns snapshots, has a 16 MiB queue,
drops optional new hints on overflow, and drains accepted work at normal close.

S2 `nvn_pipeline_cache.cpp:43` loads a device/driver-compatible driver blob and
`nvn_pipeline.cpp` creates a live pipeline when a draw first needs it. S2 already
has graphics pipeline libraries, pipeline-key memoization and prepared shader
stages, but not an equivalent persistent replayable full pipeline recipe history.
The 266-pipeline scene-entry event still cost about 713 ms in the last run,
including 387 ms pipeline creation. This candidate targets those first-use stalls,
not the steady upload bottleneck.

Record pointer-free canonical state and shader/layout identities, validate format
versions and bounds, then warm known variants with bounded workers and memory.
Retain small completion records, compatible driver UUID checks and manual repair.
Unseen variants must still compile correctly; never mark partial preparation as
complete. Save hints outside the render-critical path. S2 currently saves its
large driver cache at normal close by default, so S3's asynchronous disk writer
alone would not fix S2's steady replay cost or eliminate pipeline creation.

S3's documentation reports one recorded warm-up replay taking 71 seconds despite
a completed receipt. Do not import an unconditional all-history preload that
reintroduces a long mandatory launch delay on this HDD.

### 3. Dirty-page-tracked GPU buffer mirrors

S3 `exec.c:5671` implements imported guest buffers and VRAM mirrors, with lazy
16 MiB block allocations (`MBLK_SH=24`), dirty-page synchronization, and fallback
copies for volatile, cross-block or shader-written ranges. Its Windows memory
runtime tracks writes with `MEM_WRITE_WATCH` / `GetWriteWatch`, sharing epochs so
one consumer resetting the watch does not hide changes from another.

This could avoid repeating unchanged vertex/index/constant uploads across
submissions. S2 `nvn_dedup.cpp:149` intentionally drops upload snapshots at submit
reset; its current Windows write-watch implementation is unavailable and callers
fall back to hashing. A persistent mirror would need new memory tracking and
versioned snapshot ownership, not just a longer-lived map of upload addresses.

Requirements: detect every relevant guest CPU write, preserve command-list/submit
ordering, handle physical/virtual aliases and pool destruction, retain compute
writeback visibility, fence reused storage, and copy a stable snapshot rather
than reading mutable guest memory at arbitrary GPU execution time. S3's source
records past races and a case where direct PCIe reads increased GPU time without
improving FPS. Keep conservative copies as fallback.

This is the largest architectural reuse candidate for the upload bottleneck, but
also has the highest implementation/correctness cost and extra RAM/VRAM footprint.
Prototype only after measuring unchanged bytes versus actual new copy traffic.

### 4. OS-budget-aware optional GPU allocations

S3 `runtime/nvn/vulkan/shim_vma.c:32` accounts for external usage and reserves
256 MiB within the reported OS heap budget; it refreshes the budget every 64
allocations. Required memory flags remain required. Its device code reports
separate mirror allocation totals.

Adapt the accounting policy before adding persistent mirrors to S2. Respect its
existing private/system RAM guards and image paging; do not move everything to
host-visible memory indiscriminately. GPU memory budget is separate from process
private bytes. A budget check may prevent WDDM paging but does not establish the
current scene is memory-bound.

## Already present or not appropriate to transplant

- Both have upload reuse, descriptor-set reuse, state-bind suppression, cached
  SPIR-V and Vulkan driver caches. S2 also has graphics pipeline libraries and
  pipeline-key memoization. These are not new features to add wholesale.
- S3's fixed-address guest-copy table is an alternative to S2's front-cache plus
  ordered interval index. Replacing S2's index blindly could lose prefix reuse or
  precise overlap invalidation; measure collisions and miss costs first.
- Async replay is not a free switch: S2's existing `nvn_worker.cpp:25` keeps it
  opt-in because an earlier course run multiplied passes and slowed down. S3's
  submission/ownership assumptions do not automatically apply to S2.
- Do not copy S3's strategy of skipping draws/withholding presentation while a
  pipeline is unavailable as a simple stutter fix. Maintain complete rendering
  and correct compute/paint state while changing preparation scheduling.
- Do not return a previous fence instead of the requested one. S3's current
  `objects.c:215` explicitly defaults that experimental lag OFF because it does
  not establish completed paint/readback writes. S2's waits remain intact.
- No DLSS, frame-generation, hardware ray-tracing or verified motion-vector
  integration was found in the reviewed S3 renderer. Its render scaling/spatial
  upscaling machinery does not supply missing temporal inputs for S2.
- S3's narrow geometry passthrough lowering is shader-translation work, not a
  general FPS optimization or full geometry-shader implementation for S2.

## Provenance

The S3 runtime identifies TotK project code as MIT and the vendored NVN backend
as LASRecomp MIT, Copyright 2026 Peiikai. Any copied implementation must retain
the applicable notices; shader compiler/third-party components have their own
licenses. This review copies no implementation or game assets.

## Outcome

Start with a **validation-only descriptor-input memo**, then implement guarded
reuse after its would-skip results match the original path. Separately plan
bounded pipeline-recipe warm-up for scene-entry hitches. Treat persistent dirty
mirrors as a later project with memory-budget and synchronization tests. No code
or binary was changed by this review, no gameplay was launched, and nothing was
pushed or published.
