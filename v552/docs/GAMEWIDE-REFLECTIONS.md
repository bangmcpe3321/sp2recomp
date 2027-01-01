# Gamewide reflection implementation

The target is stable reflections in story mode, Octo Expansion and other
rendered game scenes, including reflected objects outside the main camera view.
The existing hybrid floor effect does not meet that target. Its ray intersections
are hardware traced, but its radiance comes from the current screen. Raising
resolution or filtering that image cannot remove its visibility limitations.

## Current implementation boundary

### 2026-12-17: offline selector review, no renderer change needed

Saved frame 3889 contains FS `9e9997b39be51a27` twice with the same admitted VS
`d1fa871e72b4c464`; old selector `9fd52ea5b73a5bcd` is absent. First draw 331
has complete readonly CPU input observations. All 1,380 index entries (694 unique
vertices) pass scalar position replay with zero relative error, and production
uniform admission passes the actual saved VS. Undefined varying components remain
unproven; this is not GPU/lifetime/material acceptance or a guarantee of future
visibility. Existing `-MaterialShader` handles route-specific selection without
code edits or rebuilding. Evidence: `material-selection-audit-20261217-163000/`.
Candidate/all 40 fingerprints unchanged; no gameplay or subagents. A fresh approved
manual capture is still required. Step 1 and gamewide reflections remain incomplete.

### 2026-12-17: detached manual run closed, selected material absent

Run `native-vertex-story-20261217-161629/` on `80d69c2b...` closed normally;
no game/driver remains. Frame 3889 saved 855 color-target draws, none using
selected FS `9fd52ea5b73a5bcd`. The full 16 MiB blob budget does not truncate draw
metadata; the 2048-draw limit was not reached. No native capture message or receipt
exists, so independent native output comparison was not possible. Final validation
emitted zero errors/sync hazards/VUIDs and ten warnings, not native acceptance.
Candidate/all 40 fingerprints remain unchanged. Final `CAPTURE-RESULT.json` and
`handoff.md` preserve evidence; next is offline route/material-selection review,
not automatic relaunch. Step 1 and gamewide reflections remain incomplete.

### 2026-12-17: graphics-storage bounds linked, awaiting fresh live approval

Candidate `80d69c2b0e40c36f2b52e643eb565f1bc01d829fa3a75a081d4276ea7d1a1eda`
includes actual graphics descriptor-range tracking. All 19 translation units
compiled and staged linking succeeded with 7,828,844 KiB (7.47 GiB) free Windows
RAM immediately before linking, no conflicts or waiver. All 40 source/header
fingerprints, embedded header and candidate/BUILD independently match. Original
object size/mtime checks and source/git snapshot preservation passed; the prior
executable/BUILD remain backed up. Evidence: `graphics-storage-build-20261217-160307/`.
Post-link production lifetime mocks (`native-lifetime-dda8a462/`) and launcher
guards pass without gameplay. This candidate has not been tested on a GPU;
historical closed-run results below are not its acceptance proof. Preserve
alias/unknown/overflow guards. A fresh approved manual capture and independent
output comparison are still required; Step 1 and gamewide reflections remain incomplete.

### 2026-12-17: actual graphics-storage bounds tracked offline, not linked

The diagnostic now treats each resolved graphics storage descriptor as potentially
writable and retains its exact native buffer/offset/range alongside compute
allocations. It does not infer readonly semantics. Exact duplicates share history;
invalid/whole/overflowing ranges, input aliases, robustness rounding overlap,
wraps and incomplete history reject. Normal allocation/write-back is unchanged.
Lifetime and descriptor differential CPU checks, transfer tests and syntax checks
pass; this is not GPU evidence. Startup RAM was 6.74 GiB, below the normal 7 GiB
gate, so no full build was attempted. Candidate `28581e25...` remains unchanged,
37/40 current fingerprints match, and this correction is not linked. Evidence:
`graphics-storage-audit-20261217-155728/`. Step 1 is incomplete; rebuild safely,
then obtain fresh live approval. No gameplay or subagents in this offline session.

### 2026-12-17: closed live recording, untracked graphics storage still blocks proof

Approved run `native-vertex-story-20261217-154725/` on `28581e25...` closed
normally; no game/startup process remains. Frame 3642 saved 324 draws, including
27 selected FS draws, all VS `d1fa871e72b4c464`. Buffer robustness2 was enabled,
native recording reached the natural pass end, but later untracked graphics
storage invalidated the narrow lifetime proof and prevented receipt publication.
No independent native checker ran. Final log emitted zero Vulkan errors/sync
hazards/VUIDs and ten shader-output warnings; this does not prove output accuracy.
Hybrid applied on 2,910 frames; 19.48 aggregate presented FPS on this manual,
validation-on plain-sync route is not controlled performance proof. Final
`CAPTURE-RESULT.json`, saved scene and immutable observation log preserve evidence.
Next: offline untracked-storage provenance analysis without weakening the guard;
any further launch needs fresh approval. Step 1 remains incomplete.

### 2026-12-17: native byte-lifetime correction linked, live validation pending

The later-storage-binding counter rejected unrelated writers, not a proven input
overwrite. The source now checks exact native readonly slices against bounded
writable-allocation history, retaining old merged allocations and padded/rounded
ranges. Monotonic plain-sync upload allocation keeps fresh writers separate;
upload wrap still rejects. Baseline Vulkan robustness permits out-of-range writes
within the underlying buffer, so this path requires enabled **buffer robustness2**
with alignment <=256. It does not silently enable compact uniforms. Missing
capability, untracked graphics storage, separate-write mode, range overlap and
history overflow still reject. Query placement and full-fence ownership remain.
Production-code CPU/mocked lifetime/feature tests, descriptor differential tests
and syntax checks pass. The guarded rebuild compiled all 19 units and linked
candidate `28581e251e679ddb30d6bb6c65fb6a91c20fafe24e6ac25d6ea02db8b59a610d`;
all 40 source/header fingerprints, embedded header and candidate/BUILD match.
Normal pre-link RAM gate passed at 7,605,680 KiB (7.25 GiB), without a waiver.
Prior executable/BUILD and dirty work are preserved. Post-link lifetime, transfer,
submission and launcher checks pass. The subsequent live attempt above recorded
native commands but did not publish a receipt or validate outputs.
Evidence: `vertex-lifetime-build-20261217-045614/`; source-only audit:
`vertex-byte-lifetime-20261217-042612/`. Obtain separate live approval before
launching. Step 1 and gamewide reflections remain incomplete.

### 2026-12-17: native recording reached, receipt lifetime proof still blocked

Approved run `native-vertex-story-20261217-041653/` on `7362c16b...` closed normally.
Frame 4531 saved 582 draws, including 37 selected material draws. Native recording
ran at natural pass end without splitting the query; later GPU-writer generation
changed and the lifetime guard rejected receipt publication. No native receipt or
independent output comparison exists. Final log has zero emitted Vulkan errors,
sync hazards or VUIDs, and ten shader-output warnings; this does not prove captured
output correctness. No matching game/startup process remains. Preserve the final
`CAPTURE-RESULT.json`; investigate byte lifetime offline, keep the guard, and obtain
fresh approval before any further launch. Step 1 remains incomplete.

### 2026-12-17: uniform ABI correction linked, not live-validated

Candidate `7362c16b2c331cb15b12fa3130b5f181998a4b8a490f05502719182bd7b011a0`
now includes the correction. All 19 units compiled and all 40 fingerprints plus
the embedded header independently match. Staged linking succeeded with 6.37 GiB
free under the user's one-build waiver; the normal builder and gameplay RAM
guard remain unchanged. Actual-shader admission and synthetic checker reruns pass,
not GPU/live proof. Evidence/previous candidate/BUILD:
`uniform-abi-ram-waiver-20261217-040459/`. No gameplay, subagents, push or release.
Fresh live approval is required; Step 1 remains incomplete. Earlier unlinked and
RAM-blocked notes below are historical, and frame 8549 used the previous executable.

### 2026-12-17: native uniform ABI rejection traced offline

Latest guarded retry `uniform-abi-retry-20261217-034823/` compiled all 19 units
but stopped before linking: 9.01 GiB free at startup fell to 6.84 GiB at the
immediate Windows gate (7 GiB required), with no conflicting processes. Candidate
and BUILD match preserved backups; source/git snapshots were unchanged during
the build. The correction remains unlinked (37/40 fingerprints match).
Actual-shader admission and synthetic checker reruns pass, not GPU/live proof.
No automatic retry/gameplay; no subagents for now. The attempt below is historical.

The selected saved VS declares an unused `support_buffer` at set 0/binding 0,
plus guest banks 3–6. Requiring every reflected binding to be a guest uniform
block rejected that canonical renderer-owned declaration. The narrow correction
admits only this support ABI alongside the existing guest-bank contract, retains
exact mapped bytes and signed/source provenance, and keeps unknown/driver/shader
constant sources rejected. The checker hashes support separately; actual unsupported
support reads still fail in its scalar interpreter. Actual-shader production
reflection/admission, synthetic checker and capture-placement mocks pass. All 19
units compiled, but the pre-link RAM gate stopped at 6.80 GiB (7 GiB required).
The previous executable/BUILD remain unchanged; only 37/40 current fingerprints
match, so this ABI correction is not linked. No new gameplay/native GPU proof
exists. See `handoff.md` and `uniform-abi-20261217-033731/` for evidence.

### 2026-12-17: approved live capture rejected by uniform ABI admission

The fresh approved manual run `native-vertex-story-20261217-031456/` uses
candidate `0de305...`, plain sync, selected FS `9fd52ea5b73a5bcd`, low reflections
and Vulkan/sync validation. User-ready capture selected frame 8549 and retained
522 draws, but native prepare rejected `native vertex uniform ABI source unsupported`.
No native TF commands/receipt or independent comparison exists. Final validation
log contains zero emitted errors, sync hazards, VUID or invalid reflection-fence
serial messages; ten shader-output warnings remain. This cannot validate rejected
native commands. User confirmed normal close; no game/startup process remains.
Scene saved at `frame-8549-16737915223100/scene.json` under the run's capture tree:
522 draws, 30 selected FS draws (all VS `d1fa871e72b4c464`), world unverified.
Hybrid applied on 4,666 frames; this is not controlled performance/visual proof.
Preserve final `CAPTURE-RESULT.json` and immutable `capture-observation-game.log`.
No automatic shutdown/retry. Fresh approval is required for any additional launch.
The build-only records below predate this run; Step 1 remains incomplete.

### 2026-12-17: overlapping texture-write fix linked, live validation pending

`nvn_pipeline.cpp::apply_texel_writes()` now transitions before each valid queued
copy, not just once before the batch. This orders overlapping writes using the
same-layout `TRANSFER_DST` barrier. The production-body mocked regression covers
overlap, invalid-mip skips, last-write-wins bytes and layout restoration; it and
the focused submission tests pass. These checks do not use a Vulkan device.

After the earlier RAM-blocked attempt, the guarded retry compiled all 19 units
and linked with 7,394,060 KiB (7.05 GiB) free at the immediate Windows gate and no
conflicting processes. Candidate SHA256 is
`0de3056879010f00758f01d3cde4a5b979ff68f9e3254168803fbce74ea9b780`;
all 40 current source/header fingerprints, embedded header and BUILD match.
All 756 original objects retained size/mtime; git/source snapshots were unchanged
during the build. Both focused transfer/submission tests passed again. Evidence
and prior executable/BUILD: `v552/build/ray-query/guarded-retry-20261217-022104/`.
Historical blocked evidence remains in `checkpoint-audit-20261217-020038/`.

The descriptor/upload and serial review covers the admitted plain-sync path,
not generalized async pinning or arbitrary mixed-mode serial use. Concurrent
host-dirty arrivals in an open render pass remain unproved; the existing barrier
guard only logs. Obtain fresh approval for GPU/live validation of this new
candidate. No new gameplay was launched. Step 1 remains incomplete.
The following sections retain historical build and failed-run evidence.

### 2026-12-16: linked native vertex diagnostic, live validation pending

`reflection_native_vertex.cpp/.h` now connects the reusable native TF and GPU
geometry components to one explicitly selected requested-frame draw, after its
original execution. `-NativeVertexCapture -MaterialShader <16hex>` is default-off
and requires a newly built candidate. Actual descriptor sets/dynamic offsets and
native input slices are observed without rebuilding their resources. Only plain
synchronous, single-instance indexed triangle-list draws with independently
decodable readonly inputs are admitted. Unsupported integer patches, GPU-written
input, upload overwrite, query scopes and unproved camera semantics fail closed.
World output additionally requires the strict semantic MVP/camera ABI contract.

Capture-owned GPU allocations are bounded to 64 MiB total; retained CPU provenance
blobs to 18 MiB, separate from material-image budgets. Owners are installed before
commands, cached graphics state is invalidated, and outputs are published only
after complete submission retirement. Partial submission drains queued work,
abandons unqueued commands and fail-stops before presentation/publication.

Focused CPU capture, mocked submission, exact descriptor rebind, synthetic scalar/
world checker and launcher-guard tests pass. These are not live GPU proof. The
latest guarded rebuild compiled all 17 translation units and linked with 7.05 GiB
free at the immediate Windows pre-link gate (7 GiB required), without conflicting
processes. Rebuilding `nvn_draw_state.o` resolved a stale-object query-accessor
link failure; staged linking now preserves the current candidate on link errors.
Candidate SHA256 is `728bdacacca9d4db2bdbda19951c20ef90633d54d542cefe5af1d1c404280a6c`;
all 38 recorded source/header fingerprints match. Prior executable/BUILD and
earlier failed-attempt logs are preserved. Latest backup/log/verification is in
`v552/build/ray-query/step1-rebuild-20261216-143311/`.
The later user-approved manual story-mode run `native-vertex-story-20261216-143952`
closed normally, saving frame 4113 with 600 draws. All 35 selected-material draws
were blocked by active samples-query admission; no native GPU receipt or live
comparison exists. Active validation reported transfer write-after-write hazards
and a missing mirror-clamp sampler feature before capture. The reflection adapter
disabled itself on an invalid fence serial: zero applied frames. Logs and receipts
are preserved; this is a failed/blocked live attempt, not acceptance. No retry,
push or release is authorized.
Step 1 acceptance and all live material/offscreen/gamewide work remain
unfinished. See the root `handoff.md` for commands, evidence and remaining gaps.

**2026-12-16 offline blocker fixes and guarded rebuild.** `reflection_scene_capture.cpp`
now defers a prepared native draw only when the original render pass
(`pass_open_any()`) or samples query (`counter_occlusion_pass_active(cb)`) is
actually open. An open query without an open pass is rejected before allocation
or commands; a persistent samples scope with no open pass records immediately
without splitting the pass. Natural pass end verifies the prepared
`Impl.cb` against the boundary `cb` before any command, rejects a still-open
pass/query or mismatched command buffer, clears deferred state once, and
invalidates cached graphics state with `pass_mark_written(0)`. The owner remains
pending until the full submission fence, including failed recording.

`nvn_image.cpp::transition()` emits the full `ALL_COMMANDS` barrier
(`MEMORY_WRITE` to `MEMORY_READ|MEMORY_WRITE`, remaining mip/array range) when a
`TRANSFER_DST` image keeps the same layout, ordering a prior upload before a
copy/blit overwrite; unchanged GENERAL and other same layouts remain no-ops and
the loud mid-pass guard is unchanged. The `destination_unchanged` special case
is removed from `nvn_copy.cpp`, while same-image GENERAL pre/post barriers stay.
For mirror-clamp, `nvn_vk.cpp/.h` append only the advertised
`VK_KHR_sampler_mirror_clamp_to_edge` extension (no `VkPhysicalDeviceVulkan12Features`
chain change) and expose `vk_mirror_clamp_to_edge()` after device creation;
`sampler_for()` logs and fail-stops via `gpu_hung` before `vkCreateSampler` if
NVN wrap 2/3/4 is requested without that capability, never substituting
`CLAMP_TO_EDGE`. Descriptor/Vulkan review found no real lifetime or compatibility
defect requiring a `vkCmdBindDescriptorSets` reorder: descriptor sets are
immutable after creation, layout maps are static, per-submit pools reset only
after retirement, captured draw sets reset each submit/graphics bind, and native
record rebinds the captured sets/offsets on the prepared command buffer. Legacy
serial tests additionally cover monotonic reservation, abandonment and fence
failure.

Offline checks passed: `test-reflection-capture.py` (including immediate,
CB-mismatch and open-query-without-pass modes), `test-reflection-transfer-safety.py`
(production barrier/sampler bodies with mocks), `test-reflection-submit-safety.py`,
`test-reflection-native-launcher.py`, and cross-compiler `-fsyntax-only` checks
for the changed translation units. The staged serial build compiled 19 translation
units (builder `replaced` includes `nvn_copy` and `nvn_sampler`) and linked
with **7,840,672 KiB (7.48 GiB)** free at the immediate pre-link Windows gate and
no matching game/compiler/linker processes. Candidate SHA256 is
`40d71facb2e0c77224ed67d5bd7fff121572c94382bd7f97c5a95d8de683a4f2`; the BUILD
manifest's 19 source, 18 reflection-header and 3 ABI-header fingerprints (40
recorded source/header entries) were independently rechecked, and all 756
original objects retained their sizes and mtimes. The prior `728bdac...` executable,
its BUILD and pre-build git status/diff are preserved with `build.log` and
`verification.json` in `v552/build/ray-query/offline-blockers-20261216-233017/`.
These are mocked/CPU offline checks only: mocks do not establish real Vulkan
safety, clean validation or live capture. No gameplay was launched; the prior
approval remains consumed and a fresh approved run is still required.

The latest tested hybrid run closed normally after 7,179 applied frames. Its
7,170 consecutive reflection-stage present intervals averaged 52.66 presented
FPS (18.990 ms mean, p95 23.50–23.75 ms). This is a mixed route with camera/pause
variation, not a controlled comparison or simulation-FPS result. Sampled private
commit peaked at 5.958 GiB; minimum sampled available system memory was 4.664 GiB.
The current cache thrashed on that route: 660,138 evictions, with 7,151 AS builds
and 28 reuses. Stage changes and a general scene lifetime/index are still needed.

The diagnostic replaces the vertex-program hash whitelist with a semantic
SPIR-V dependency proof. It proves the complete gl_Position expression matches
the validated model/view/projection contract, while permitting extra vertex
outputs that do not change position. It rejects control-dependent transforms,
calls, dynamic pointers and unsupported position expressions. Uniform binding
meanings are checked against renderer reflection before admission. Proofs are
memoized under existing immutable program identity, bounded to 1,024 programs.

In three private captures, the proof recognized 18/37, 20/38 and 23/55 vertex
programs respectively, covering 408, 343 and 283 recorded draws. These are
contract matches, not counts of fully supported game objects or materials.
Malformed/control/dataflow mutation tests passed. Fragment coverage analysis
rejects kill/terminate/demote, sample-mask/depth replacement and hidden calls;
runtime admission also rejects native alpha test, blending, stencil and alpha
coverage. Cutout materials require a proper visibility evaluator and are not
silently converted to opaque triangles. GPU-written/skinned input and unsupported
vertex layouts remain excluded from the live static geometry path. The new
resource-based HDR transition below replaces its former shader-hash gate.

## Material data collection

Earlier captures contain shader words, constants, geometry bytes and texture
identities, but not the actual texture data needed for shading unseen hits.
The new one-frame diagnostic can additionally retain first-observed, read-only
CPU texture snapshots: at most 128 identities, 2 MiB each, with a separate
16 MiB texture budget. Exact byte comparison deduplicates payloads. This budget
does not consume the existing 16 MiB shader/geometry budget.

Snapshots include format, dimensions, levels, target, layout flags, stride,
block height and channel swizzles, together with descriptor binding identity
and sampler filtering/wrap/LOD/comparison/border settings. The raw stored bytes
can be decoded using the renderer's existing texture-layout/format path. They
are diagnostic source candidates, not verified GPU replay inputs: subsequent
CPU writes and GPU/source coherence are not proved. GPU-rendered, dirty,
texel-write-only, oversized, inaccessible and GPU-written ranges are excluded.
No texture readback, image restoration or recurring recording is added.

Capture tests verify exact bytes, duplicate identity/content handling,
unmapped/GPU-written rejection and simultaneous 16 MiB geometry plus 16 MiB
texture pressure. Private texture/game inputs remain in the ignored build tree.

## Material capture and replay results

The material-input run closed normally and saved 657 draw records, the full
16 MiB shader/geometry budget and 16,766,464 bytes of deduplicated CPU texture
payloads. All 78 retained textures' base levels decoded through the production
tiling/BC routines. This checks layout bounds and produces recognizable source
maps; CPU/GPU coherence and full material correctness remain unverified.

The offline cache reader recovered 127 missing shader modules without mapping
or reading the whole 2 GiB pack. Its index and requested payload checksums are
verified with bounded allocations. All 100 captured/cache module pairs matched
exactly; none differed. All 226 distinct input module files passed spirv-val.
Recovered modules that were absent from the live capture cannot independently
prove their live variant identity. Original captures and the installed cache
are unchanged; recovered inputs have a private sidecar index.

A strict scalar vertex interpreter now evaluates defined material varyings
alongside position. It supports the observed float, half, normalized RG8/RG16,
RGBA8 and packed 10/10/10/2 attribute formats. It rejects control flow, unsupported
operations, missing uniforms, missing/truncated vertex input and instancing.
Undefined output channels stay explicitly undefined. No guessed coordinates or
normals are supplied. In this capture, 327 draws / 981 sampled vertices replayed;
all sampled clip positions matched the independent model/view/projection path.
Twenty-three draws had truncated vertex payloads, four had unsupported zero
attribute formats and fourteen lacked read-only inputs.

An independent offline GPU harness rewraps the captured straight-line vertex
math as a compute entry point, preserving its original arithmetic and uniform
accesses. For 16 varying-producing vertex programs, all 1,191 defined output
components checked matched the CPU reference (maximum normalized error
5.960464477539063e-8), with zero Vulkan validation errors. Vertex fetch in this
fixture is CPU decoded: this does not prove native vertex-fetch equivalence,
GPU/source coherence, varying semantics or final fragment shading.

The conservative material audit found 280 declared texture-binding observations
whose physical images had earlier color-target producers in the captured frame.
These need snapshots at the consuming draw; CPU texture bytes cannot reproduce
them. It also found missing CPU textures/constants/uniforms and materials using
fragment coordinates and implicit texture LOD. Counts describe observations,
not distinct textures or proven reachable dependencies. Faithful secondary-hit
shading still needs those resources, view-dependent inputs and texture gradients.

Reproduction tools, operating only on private captures:

- `tools/reflection-shader-inputs.py <capture> <prepared-v1.pack>`
- `tools/decode-reflection-textures.py <capture>`
- `tools/reflection-vertex-inputs.py <capture>`
- `tools/analyze-reflection-materials.py <capture>`
- `tools/tests/windows/test-reflection-input-readers.py`
- `tools/tests/windows/test-reflection-vertex-inputs.py <capture>`

The input-reader fixtures cover pack corruption/truncation, shader control-flow
rejection, scalar arithmetic, normalized formats, missing uniforms and attribute
bounds. GPU replay requires the explicit Khronos validation layer and runs only
while gameplay is closed. No game shader words or textures are checked in.

## Remaining renderer work

### Actual bound material images and offline replay

An additional, default-off diagnostic is selected with
`NX_RT_MATERIAL_CAPTURE_SHADER=<fragment hash>`. This is a capture selector,
not a material-support whitelist. Only its first matching draw in the requested
frame is considered. It observes the images actually written to the draw's
sampled descriptors, rather than resolving guest texture handles a second time.
Dummy bindings remain explicitly marked; the diagnostic does not invent image
data for them. Feedback against the current color/depth targets, storage/other
descriptor types, inaccessible uniforms and unsupported image layouts/formats
reject the snapshot.

The selected draw's copied uniform descriptors are saved before descriptor
compaction, including support data and shader constants. Prepared buffer reuse
is bypassed only for the selected diagnostic draw so observations cannot borrow
stale metadata. Copies require the current mapped upload buffer and remain
bounded to 1 MiB of CPU data. Normal Play keeps this diagnostic disabled.

Native image readback accepts at most 32 distinct physical images and 64 MiB
combined buffer allocations, including allocation padding. Planning/allocation
finishes before any copy is recorded. Supported color formats include packed
lighting formats and BC blocks; D32 depth is supported separately. Two-dimensional
images may include all mips and array/cube layers (up to 128 layers); multisampling,
3D storage and images without transfer-source usage are rejected. The original
image layouts are restored in the same command buffer, and transfer-to-host
visibility is explicit. The existing full submission fence gates file writes
and allocation release; no extra queue submission or gameplay timer is added.

The GPU fixture passed 76 checks and 97,548 exact image-data bytes across five
formats, three mip levels, arrays, BC5 and D32. It verified saved bytes and a
second source readback after the diagnostic, with zero Vulkan validation errors.
The 84-layer, six-mip light-probe atlas plan is 29,352,960 bytes. Invalid-input tests check
atomic rejection and allocation bounds. Descriptor observation tests preserve
the original binding digest with prepared reuse both enabled and disabled.

The approved `material-gpu-inputs-v5` run closed normally. Its selected draw
captured 12 non-dummy physical images, including the complete light-probe atlas,
using 45,558,240 bytes of explicit readback allocations. Eleven uniform
observations produced ten unique descriptors and 22,912 bytes. File sizes and
CPU-available uniform payloads match, including explicit constant-buffer padding.
The scene contains 643 draws. Gameplay Vulkan validation was disabled; zero-error
validation results below come from separate offline GPU fixtures.

The material replay restores native formats, mips, array layers, uniforms and
samplers. One dummy shadow input is marked explicitly. Six v5 views originally
required reconstructed component mappings. The approved `material-native-views-v6`
run has now closed normally and saved 651 scene draws, the same 12 physical image
inputs and all 12 actual bound view formats, components and subresource ranges.
No view mapping is inferred in its material replay. Identity components on three
native views are equivalent to the explicit RGBA reconstruction; the other three
previously uncertain views preserve their actual custom mappings.

The selected triangle is behind the captured camera. A diagnostic projection
therefore places it on a surface chart while preserving its material varyings
and original reciprocal clip W. This is not a screenshot or a reproduction of
the full depth/blend/composition pass. With explicit sample inputs, the native
C++ fragment-to-compute converter reproduced authored material shading. An
independent Python adapter checks its interface; 66 captured fragment programs
produced 91 accepted mode variants, all passing SPIR-V validation. Unsupported
fragment behavior, input shapes and implicit sampling operands are rejected.

The fixed-LOD diagnostic compared 84 samples exactly. Supported 2-by-2 compute
derivative quads preserve implicit texture filtering; 336 raster-coordinate
samples differed from the chart by at most 4.656612873e-10. A separate hardware
ray test hit the actual captured triangle at all 336 sample footprints. Feeding
those barycentrics into the native converter differed from the raster chart by
at most 6.819143891e-6. Repeated output was byte-identical, all 294,912 shaded chart
pixels were finite, and the offline GPU fixtures reported zero validation errors.
Those initial ray results are transferred through CPU test files. A newer
GPU-only handoff is described below; it is not connected to the live renderer.
The chart footprints are diagnostic, not verified reflection-view pixel
differentials.

Image interventions also identify a primary-camera screen-occlusion dependency.
For this material, white is a neutral fallback for that input and removes its
projected primary-screen occlusion. This omits that occlusion rather than
reconstructing correct reflection-view lighting. Captured light/shadow/probe
coverage beyond the primary camera still needs verification.

### Reflected camera diagnostic

The verified camera ABI stores view rows 0..2 and inverse-view rows 11..13.
The planar helper mirrors both consistently, changing no other fields. It passed
617,472 checks over yaw, pitch and roll, mirror involution, in-place operation,
unchanged fields and invalid-data rejection. The offline adapter also checks
shader binding/row contracts and rejects unknown or dynamic camera accesses.
This admission is specific to a documented diagnostic ABI, not all game shaders.

For the captured material, reflected-camera vertex replay preserved locations
0..3 and world position, while its view direction matched the mirrored eye.
The retained world-lighting projection was unchanged. The controlled test plane
was Y=250; it is not asserted to be an actual receiver in the captured level.
All 336 rays from the captured eye via that plane hit the triangle. Maximum
barycentric error was 8.712910736e-7, distance error 2.327405471e-5 world units,
and the independently checked reflection-law error was 4.884981308e-15.

With the mirrored camera, compute shading at exact raster coordinates differed
by at most 9.313225746e-10, both with the captured screen input and with its neutral
fallback. Rounded hardware-hit barycentrics propagate through filtered materials:
their maximum linear errors were 2.197455615e-5 and 3.470946103e-5 respectively,
or at most 0.084 of one sRGB8 code step after clamping to display range. These are
reported separately from the strict exact-coordinate converter comparison.
The initial 1e-5 combined threshold failed; the test now requires the strict
exact-coordinate reference plus independently bounded hardware-coordinate error
(less than 1e-4 linear and half an sRGB8 step). Seven offline GPU runs passed with
zero validation errors. This is not a live visual or performance result.

Reproduction uses `replay-reflection-material.py --triangle-probe
--derivative-quads --native-adapter <converter> --planar-height <Y>` and
`trace-reflection-material.py --quad-footprints --samples-dir <preparation>
--reflection-plane <Y>`, followed by replay with `--ray-hits <report>`.
Private capture inputs and generated game shader words are not checked in.

### GPU hit-to-material handoff

`reflection_material_inputs.comp` and `ReflectionMaterialInputs` interpolate
admitted per-vertex material outputs directly from the hardware hit buffer.
The adapter borrows whole buffers, validates counts/ranges/non-aliasing before
recording, and adds compute-write to compute-read visibility. It never submits,
waits, allocates buffer/image memory or retains guest pointers. Callers must
retire every use before descriptor reuse or destruction. Counts are bounded to
65,536 samples/triangles, 32 vec4 input slots and 64 MiB per borrowed range.
This is one admitted material's input assembly, not scene extraction or binning.

The native fragment converter has an optional validity input at set 3, binding 2
(masked sample ABI 2; the existing unmasked ABI remains 1). It examines all four
mask entries before a derivative-quad branch, so a partial mask rejects the
whole quad without evaluating its material shader. Misses, out-of-range or
nonfinite hits, mixed-primitive quads and invalid clip W are cleared and marked
invalid by assembly. Mixed-primitive quads are conservatively unsupported;
reflection-view helper lanes and cross-triangle continuity remain unresolved.
The v6 audit validated 182 normal/masked conversion variants from 66 fragment
programs, plus four project-owned SPIR-V 1.4+ variants. Forty malformed or
side-effect mutations were rejected. This establishes conversion admission and
SPIR-V validity, not 66 fully supported game materials.

The v6 offline fixture builds a one-triangle acceleration structure and records
ray tracing, material-input interpolation and authored material shading in one
GPU submission. Precomputed CPU sample values are overwritten with NaNs before
dispatch; only diagnostic FragCoord XYZ remains supplied. The GPU reconstructs
all material samples and reciprocal clip W. No hit readback or CPU interpolation
occurs between those GPU stages. That `S2MAT004` fixture used the verified CPU
vertex reference. The native GPU vertex extension below removes that CPU step;
neither fixture is connected to live material rendering yet.

All 336 samples passed, including byte-identical repeated hits, inputs and colors.
Difference-form FMA interpolation reduces cancellation near the camera plane.
Against an independent double-precision evaluation of the captured float inputs,
the maximum scalar error was 0.0001144, including large world coordinates; the
maximum forward error normalized by weighted source magnitude was 1.034e-7.
Near-cancelling projected coordinates require that condition-aware bound rather
than division by their small final value. The unconditioned normalized error is
also recorded (2.700e-6), and material color error is checked independently.
Eleven additional GPU rejection cases checked 3,696 sample statuses and masked
colors, preserving unrelated samples; ten CPU API admission cases were rejected
before recording. Five intervention runs and two exact-coordinate references
passed with Khronos synchronization validation enabled and zero validation
errors. Material errors match the separate CPU-handoff v6 replay: at most
1.291278750e-5 linear / 0.03014 of an sRGB8 step with the captured screen input,
and 6.942078471e-6 / 0.01269 with its neutral fallback. Exact-coordinate reference
error remains 9.313225746e-10.

The isolated material fixture uses about 122.76 MB of explicit allocations plus
5,250,560 bytes for its ray backend; these include uploads and raster reference
readback and are not live renderer memory or timing measurements. Compute
derivative quads require the probed NV extension/feature in this fixture; they
are not guaranteed by Vulkan 1.3. No unsupported-feature fallback is represented
as equivalent filtered shading. Reproduce this stage with `--gpu-ray-chain` in
addition to the planar native-adapter replay arguments.
The private masked fixture format is `S2MAT004`; regenerate the retired unmasked
`S2MAT003` prototype fixtures rather than loading them as the new format.

### Native GPU vertex fetch and evaluation

The bounded vertex adapter converts 36/36 programs from the v6 capture to compute
and to native vertex execution with transform feedback. All emitted variants
pass SPIR-V validation. Seven project-owned cases and ten mutated/side-effect
cases check its admission rules. Conversion is not proof of full geometry,
skinning, instancing or gamewide coverage. Unknown builtins, control flow and
side effects remain unsupported.

The `S2MAT005` fixture evaluates the original vertex shader on the GPU with
explicit decoded inputs. The `S2MAT006` fixture additionally uses the captured
native vertex streams, attribute formats and indices in a raster-discard pass.
Original vertex outputs feed the ray-hit/material-input/shading chain in the
same submission. There is no intermediate CPU readback, and poisoned CPU output
buffers must be overwritten. For the selected three-vertex material probe,
every output scalar matches the independent reference exactly. Repeated vertex
outputs, hits, interpolated inputs and colors are byte-identical; all 336
material samples and existing rejection cases pass with zero Vulkan and
synchronization validation errors. The acceleration structure still starts from
the CPU reference triangle; GPU geometry assembly is not implied by this test.

Reproduce with `--gpu-ray-chain --native-feedback` in addition to the planar
native-adapter probe arguments. `--gpu-vertices` selects the compute variant.
Native transform feedback requires the separately probed extension, feature and
stride limits; it is not guaranteed by Vulkan 1.3. The local capability probe
finds support on both installed GPUs, while this material execution is verified
only on the RTX 3060 Laptop GPU.

The `S2MAT007` extension adds GPU world-geometry assembly before the AS build.
With the separately verified symmetric perspective camera, a bounded compute
pass unprojects native Position outputs directly into the backend's packed
float3 vertex allocation. AS input starts as a degenerate CPU triangle, so the
hardware hit/material checks require GPU-generated geometry. The selected
triangle's maximum world-position difference is 0.000122071 game units; the
resulting barycentric difference from the previous reference run is 1.230e-6.
All 336 material comparisons remain within the recorded error budget, with
byte-identical repeated geometry/hits/colors and zero synchronization errors.
Twelve API bounds/camera/alias cases are rejected before recording. Three GPU
NaN/infinity/overflow cases produce finite degenerate vertices and status zero,
preserving other vertices; a fenced AS rebuild and retrace also pass. Use
`--gpu-geometry` to reproduce. This is still one diagnostic triangle and one
material with a planar camera contract, not a live full-scene implementation.

Native vertex execution now uses the reusable `ReflectionVertexCapture` runtime
component rather than a fixture-only pipeline. It owns the discard pass/pipeline,
checks enabled features and device/output bounds, consumes borrowed original
descriptor/vertex/index bindings, and records feedback-to-compute visibility.
The fixture uses `ReflectionNativeDeviceConfig`, the same optional feature-chain
builder as the live device. Nineteen policy cases check default-off behavior,
missing extensions/features, repeated probes and enabling only feedback/quad
bits. In the game, `NX_RT_NATIVE_MATERIALS=1` requests these prerequisites in
addition to ray queries; it does not yet connect live material shading.

### Scene boundary and fenced native ownership

The live candidate records admitted HDR scene producers by native color/depth
image identity. It applies the hybrid reflection layer when a full-size,
unblended display conversion samples that HDR image. It rejects depth/stencil,
partial viewports/scissors, incompatible dimensions/subresources, ambiguous
sources and exhausted candidate capacity. No postprocessing shader hash is used.
Pipeline/layer replacement for a new format or size requires the previous fence
to have completed.

Four recorded frame graphs select conversion draws 604, 610, 556 and 424, after
their final depth draws 569, 575, 521 and 404. Early bloom reads are excluded.
Those older captures omitted blend/stencil/scissor/alpha/color-mask/native-depth observations,
so this is graph-topology evidence only. New captures record those states. GPU
fixtures check 6,912 pixels across B10G11R11 float, RGBA16 float and RGBA32 float,
including values above one, rejected depth and alpha preservation. Zero Vulkan
validation errors are reported.

Native image leases now cover the live composition's source and depth through
the actual submission fence. The lease is bounded to 64 MiB and 128 native
owners, deduplicates aliases with matching shared ownership, rejects inconsistent
identity/control blocks, and releases completed frames without waiting. Tests
cover 7,163 ownership/fence/budget checks including 1,000 stage changes. These
pins count existing image allocations, separately from the ray backend's own
64 MiB allocation limit. This establishes composition-resource ownership; live
material view/sampler/uniform snapshots still need integration.

### Live integration still required

Completion requires a scene index that survives camera culling and handles
object removal, stage retirement, instancing and deformed geometry. A cache
must not preserve stale objects or grow across stages. Animated vertices need
the actual GPU deformation output or a separately verified equivalent.

Reflection shading must evaluate verified material inputs at ray hits: texture
coordinates, samplers, albedo, ink masks, normals, alpha coverage, roughness and
lighting. Offscreen hits need that material path or a documented scene-lighting
fallback. Screen-color visibility rejection cannot be the only color source.

The insertion point must be identified from renderer resources and pass
semantics across modes, preserving HUD, transparencies and original game
effects. One stage's shader transition is not proof of a gamewide boundary.
Material/geometry coverage must be reported explicitly, with unsupported cases
visible in diagnostics rather than described as complete.

Visual verification must include fixed world objects while rotating/moving the
camera, objects leaving the screen, newly revealed regions, multiple story and
Octo stages, transparent/cutout surfaces, ink changes and animated actors. Timing
and memory validation must compare equivalent routes with reflections Off/On,
track frame-time tails and demonstrate bounded stage-transition resource use.
Passing synthetic GPU tests alone does not establish these gameplay results.

This work is local and unreleased. Material-input capture, offline vertex replay,
controlled material compute evaluation and a reflected-camera diagnostic have
passed their scoped tests. Complete offscreen shading and gamewide live
integration remain unfinished; the existing visible effect is still hybrid.
