# Offline stutter audit — 2026-12-18

## Empty resource-frame CSV — configuration cause confirmed offline

`nvn_vk.cpp::sample_present()` gates both resource-frame recording and present
history behind a nonempty `NX_FRAME_CSV`; submit-cost aggregation has the same
gate. The closed resource run enabled `NX_RESOURCE_STALL_PROFILE` and its CSV
prefix but did not set `NX_FRAME_CSV`. Thus its empty frame CSV was a configuration
coverage gap, not evidence that no slow intervals occurred.

`v552/build/ai-hooks/frame-profile-gate-audit/check.py` compiles the actual current
present functions with the actual resource ledger and mocked external services.
Passed: unset/empty path produces zero frame records; enabled path captures a
185 ms interval/submit and aggregates two sub-1 ms uploads; histories stay bounded
and sampling performs no file I/O. Source hash matches the tested binary's
`nvn_vk.cpp`. No runtime files changed, no build or gameplay started, and concurrent
mods work was preserved. A separately approved next live capture must set all of
`NX_FRAME_CSV`, `NX_RESOURCE_PROFILE_CSV`, and `NX_RESOURCE_STALL_PROFILE=1` to
private paths. Live frame coverage and stutter removal remain unproven.

## Resource and sampled CPU profiling — closed 2026-12-21

`playtest-resource-profiling-20261221-021525` closed normally; no game/driver
processes remain. Existing tested candidate `f039a400...` was used without a
build. Concurrent mods changes, including three `graphics_cache_root()` call
sites, stayed unchanged and uncompiled; SOURCE-COORDINATION.json records the
source/binary distinction. AI, reflections, Octo testing and input automation off.

User-bounded loading interval: 300 module builds / 50.1 ms, 301 pipeline creations
/ 120.4 ms, no evictions. Largest selected submit 185.4 ms, replay 181.8 ms,
module 24.8 ms, pipeline 54.7 ms, fence 2.8 ms. These are thresholded submit logs,
not complete presented-frame timing or controlled performance comparisons.

Resource output contains **24 slow operations and zero frame rows**. The empty
frame CSV means missing aggregate frame coverage, not zero stalls. Retained
uploads in the narrower frame range 1837–3056 took 4.620 ms and 1.024 ms; a
4.790 ms upload at frame 3067 is outside that range but within the marker logs.
The whole-run largest upload was 21.889 ms at frame 794, outside loading.
Nested staging allocation and staging totals overlap; do not sum them. Missing
slow-operation records do not exclude accumulated sub-1 ms work.

Period-8 CPU profiling found 33 report windows between markers. Highest averaged
39.519 ms/sample, including pipeline work 19.766 ms; another 31.378 ms/sample
window included upload reuse/copy 4.568 ms and traversal 4.426 ms. These are
aggregate host-elapsed samples, including waits, not attribution of the specific
185 ms hitch. The printed presented counter is a window count, not a global frame.
No texture decode bottleneck or safe texture-quality reduction follows from this.

Final log SHA256 `06348c202b1dd0c9be7cdf533a27d434fea53bd45d12e82a2b37f16196bab6c3`;
RESULT.json, immutable markers and resource-profile CSVs preserve evidence.
Stutter is not fixed. Coordinate runtime/cache ownership with the mods work
before editing/building; any new live test requires fresh approval.

## Learned-module performance run — closed; no noticeable improvement reported

`playtest-module-performance-20261221-015909` closed normally after user
`same same, done`; no game/driver processes remain. Same candidate `f039a400...`,
all 58 source fingerprints and immutable markers verified unchanged. Exact-byte
verification was off. User reports no noticeable loading improvement; visuals
were not explicitly confirmed. Cache reuse is not a stutter-free result.

Whole process: **748 learned hits, 0 prepared hits, 56 runtime/capacity fallbacks**,
815 retained variants; 804 module builds, words 169.685 ms / native 33.305 ms.
Learned pack unchanged: 67,134,578 bytes, SHA256 `94be52522d16df5294490a87f34f46c0545056b72ba4509d7e8c84550b46d106`.
User-bounded arrival interval: 302 module builds / 65.1 ms, 306 pipeline creations
/ 131.5 ms, no evictions; largest selected submit 187.8 ms (replay 183.2 ms,
module 31.4 ms, pipeline 56.0 ms, fence 3.8 ms). Remaining replay work is not
fully attributed. Prior verification-on interval had 302 modules / 231.8 ms,
but differing timing/coverage means this is not a controlled A/B or FPS result.
Final log SHA256: `93b643c2e052268c3644ccae5039559dd5ab78ebf0c43001f295a6f9fc000817`.
No new run approved or automatically launched.

## Learned-module live verification — closed 2026-12-21

`playtest-module-learning-20261221-015408` closed normally; no game/driver
processes remain. Candidate `f039a400...`, all 58 source fingerprints and both
immutable transition snapshots verified unchanged. Exact-byte verification was
enabled: **744 learned hits, 0 prepared hits, 54 runtime fallbacks, no exact-byte
mismatch messages**. The 815 retained variants reached the byte budget, producing
54 capacity fallbacks; fallback transformations remain available.

Observed process loaded an existing learned pack (67,134,578 bytes, SHA256
`94be52522d16df5294490a87f34f46c0545056b72ba4509d7e8c84550b46d106`).
Initial and marker game PIDs differed; restart cause was not independently
established. No new learned-save message in this process: do not call this a
fresh empty-cache population/save proof.

Whole-process module timing: 798 builds, words 578.625 ms / native 32.992 ms.
Verification intentionally recomputes transformed words, so these timings do
not measure cache speedup. User-bounded arrival: 302 module builds / 231.8 ms,
294 pipeline creations / 123.6 ms; largest selected submit 279.2 ms, no evictions.
Thresholded logs, report-delay boundaries and no controlled A/B remain limits.
Final log SHA256: `52d0a89993ff32242ef772ab0bbd151aa8ff3519c3f1a49ec6b37bc8a13f1853`.
Next separately approved performance run should disable exact-byte verification
while retaining this learned pack. No automatic relaunch or stutter-free claim.

## Learned module cache — linked, live verification pending, 2026-12-21

Normal gameplay previously never recorded transformed-word misses: only the
preparation writer populated the prepared pack. New default-off
`NX_MODULE_VARIANTS_LEARN=1` with `NX_MODULE_VARIANTS=1` learns exact runtime
variants in a separate `module-variants-learned-v1.pack`, bounded to 64 MiB
payload / 1,024 entries, no eviction. Prepared data is not overwritten.
Full compatibility/input/stage keys and patched flags remain checked; invalid
packs are preserved and disabled. Misses still run original transformations.
Normal close saves atomically; replay mode remains read-only. Native shader
module creation still occurs. Historical zero-hit cause is not fully established.

Production cache test `module-learning-test-8082cf3d` passed fresh-process and
in-process hits, exact-key misses, corruption preservation, capacity, failed
replacement/retry, preparation independence and disabled/replay modes.
Submission safety regression passed. These are CPU tests, not GPU evidence.

Build: `v552/build/ai-hooks/module-learning-20261221-014122/`, 30 translation
units, all 58 source/header and shared/private generated hashes verified.
Candidate SHA256: `f039a4006a5772323e89c89d1c5f3c9f3defa17c6d744f91b95217dc5c9dd66f`.
Prelink 7,719,156 KiB free / no conflicting processes; build-only RAM waiver
retained. Prior candidate and reflection binary unchanged. No game launched.
Next fresh approved population/reuse tests should use exact-byte verification
before measuring performance separately. No live correctness or speedup claim.

## Module timing — closed profiling run, 2026-12-21

`playtest-module-profiling-20261221-013051` closed normally after user `done`;
no game/driver processes remain. Same candidate `63c8edcb...`, all 57 source
fingerprints and immutable start/arrival snapshots independently verified.
`NX_MODULE_TIMING=1` was enabled; validation, AI/reflections/Octo testing,
resident warmup and input automation stayed off.

Whole-process timing: **787 module builds / 60.59 MiB, word preparation
407.908 ms (key 1.555, pack 0.486), native module creation 30.305 ms**.
Approximately 93% of these two measured portions is CPU word preparation;
this is not an attribution of 93% of total loading/replay time. It includes
lookup and transformation work, not solely the optimized pointer scan.
The mapped 1,810-entry prepared pack produced **0 hits / 787 fallbacks**.
Exact-key incompatibility or coverage needs investigation; mapping a valid
pack does not establish that it contains current runtime variants.

User-bounded arrival interval contained 732 thresholded submit records,
291 module builds / 209.1 ms and 290 pipeline creations / 147.1 ms, no evictions;
largest selected submit 271.4 ms. The CPU/native summary is whole-process,
not isolated to this interval. No controlled A/B, FPS or stutter-free claim.
Final log SHA256: `c846e2d4a14a5534c7e1dec0f3efee4a72e4c59aa0f39d535be21daf68b14468`.
Next offline target is exact, bounded transformed-word reuse/preparation,
preserving compatibility checks and fallback behavior. No automatic relaunch.

## Shader-transform playtest — closed 2026-12-21; no noticeable change reported

`playtest-shader-transform-20261221-012620` used candidate `63c8edcb...`, all
57 source fingerprints matching, original isolated save and 1,284 copied warmed
cache files. AI/reflections/Octo testing, validation, resident warmup and input
automation were off. User `start` / `in` snapshots contain 318 thresholded submit
records, 288 pipeline creations / 110.3 ms and 292 module builds / 214.7 ms,
zero evictions. Largest selected submit: 249.1 ms, including 245.1 ms replay,
100.7 ms module builds, 48.9 ms pipeline creation and 3.1 ms fence wait.

User feedback: **`same same, done`**. No noticeable loading improvement reported;
visual correctness was not explicitly confirmed. Normal close/no game processes
independently verified, immutable markers and candidate unchanged. All five
caches saved; seven known unsupported geometry-shader rejections remain separate.
Final log SHA256: `e7eb9437c6777790c079eab79cb203a4de004f343968f8e87f2318c2b5892f83`.
This is not a controlled A/B or complete presented-frame trace. The offline
transform speedup did not establish a perceptible live benefit. Separate live
CPU transformation and native shader-module creation before further optimization;
another playtest requires fresh approval. No automatic relaunch.

## Shader transformation CPU work — offline follow-up, 2026-12-21

In the closed reuse run, frame 2770 spent 98.4 ms in 128 module builds,
separately from 132.2 ms of pipeline creation inside a 320.8 ms replay.
Module builds include CPU SPIR-V transforms and native shader creation; the
existing logs do not isolate their live costs. A CPU-only profile of 112 actual
modules with synthetic interface masks identified unwritten-input rewriting
as a worthwhile target, without attributing all module time to that pass.

The production `default_unwritten_inputs` safety loop checked every patched
pointer on every arithmetic instruction, although its `other_pointer_use`
helper returns false for all such instructions. It now scans pointers only for
the six opcode classes that helper can reject. Pointer escape rejection,
malformed-input handling, initializer/type ordering and output words are unchanged.
No shader semantics, draw, resource binding or GPU synchronization was removed.

The runnable `v552/tools/tests/windows/test-shader-pointer-scan.py` compares
the actual updated function against its previous body. It passed **15,385 exact
result/output comparisons over 3,049 real shader modules** and authored escape,
truncation, malformed-instruction and SPIR-V 1.4 cases. Alternating-order
CPU timings were **3,573.255 -> 1,888.755 ms**. These are synthetic-mask transform
timings, not measured game speedup, complete live variant coverage or proof
that stutter is gone. Evidence and source hashes:
`v552/build/ai-hooks/shader-transform-20261221-011211/`.

The final test additionally exhausts all 65,536 opcodes against the actual
pointer-use helper; it passed and measured 3,026.065 -> 1,611.116 ms. These remain
synthetic-mask CPU measurements, not FPS or live loading results.

The isolated builder recompiles this owner with the current renderer: all 29
translation units compiled and linked. New candidate SHA256:
`63c8edcb7f0db3a71b7ef97583345ececb9b3b95a4b8ba4393fd8657e8a828e1`,
under the evidence directory's `candidate/`. All 57 source/header fingerprints,
both shared/private generated-module pairs, and unchanged prebuild runtime hashes
were independently verified. Previous stage-cache and paused reflection binaries
remain intact. Original 756 object size/mtime checks passed, not full content hashes.
Prelink free RAM was 7,110,072 KiB with no conflicts; the standing build-only RAM
waiver remains separate from launch guards. See `verification.json`.
No new GPU/gameplay test has been performed or authorized. A fresh approved
Inkopolis test using the latest closed reuse cache is needed to measure live impact.

## Stage-cache reuse — closed 2026-12-21; smoother reported

`playtest-stage-cache-reuse-20261221-010138` closed normally; no game/driver
processes remain. Same candidate `8e1f3ffd...`, all 56 source fingerprints match.
The five copied cache hashes matched the preceding population result, and the
game confirmed loading the saved PRE/FS payloads. The user reports
`smoother,done`; visuals were not explicitly confirmed.

User-bounded interval: 324 thresholded selected submissions, 294 pipeline
creations / **304.1 ms**, zero evictions; worst selected submit **325.3 ms**
(320.8 replay, 132.2 pipeline creation, 3.7 fence). Previous population interval
was 994.3 ms pipeline creation / 700.5 ms largest submit. These are not controlled
A/B measurements or presented-frame percentiles.

Seventeen new slow-build samples report PRE **1 hit / 11 valid** feedback and
FS **0 / 17**, without log saturation. At least one driver-reported cross-launch
pre-raster hit is confirmed. These are **not overall hit rates**: builds below
5 ms, including fast hits, are omitted from this log. Normal close saved PRE
5,538,726 / FS 30,064,957 bytes; shared remained 210,436,736 bytes, VI/output 36
each. `RESULT.json` preserves all hashes, markers and final log SHA-256
`f3dfdb80c8a2177340c9885e2803c0b8e8bf69a89ce6d020c99f622d7938e68d`.
Validation was off; seven known unsupported geometry-stage rejections remain.
Improvement is encouraging, but gamewide stutter-free behavior is not proved.
No automatic relaunch; another playtest requires fresh approval.

## Stage-cache population — closed 2026-12-21

`playtest-stage-caches-20261221-005000` closed normally; no game/driver processes
remain. Candidate `8e1f3ffd...` and all 56 source/header fingerprints unchanged.
The four stage caches initially loaded zero bytes. Normal close successfully
serialized pre-raster **5,296,878 bytes**, fragment **27,200,686 bytes**, and
vertex input/output **36 bytes each**. The shared cache saved 210,436,736 bytes
with its previous hash unchanged. No cache-save failures were reported.
`RESULT.json` records exact sizes/hashes and final log SHA-256
`e24e5798916d46cf97a3ba3e0d60c4f881f9d259b0e50323e44e8aeb5786fe21`.

User-bounded Inkopolis loading: 418 thresholded selected submissions, 282
pipeline creations / 994.3 ms, zero evictions; largest submit 700.5 ms including
485.5 ms pipeline creation, 3.5 ms fence. New slow samples reported fragment
0 hits / 74 valid and pre-raster 0 / 63 valid feedback on this first population
run. The sample cap saturated. This establishes actual driver serialization,
**not cross-launch cache reuse, a controlled speedup or stutter-free behavior**.
Seven known geometry-stage rejections remain separate; validation was off.
Both immutable markers are preserved. Octo remains paused. A fresh user-approved
second launch is needed to test loading these saved stage files and valid hit
feedback; no automatic relaunch is authorized.

## Separate library driver caches — offline follow-up, 2026-12-21

The previous two closed runs retained a byte-identical 210,436,736-byte shared
cache. This does **not** establish why the driver reported application-cache
misses. A native Windows rename probe also succeeded; no rename bug was assumed.

Default-off `NX_PIPELINE_LIBRARY_CACHES=1` now uses four independent persistent
driver caches for vertex input, pre-raster, fragment and output libraries. This
follows the [Vulkan GPL guidance](https://docs.vulkan.org/features/latest/features/proposals/VK_EXT_graphics_pipeline_library.html)
to avoid mixing library-stage types in a pipeline cache. The existing shared
cache remains responsible for final links, compute and monolithic fallback.
The owner resolves all handles before parallel native calls; workers only use
the already-selected handles. Failed creation retains the shared-cache fallback.
Existing shared files are neither modified in format nor copied into each new
stage file. Stage files are limited to 64 MiB serialized each, shared to 512 MiB;
driver memory use is not inferred from these limits. Runtime caps remain enabled.

The cache owner now reports size/data query failures, temporary-file errors,
replacement errors and successful saves. Failed saves never replace the old
destination or mark that cache clean. Optional stage failures do not redefine
the existing shared-cache recipe receipt. Default-off state uses the original
cache selection. Same-size changes still save by revision, not file length.

Production-body cache fixture `pipeline-cache-test-cc8753f7` and full GPL fixture
`dynamic-test-6572e2ec` pass with mock Vulkan, real Windows file replacement and
serial/parallel cache selection. This is not real-driver cache-hit, visual,
performance or gamewide stutter-free proof. Evidence and the coherent 28-unit
build are under `v552/build/ai-hooks/cache-persistence-fix-20261221-002433/`.
The 28-unit build linked successfully: candidate SHA-256
`8e1f3ffd34be16f7d80480cbe0e92f7fc8c2f80eef41789b4afb0192a679c142`,
all 56 source/header and both shared/private generated-file hashes match.
Pre-link Windows RAM was 7,529,384 KiB, no conflicting processes. Sources and git
state stayed unchanged during compilation; original object sizes/mtimes were
preserved (not all object contents hashed). Prior candidates remain intact.
No gameplay was launched; fresh approval is required for testing. New caches
start empty: inspect first-run save results after normal closure, then request a
separate second run to test persisted driver feedback. Neither first-use stalls
nor gamewide stutter-free behavior are claimed fixed by these offline checks.

## Inkopolis driver-cache feedback — closed 2026-12-21

`playtest-library-cache-feedback-20261221-000651` closed normally; no remaining
game/driver processes. User set Octo testing aside. Candidate `664f2e48...`, all
55 source/header hashes and both immutable Inkopolis marker snapshots checked.
Final log SHA-256:
`fa2b8c548b53a9096f99c2ec23c2c4740cc12bebb83cc3e982cd3ca6a7d8228d`.

The user-bounded loading interval contains 552 thresholded selected submissions,
287 pipeline creations / 1,014.0 ms and zero evictions. Largest selected submit:
685.6 ms, including 480.2 ms pipeline creation, 684.4 ms replay and 0.4 ms fence.
Among 64 new bounded slow-build samples, fragment creation reported **0 hits / 64
VALID application-cache feedback results**; pre-raster reported **0 / 53**.
Fragment/pre-raster driver durations total 340.999 / 114.422 ms, overlapping
rather than additive wall time. Native link samples remain small. This supports
investigating application driver-cache reuse/compatibility and first-use shader
compilation, not increasing the executable LRU to fix this interval.

These are samples, not all pipelines or internal driver-cache behavior; the
128-sample cap saturated during loading. Reporting delay and thresholded logging
prevent exact visual-frame or FPS conclusions. No controlled comparison,
validation or stutter-free proof. Seven known unsupported geometry-stage
rejections remain separate. `RESULT.json` preserves final evidence; next work is
offline Inkopolis investigation, with a fresh approval required before any launch.

## Optional native-library cache feedback — 2026-12-20

`NX_PIPELINE_LIBRARY_FEEDBACK=1` requests pipeline-only feedback for VI,
pre-raster, fragment and output library creation. Vulkan 1.3 is required;
the option defaults off. Concurrent calls use separate stack-owned feedback
structures and preserve the existing extension chains. Only successful results
with `VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT` contribute to valid/hit counts
and driver durations; invalid or failed results are not classified as misses.
Final-link and monolithic fallback calls retain their existing feedback behavior.

The existing bounded slow-build samples now include `pre_cache=hits/valid`,
`fs_cache=hits/valid` and corresponding driver durations. `0/0` means unknown or
no native creation, not a measured miss. Parallel durations overlap and must not
be summed. This diagnostic does not change shader code, graphics keys, draw
submission, or native object ownership; no performance improvement is claimed.

Actual production library mock tests pass for serial/parallel valid hits,
valid misses, invalid feedback, failed feedback exclusion, preserved chains,
cache reuse and disabled behavior (`dynamic-test-ba0da5a2`). Viewport regression
passes (`viewport-test-79694872`). Evidence/build directory:
`v552/build/ai-hooks/library-cache-feedback-20261220-223510/`.
Build succeeded: 27 translation units; candidate SHA-256
`664f2e4836c0e57c43ba69d8bf6ee93dd95b296269675bfe3b633b0b2a48ffaf`.
All 55 source/header fingerprints and both shared/private generated pairs match.
Runtime inputs and git status/tracked diff stayed unchanged during compilation;
original object size/mtime checks passed, prior candidates were preserved.
Pre-link free RAM was 1,482,040 KiB with no conflicting processes, using the
standing build-only RAM waiver. No gameplay or GPU validation was performed.
`verification.json` records checks and limitations; a new driver test requires
fresh approval. This build does not establish cache-hit behavior or a speedup.

## Bounded native shader-library overlap — 2026-12-20

### Closed manual driver test

`playtest-parallel-library-20261220-205306` closed normally with no remaining
game/driver processes. User feedback: **"smooth, done"**, following the Octo menu
transition. Candidate `9656405e...` and all 55 source/header fingerprints remained
unchanged. Final log SHA-256:
`df3a001b36a5839ecfaf0abf6f33c0ef33b6485bd7656712512e1d2347f9327a`.

The user-bounded Inkopolis interval still contains a 652.7 ms selected submission,
including 451.3 ms of pipeline creation. Native samples prove overlap: one build
took 5.147 ms wall time with 1.918 ms pre-raster and 5.064 ms fragment durations,
`parallel=1`. The Octo marker interval appended 23,082 log bytes but contained no
thresholded slow-submission or slow-build entries; attribution was not saturated.
These are not complete frame timings, exact visual boundaries or a controlled
A/B comparison. Subjective Octo smoothness does not prove gamewide stutter-free
rendering; visuals were not separately confirmed. Validation was off, and seven
existing unsupported geometry shader rejections remain. Immutable marker logs and
paired JSON plus `RESULT.json` retain evidence. No game is running; a new test
requires fresh approval.

`NX_PARALLEL_PIPELINE_LIBRARIES=1` is a default-off scheduling change, not a
background renderer or predictive stage list. If both pre-raster and fragment
libraries are missing, one `std::async(std::launch::async)` worker makes only the
pre-raster native creation call while the owner thread creates the fragment
library. The future is joined before either handle is published, linked, cleaned
up or used by a draw. At most one worker exists per synchronous creation; cache
hits and absent fragment stages do not launch it. Worker-launch failure falls
back to serial creation. Either native failure drains both attempts, destroys
unpublished handles and preserves monolithic fallback/device-loss rules.

All library maps/LRUs, shader identity lookups and executable ownership remain on
the GPU-lock owner thread. Immutable create-info chains, shader modules and
layouts outlive the joined calls. The existing `VkPipelineCache` is created with
flags zero; Vulkan specifies internally synchronized concurrent pipeline-creation
access in this case. No draw skipping, shader changes or cache-key weakening is
introduced. The six phase counters remain valid per phase, but overlapping
durations must not be summed as elapsed wall time; slow-build logs append a
`parallel=` pair count.

Production-source mock-driver tests use a two-party barrier to require overlap,
check worker/owner thread roles and exercise both error sides, device loss,
serial/default behavior and reuse/cleanup. These tests are not real-driver
performance or Vulkan validation. Evidence and isolated build:
`v552/build/ai-hooks/parallel-library-20261220-201144/`. Final isolated build
succeeded (27 translation units, serial O1, one-thread LLD):
`candidate-final/sp2-v552-ai-observe.exe`, SHA-256
`9656405e7e2ce71470e0af853dcf800c179896d31f37a44d2256d6a47c760f11`.
All 55 source/header fingerprints and both shared/private generated modules were
independently verified. Runtime sources and git state did not change during the
final build; original object size/mtime checks passed, not a complete content
rehash. The prior candidate and paused reflection binary were preserved.
Pre-link free RAM was 6,109,296 KiB with no conflicts, under the user's standing
build-only RAM waiver. Final mock checks: `dynamic-test-a3656613`,
`viewport-test-f49007b6`, and submission-safety tests passed.
The expected ceiling is overlapping independent native calls, not eliminating
first-use work; driver internal serialization or thread-launch overhead may
erase the benefit. The closed driver test above establishes overlap, not a
controlled performance improvement or complete Vulkan validation.

## Layout-reuse hypothesis rejected — 2026-12-20

Evidence: `v552/build/ai-hooks/layout-reuse-audit-20261220-191828/`.
The actual production reflector processed 3,049 packed shaders from all 3,159
recipes in the last closed fragment-reuse run. All shader base-code digests match
the recipes; no shader or recipe was missing. Descriptor signatures were rebuilt
from actual type/count/set/binding/stage declarations. Widening all descriptor
visibility to vertex + fragment yields **275 signatures before and after**, and
**1,967 fragment-shader/layout pairs before and after**. It therefore does not
reduce the measured layout variation and was not implemented.

These are offline descriptor-interface counts, not native library counts or
timings; shader patch variants, dynamic-UBO device-limit fallback and other GPL
state are not modeled. Widening also requires per-stage descriptor-limit checks.
Vulkan's independent-sets feature allows omitted whole sets, not arbitrary
binding removal from a set shared by both shader stages. The current full-layout
identity must remain in library keys. No unsafe key collapse, speculative shader
interning, new runtime policy, build or gameplay was added. The remaining loading
hitch still requires correctly scheduled preparation of distinct first-use shader
libraries; this audit is not a stutter fix or proof of gamewide smoothness.

## Native creation-phase attribution — 2026-12-20

Approved manual run `playtest-pipeline-attribution-20261220-125405/` is closed
normally; no game/driver processes remain. Four immutable start/arrival snapshots
and paired JSON preserve user-reported Inkopolis loading and Octo menu boundaries.
Inkopolis interval: 317 creations / 1,385.5 ms across 604 selected submissions,
zero evictions; worst submission 828.5 ms, pipeline cost 598.1 ms, fence 0.8 ms.
Six sampled slow creations at frame 2610 took 7.193–8.435 ms each: fragment
compilation 5.538–6.268 ms, pre-raster 1.584–2.206 ms, final linking only
0.017–0.045 ms. These samples implicate shader-library compilation, not final
linking; they do not establish full interval phase totals or a universal bottleneck.
Octo interval: 41 creations / 118.0 ms across 57 selected submissions; worst
146.6 ms, pipeline 89.4 ms, fence 1.8 ms, zero evictions. Phase logging was already
saturated, so no Octo-specific phase split is available. Neither interval is a
controlled FPS comparison or an instrumented exact visual frame boundary.
Final log SHA256 `ea6b329a89656744d0df1e16dd51be89934b16fb9dbd35077467c4885a01f3d2`;
seven known unsupported geometry-stage rejections remain. Candidate and all 55
source fingerprints unchanged; `RESULT.json` records normal closure and limits.

The targeted captures below establish aggregate creation cost, not whether the
driver stalled compiling a new shader library or linking existing libraries.
The existing `GraphicsPipelineLibraries` owner now records native call counts
and steady-clock duration separately for vertex input, pre-raster, fragment
shader, fragment output, executable link and monolithic fallback. Failed calls
are included; cache hits add no native-call time. No creation flags, rendering
state, ownership/retirement, fallback policy or draw behavior changed.

`PIPEBUILD` logs identify the six per-build phase deltas and shader hashes for
the first 128 graphics builds taking at least 5 ms. One saturation message follows;
counters continue afterward. This bounded diagnostic is independent of verbose
`NX_PIPELINE_FEEDBACK`. Its clocks/logging have overhead and it is not itself a
stutter fix or proof that a particular compilation policy is faster. Saturation
must be checked before interpreting a missing late-stage log.

Production code/mock-driver regression `dynamic-test-20814e6e/` passed phase
counts for initial creation, library reuse, unsupported fallback and subset/link
failure, including timings of failed driver calls. Existing state/key/ownership
checks and the 1,000-draw differential pass. Evidence/build directory:
`v552/build/ai-hooks/pipeline-attribution-20261220-123624/`.
Candidate linked and independently verified: SHA256
`04c977bd2ba63d368b2a76dc2f7bb701c4321c129d800bee2cec03bd3eafd19d`.
All 55 source/header fingerprints and both shared/private generated modules match;
27 translation units compiled, prelink 5,630,452 KiB free / no conflicts under
the standing build-only RAM waiver. Runtime hashes and git status/diff unchanged
during build; original 756 object size/mtime assertion passed, not all contents
hashed. Prior candidate/reflection executable preserved. The closed attribution
run above provides phase samples, not measured improvement from a new policy.

## Targeted loading and Octo menu markers — 2026-12-20

`playtest-menu-transition-20261220-122714/` closed normally; no game/driver
processes remain. Candidate `8e741e97...`, dynamic-state memoization ON,
validation/feedback/AI/reflections/resident warmup/input automation OFF.
User confirmed Inkopolis hitch **during loading** and Octo Expansion hitch
**as the menu appeared**. Immutable before/arrival snapshots and paired JSON
preserve user reports, timestamps and interval metrics:

| User-reported interval | Selected submissions | Pipeline creations / time | Largest submit / creation time |
| --- | ---: | ---: | ---: |
| Inkopolis loading | 597 | 301 / 1233.3 ms | f2716: 798.8 / 584.3 ms |
| Octo menu arrival | 24 | 28 / 87.3 ms | f8169: 130.5 / 80.4 ms |

Both intervals have zero recorded evictions. Largest-submit fence waits are
0.9 ms in each interval; these are not full GPU-time measurements. Pipeline
creation contributes substantially but does not account for all replay time.
Reports include human reporting delay: exact visual hitch frames and game-state
boundaries are unverified. Seven existing unsupported geometry shader rejections
remain separate. Final log SHA256:
`63e25e0518ca7dd8b7865cc2b5fcd7405797141a4517996ce5ecda5ad9485ef1`.
No controlled FPS comparison or gamewide stutter-free claim follows. Continue
offline compilation-path analysis; another gameplay run requires fresh approval.

## Validation-OFF performance result — 2026-12-20

`playtest-viewport-performance-20261220-103709/` closed normally; no game/driver
processes remain. Same `271874b6...` executable / all 54 fingerprints unchanged.
Dynamic state ON; validation, detailed pipeline feedback, AI/reflections, resident
warmup and automatic input OFF. Final log SHA256:
`b06e23247895dc0a2465321709cf3235795696f544292218c8d3dd2de70bf3a7`.

9,357 selected NSUB records include 79 submissions over 100 ms, 2,274 creations /
48,321.6 ms creation time / 374 evictions. Worst: 7,782.0 ms submit, 7,515.2 ms
creating 108 pipelines, 108 evictions. Another: 7,158.5 ms submit, 6,843.9 ms creating
90 pipelines, zero evictions. Compilation remains a major hitch source without
validation; neither validation nor eviction alone explains it. Late replay-thread
samples around 8.3–13.0 CPU ms / 11.7–13.9 wall ms are not presented FPS. No complete
frame-time distribution or controlled same-route A/B is available. Seven unsupported
geometry shader rejections remain; 2,887 known recipes at close. User reported
`some stage fine some stage low fps`. Stage names and whether low FPS persists after
compilation settles are unknown; visual correctness is not confirmed. This does not
establish gamewide improvement. `RESULT.json` preserves selected metrics and limitations.
No automatic relaunch or new runtime edits; fresh gameplay approval required.

## Latest viewport-fix live result — 2026-12-20

`playtest-viewport-validation-20261220-103053/` closed normally, independently
confirmed by no game/driver processes and `window closed`. Candidate `271874b6...`
and all 54 source/header hashes are unchanged. Vulkan/sync validation and dynamic
state were enabled; AI, reflections, resident warmup and automatic input were OFF.
Final log SHA256 `8552a8a7c85d7a93778c38fc4f7d6f88440fb1ce39441ec5d72e00a78b0a8707`:
zero emitted Vulkan errors, synchronization hazards or zero-width viewport errors;
ten warnings. This is limited coverage, not proof the original offending draw was
reproduced. User reported `fps too low for testing`. Exact validation overhead and
normal performance remain unmeasured. `RESULT.json` preserves evidence. No game is
active; a validation-OFF performance run needs fresh approval, with no auto-relaunch.

## Viewport correction linked — 2026-12-20 (live validation pending)

`viewport-ram-bypass-20261220-102509/candidate/sp2-v552-ai-observe.exe` built
successfully from all 27 translation units. SHA256:
`271874b6d9203a41ef40a006374ab4d2c0064ba21bc6c2e4fac7833d955ff301`.
All 54 source/header fingerprints plus both shared/private generated-module pairs
independently match. Source/docs and git state were unchanged during the build;
previous executables and original-object size/mtime are preserved. Pre-link free
RAM was 7,062,452 KiB (6.74 GiB), with no conflicting processes. User-authorized
build RAM bypass applied; runtime safeguards remain unchanged.

The executable includes the tested viewport correction. CPU viewport and dynamic
pipeline regressions passed; no new GPU validation or gameplay occurred. Zero-width
points/lines with nonempty scissor still explicitly reject. Fresh approval is needed
for a new validation run; performance proof remains separate. Earlier unlinked and
RAM-blocked sections below describe historical attempts, not the current candidate.

## Current build RAM authorization — 2026-12-20

User authorized bypassing the build RAM minimum until explicitly revoked. The
AI/renderer candidate builder now records available RAM without enforcing 7 GiB;
conflicting-process checks, serial compilation, staged linking and original-object
preservation remain. Runtime memory safeguards and gameplay approval are unchanged.
This supersedes historical build-gate blockers below, not their recorded results.

## Guarded rebuild retry — 2026-12-20 (compiled, not linked)

`viewport-rebuild-20261220-102200/` compiled all 27 translation units successfully.
The immediate pre-link Windows guard stopped at 7,150,296 KiB free (6.82 GiB),
below 7 GiB; startup had 9,504,076 KiB and no conflicting processes were found.
No linker ran, executable was replaced, gameplay started or RAM waiver reused.
CPU regressions passed again: `viewport-test-363cfc38` and
`dynamic-test-31c49291`. Existing candidate `13dc01df...` still lacks the viewport
correction; only its recorded `nvn_draw.cpp` source fingerprint is stale (53/54
match). More pre-link headroom and then fresh live validation remain necessary.

## Offline viewport correction — 2026-12-19 (not linked)

`nvn_draw.cpp` now legalizes zero-width filled triangles using a valid placeholder
viewport and empty scissor. The original draw, vertex/storage execution and query
work remain; no draw is skipped. Nonzero widths are unchanged. Zero-width points
or lines with nonempty scissor reject explicitly because they can still rasterize;
their exact handling is not implemented. The live error's primitive type is not
yet established, so this correction is not a claim that the next run will pass.

Actual-helper/dynamic-memo CPU fixtures passed (`viewport-test-c1fac8a3`), along
with dynamic-pipeline regression (`dynamic-test-b310eb2b`). No GPU validation was
run. Build startup stopped before compilation/link: 6,206,500 KiB free (5.92 GiB),
below the normal 7 GiB guard. Evidence: `viewport-fix-20261219-081150/`.
The unchanged `13dc01df...` candidate lacks the correction; 53/54 recorded source
hashes match (only `nvn_draw.cpp` differs). Rebuild and a fresh approved validation
run are required. The prior one-launch RAM waiver is consumed.

## Latest live result — 2026-12-19

`playtest-gamewide-dynamic-20261219-074448/` closed normally; no game/driver
remains. Dynamic state and Vulkan/synchronization validation were enabled, with
AI/reflections/resident warming and automatic input disabled. Validation did not
pass: ten emitted zero-width viewport errors, `VUID-VkViewport-width-01770`,
zero emitted synchronization hazards, ten warnings. Suppression limits incident
count interpretation. The seven unsupported geometry shader rejections remain.
At closure, candidate/source fingerprints matched (54/54). `RESULT.json` preserves the
final log hash, error messages and selected submission metrics.

Selected NSUB totals: 2,146 pipeline creations, 8,330.6 ms creation time and 99
evictions. Worst submission was 4,794.6 ms, including 4,730.2 ms replay but only
1,004.2 ms pipeline creation and 26.1 ms fence wait. Do not attribute the entire
stall to pipeline compilation or infer a speedup from validation-on logs.
User reported no noticeable stutter and fine visuals, but slow overall execution,
which they attribute to validation. This is subjective scene-specific feedback,
not a controlled validation-overhead measurement or gamewide correctness proof.
The viewport errors remain unvalidated after the source correction above. Next: validate it and trace the
unaccounted replay cost offline. The one-launch RAM waiver is consumed; no
automatic relaunch or permanent guard change.

## Gamewide follow-up — dynamic pipeline state (not live-validated)

The route-priority run is closed normally. User tried another stage and reported
less frequent but noticeable stutter; no controlled comparison is claimed. Its
worst logged submission still spent 4,509.2 ms creating 98 pipelines (4,786.8 ms
total). Stage-specific residency cannot cover a changing gamewide working set.

The new default-off `NX_DYNAMIC_PIPELINE_STATE=1` path uses Vulkan 1.3 core dynamic
cull/front-face, depth test/write/compare/bounds enable, stencil enable/operations,
and depth-bias enable. All values are emitted before EVERY draw from original
guest state, including the existing inert-depth cull and depth-bias rules. Only
those dynamic fields stop distinguishing executable and graphics-library keys.
Shader variants, topology, vertex formats/strides, polygon mode, depth clamp,
blending and attachment formats remain static. No draw skipping, asynchronous
missing-pipeline rendering or weakened depth/stencil policy is introduced.

Device setup resolves all nine command pointers before recording. Explicit opt-in
fails initialization on Vulkan <1.3 or missing commands. Default-off preserves
the static path. Dynamic recipes use a separate settings identity: old static
resident/route files must not be reused as dynamic recipes. Initial playtest must
leave resident warmup and old route selection OFF.

`test-dynamic-pipelines.py` compiles production state emitters, canonical keys,
command loader and graphics-library code against mock Vulkan. It covers repeated
draw state, missing commands, static/dynamic key isolation, retained static fields,
library reuse and failure cleanup. `dynamic-test-dc064547` passed; five native
translation units passed syntax checks, and resident tests passed. Isolated build
evidence: `v552/build/ai-hooks/gamewide-dynamic-20261218-131400/`. First link required
rebuilding current capture/full-fence dependencies alongside draw/device owners;
these are retained, never replaced with no-op stubs. Live validation, visual
equivalence, actual pipeline-count reduction and frame-time benefit remain pending.
This reduces a class of gamewide variants; it does not promise zero stutter or
remove shader, attachment, topology and vertex-input first-use compilation.

Read-only counting over the closed other-stage run's 4,867 known recipes leaves
4,436 distinct records after removing only the new dynamic fields: 431 fewer
(8.9%). `dynamic-test-4382b300` verified the historical file checksum/layout before
counting. This is a saved-recipe opportunity bound, not measured live cache hits,
time saved or evidence that all remaining compile bursts disappear. The stencil
and depth/cull values remain per-draw commands, not approximated defaults.

Final candidate is linked at that evidence directory's
`candidate-final/sp2-v552-ai-observe.exe`, SHA256
`13dc01df98fc8218259bd34c89a22178dd2cea42f17add034ed1814bd6337937`.
27 translation units compiled serial O1; normal prelink gate passed with
8,302,088 KiB free/no conflicts. All 54 source/header fingerprints and both
shared/private generated modules match; runtime source hashes/git status/tracked
diff stayed unchanged during the final build. Original 756 object size/mtime
preservation passed (not all content-hashed). Prior candidates remain untouched.
Submission and transfer fixtures also passed. No gameplay or GPU validation was
started by this build. First approved live test needs validation/feedback, manual
visual checks and more than one stage; leave AI/reflections and resident/old-route
warmup OFF to isolate this change.

Evidence: `v552/build/ai-hooks/stutter-audit-20261218-114835/report.json`.
Rerun its adjacent `audit.py` with `python -B`. It reads historical files only,
verifies recipe checksums and shader hashes, and asserts all seven stage findings.
That original audit changed no runtime source, cache, saved game or candidate.

## Confirmed bottleneck

Native graphics-pipeline creation dominates the largest logged stalls. The old
OFF run's frame 826 spent 17,923.2 ms creating 257 pipelines inside an 18,436.4 ms
submission; its fence took 16.4 ms. This was not reflection or AI logging work.

The latest recording/replay logs are warmer, but still contain bursts:

| Run | Submission | Pipelines | Pipeline time | Submission time |
| --- | ---: | ---: | ---: | ---: |
| Recording | 809 | 257 | 659.7 ms | 979.8 ms |
| Recording | 1803 | 266 | 566.6 ms | 869.7 ms |
| Replay | 607 | 257 | 643.4 ms | 966.1 ms |
| Replay | 1686 | 266 | 564.7 ms | 879.5 ms |

These are selected/thresholded `NSUB` submissions, not complete presented frame
times or FPS percentiles. Different routes, cache histories and binaries prevent
a controlled speedup claim. The divergent input tape is smoke-test input only.

## Preparation is not resident-pipeline warmup

The replay's preparation process reused 4,588 confirmed recipes, built zero, and
reported no unavailable/failed recipes. The game still logged 1,997 pipeline
creations and 5,680.7 ms in those calls. Only six new recipes were added; the
previous ON run added zero despite logging 1,975 creations. New combinations
alone therefore do not explain these creation counts.

`nvn_pipeline_preparation.cpp:203–218` accepts a compatible disk-cache receipt or
completed-record checkpoint without creating native pipelines. The preparation
process then exits. `graphics_pipeline()` has a process-local LRU, initially
empty (`nvn_pipeline.cpp:792–825`); a miss synchronously creates/links native
pipelines (`:1107–1121`). A disk cache cannot preserve `VkPipeline` handles across
processes. A preparation receipt is not proof of zero first-use work in the game.

The latest logs also show 28/32 evictions, but none during the large early bursts.
Raising the default 2,048-pipeline cap alone would not eliminate those bursts and
would require a memory-budget measurement. Per-creation feedback was off, so
driver-cache misses versus library compilation/linking cost remain unmeasured.

## Seven shader failures are unsupported geometry stages

For every failed hash, saved guest header bits 10–13 equal 4 and translated
SPIR-V `OpEntryPoint` execution model equals 3 (Geometry). The saved translator
logs also say geometry. `stage_of_header()` only recognizes vertex, fragment and
compute (`nvn_shaders.cpp:196–215`); `finish_shader()` rejects unsupported results
(`nvn_shader_compile.cpp:429–436`). The generic stage-mismatch text obscures an
unsupported-stage limitation, not a proven vertex/fragment translator bug.

Do not remove the guard, relabel geometry as vertex, or claim these asynchronous
failures caused the measured pipeline stalls. Supporting geometry requires its
actual pipeline, reflection, resource and draw semantics, a separate feature.

## Next engineering step

Investigate bounded **same-process** known-pipeline warmup before guest execution,
reusing the existing recipe loader and graphics-pipeline owner rather than adding
a second cache. It must create actual handles even when a disk receipt matches,
retain them under an explicit measured memory budget, preserve layout/shader
identity and fenced retirement, and keep cancellation/error handling. Avoid
prewarming more than the cache can retain. Do not skip draws or publish completion
after partial work. This design is not implemented or performance-validated.

Use existing `NX_PIPELINE_FEEDBACK=1` diagnostics in a separately approved,
isolated run to identify driver-cache/subset/link cost before choosing a library
policy. The old warmed and cold logs are not that comparison. No new gameplay
approval has been requested or consumed by this audit.
# Source follow-up: bounded resident warmup (linked, first live run closed)

`NX_PIPELINE_RESIDENT_WARMUP=1` is default-off. Before guest boot, the existing
preparation UI builds at most the first 512 compatible recorded recipes, further
bounded by a finite pipeline LRU capacity. A zero (unlimited) LRU still warms only
512. It does not trust a disk receipt as native-handle residency. Shader objects
stay alive for native-cache pointer keys; graphics-only aliases require equal
stage, shader name and exact original SPIR-V digest. Real guest shader constants,
control and descriptor binding metadata are not replaced. Native layout sharing
is required. Pipelines use the existing LRU and retirement path; guest frame
counters do not advance during resident preparation.

Cancellation or missing/failed recipes prevents boot rather than silently
continuing after an incomplete requested warmup. Normal default-off boot and
disk-only preparation remain available. Once booted, ordinary LRU eviction still
applies: no permanent pinning, second cache, skipped draws or unlimited retention.
This first fixed bound is not route selection, an actual driver-memory budget,
or proof of stutter improvement. Driver/device loss and validation still require
real GPU testing. Existing process memory guard remains active.

`v552/tools/tests/windows/test-resident-pipelines.py` runs extracted production
preparation and alias functions with mocked shader/device/pipeline operations.
It checks the 512/smaller/unlimited bounds, receipt bypass, cancellation and
failures, exact shader reuse/rejection and original disk-only receipt behavior.
It is not a Vulkan integration test. The four changed C++ translation units
also passed cross-compiler syntax checks. The initial source-only session had
2,894,772 KiB free and did not build. A subsequent guarded build succeeded with
9,751,644 KiB free before link: eight translation units, serial O1, one-thread
staged link. All 11 source fingerprints and both private/shared generated modules
independently match. Original 756 object size/mtime preservation passed (not all
content-hashed); sources/status/diff were unchanged during build. Post-build CPU
fixtures `resident-test-c1b86b05` and `input-test-8761f336` passed.

Candidate: `v552/build/ai-hooks/resident-build-20261218-122227/candidate/sp2-v552-ai-observe.exe`,
SHA256 `dfa9802663eb49e14901163a281083daa9eeb7795e4df733a77625cdaf18035f`.
Evidence: adjacent `verification.json`, `build.log` and `execution.json`;
initial implementation evidence remains under `resident-warmup-20261218-120847/`.
First approved live run is now closed normally:
`v552/build/ai-hooks/playtest-resident-20261218-122804/RESULT.json`.
The actual process built 512/512 warmup pipelines with zero unavailable/failed
recipes and 8.43 MiB shader backing (not total driver memory). AI observation and
reflections were off, and no recording/replay/input injection was enabled.
Gameplay still logged 1,435 pipeline creations / 4,865.1 ms over 637 selected
NSUB submissions, 23 above 100 ms. The largest was 1,055.4 ms, including 606.2 ms
for 266 pipelines. This is not a controlled A/B comparison or complete frame-time
distribution. Seven existing geometry-stage rejections remain. The final pipeline
library summary includes warmup: 2,653 built, 5,439 reused, 2,023 linked, zero failed.
Exact gameplay hits on warmed keys, total driver memory, Vulkan validation and
stutter benefit remain unproven. Next investigate recipe selection and exact
cache-key reuse offline, rather than simply increasing the cap. A new live test
requires fresh approval; do not launch or replay automatically.

### Optional bounded route priorities (linked, live test pending)

With resident warmup enabled, `NX_PIPELINE_RESIDENT_ROUTE=<file>` reads a bounded
`SP2PIPE1` recipe file. The settings identity must match and every priority recipe
must exist in the current known list. Priority order is preserved, followed by
global-list fallback, under the unchanged min(512, finite LRU capacity) limit.
Missing, empty, corrupt, incompatible or unknown recipes prevent boot. The flag
is ignored by disk-only preparation; absent flag preserves prior selection.

Export only from a closed feedback-enabled resident run:

```text
python -B v552/tools/select-resident-route.py <known-pipelines-v1.bin> <prepared-pipelines-v1.bin> <game.log> <new-output-directory>
```

This produces `resident-route-v1.bin` and a hash-backed `REPORT.json`, without
modifying source caches. Ranking is descending recorded creation host time,
stable first-creation order for ties. Exact successful-feedback/checkpoint counts
must match; ambiguous repeated/failed/missing records are rejected. This is an
offline correlation of successful creation order, not instrumented per-draw IDs.
The selected route's top 512 cost-ranked recipes account for 3,836.535 ms of
4,919.644 ms recorded creation calls; it is not a saved-frame-time forecast.
The checkpoint omits warmed hits and cannot represent the full route working set.

Production-body resident fixture covers priority selection, fallback, unchanged
bounds and bad-file/settings/unknown-recipe rejection. The exporter has a separate
assert-based synthetic check, `test-select-resident-route.py`. Evidence/output:
`v552/build/ai-hooks/route-selection-20261218-125229/`. Source/build status is
recorded in the handoff. Candidate SHA256
`59743789cd9bea3cb645622b8ba1a0bb7cc4b5fc80e89fa7d8f5a9d59cf2669e`;
all 11 source and both shared/private generated fingerprints independently match.
Eight translation units and staged link succeeded with 9,114,516 KiB free before
link, normal safety guards. Production-body fixture and exporter tests passed;
old candidates and original object size/mtime preserved. No live priority-selection
benefit or startup/memory tradeoff has been measured. New gameplay needs approval.

Build through `experiments/lan/build-ai-observe.py --resident-warmup --input-tape`
with its required generated/exefs/new-output arguments; normal memory/process
guards remain. Existing candidates and historical cache/run evidence are unchanged.

## Closed-run recipe coverage audit

`v552/build/ai-hooks/warmup-reuse-audit-20261218-124451/audit.py` verifies recipe
checksums, the original copied-cache hash, final log hash and checkpoint records.
It writes its own `report.json` only; no GPU, game, runtime source or historical
cache changes. User feedback for the first resident run was **unchanged** stutter.

- Initial and final known lists are byte-identical: 4,594 recipes.
- Warmup selected the first 512. None was recorded as recreated during gameplay.
- The gameplay checkpoint contains 1,511 distinct successful creation recipes;
  all were already known, but outside that prefix (indices 512–4,276).
- Final library link count reconciles: 512 warmup + 1,511 gameplay = 2,023.

Incomplete selection coverage is demonstrated. This does not prove every warmed
recipe was drawn or establish exact warmup-hit counts: the checkpoint records
successful cache misses, not hits. It also does not establish a universal alias/
cache-key failure. No controlled speedup or driver-memory claim follows.

Next engineering target is bounded route-relevant selection using recorded
recipes, with coverage and memory measurement. Do not simply increase the 512
warmup limit or 2,048-entry LRU: their memory costs are not measured. A route's
creation checkpoint alone is not its entire draw working set, because warmed
hits are absent from it. No policy change or new launch is part of this audit.

# 2026-12-20 follow-up: redundant dynamic commands

The gamewide dynamic-state path emitted ten Vulkan commands on every draw even
when all effective state was unchanged. The draw-owned `Bound` cache now stores
the derived native values and emits only changed commands (front/back stencil
operations are independent groups). Existing command-buffer, submit, slow-state
and foreign-graphics invalidation clears it together with the other draw state.
The original draw key, static pipeline mode, shaders, resource accesses, draws
and pipeline lifetime remain unchanged.

Offline production-code fixtures passed: all 64 existing depth/mode combinations,
1,000 varied draws compared against fresh emissions, repeated-state suppression,
single-face stencil changes, reset/re-emission, GPL/key regressions and zero-width
viewport restoration. The synthetic 1,000-draw differential sequence emitted 417
commands instead of 10,000, not a measured FPS result.
Evidence: `v552/build/ai-hooks/dynamic-test-2504b177/` and
`viewport-test-894efc9c/`. This is a command-count reduction, not measured FPS or a
fix for pipeline-compilation stalls. Isolated rebuild evidence is under
`dynamic-state-memo-20261220-110304/`; all 27 translation units compiled/linked,
all 54 source/header and both shared/private generated hashes match. Candidate
SHA256 `8e741e97021a300f5cef0b85280f241d4d3768fa6175ed39c8c6631fcb2eb22c`.
Prior candidate/reflection binary untouched. Gameplay requires fresh approval.

# Fragment-library coverage reuse — 2026-12-20

Manual run `v552/build/ai-hooks/playtest-fragment-reuse-20261220-185714/`
closed normally, independently confirmed with no game/driver processes remaining.
User feedback: **“smoother, yes”** for the Octo menu transition and correct visuals.
This is not a controlled comparison or independent visual verification.
Inkopolis report interval: 385 threshold-selected submissions, 291 pipeline
creations / 1,135.5 ms, no evictions; worst submission 746.9 ms includes 540.0 ms
pipeline creation and 3.7 ms fence wait. Compilation hitches therefore remain.
Octo report interval has no NSUB samples in the appended log, not proof of zero
work or no hitch. Phase logging was already saturated. User markers are not
exact visual frame boundaries. Final log SHA256
`012aece3f58af889be8600ca299b7a895c98289a8ead36f3e204764e473bfaa7`;
all 55 source hashes/candidate and four immutable marker hashes verified.
Seven known geometry-stage rejections remain separate. Validation was OFF;
Vulkan correctness validation and gamewide stutter-free behavior are not proven.
`RESULT.json` preserves evidence; no automatic relaunch.

The supported graphics-pipeline-library path uses dynamic rendering, one sample,
and no sample shading. It previously included multisample state in both fragment
shader and output library keys, duplicating fragment compilation for coverage
changes. The fragment library now omits this state entirely; the output library
keeps the original `alphaToCoverageEnable` and other coverage fields.

This follows the current [Vulkan pipeline specification](https://docs.vulkan.org/spec/latest/chapters/pipelines.html):
“Fragment Shader State” requires multisample state when sample shading is enabled
or `renderPass` is non-null. Omitting it also matters for VUID
`VkGraphicsPipelineCreateInfo-pLibraries-06635`, which otherwise requires identical
multisample state in fragment and output libraries. Unsupported sample shading,
multisampling and legacy render passes remain on the monolithic fallback path.
No output coverage, shader code, pipeline layout or draw order is relaxed.

`test-dynamic-pipelines.py` production/mock-driver checks passed at
`v552/build/ai-hooks/dynamic-test-c86eee3c/`: coverage toggles create only a new
output library, not a new fragment library, in static and dynamic modes. Existing
dynamic-state equivalence, mode isolation, failure ownership and phase timing
checks also pass. This is not GPU validation or measured stutter improvement.

Evidence/build directory:
`v552/build/ai-hooks/shader-library-reuse-20261220-130216/`.
The isolated rebuild succeeded: 27 translation units, all 55 source/header hashes
and both shared/private generated module hashes independently verified. Candidate
SHA256 `bb617fcef1c05f1b7ca29d0af614acbf4bbd312f2ed54ee6296abdfb014405c8`.
Runtime sources/status/tracked diff were unchanged during build; original 756
object size/mtime assertion passed (not all contents hashed). Prelink free RAM
6,906,756 KiB under the standing build-only waiver, no conflicting processes.
Prior candidates remain intact. Viewport regression also passed at
`viewport-test-500660f1/`. No new GPU validation or measured speedup; do not launch
without fresh approval. Launch RAM protections are unchanged.
The saved module pack has 1,810 variants and 1,810 distinct code hashes; no
speculative shader-code interning was implemented.

# Learned module-word reuse — offline follow-up, 2026-12-21

The ordinary runtime read the prepared pack but never recorded misses; its
writer was preparation-only. A separate opt-in `NX_MODULE_VARIANTS_LEARN=1`
path now learns exact transformed words without replacing that original pack.
It requires `NX_MODULE_VARIANTS=1`, retains at most 64 MiB / 1,024 entries and
saves `module-variants-learned-v1.pack` only at normal close under the GPU lock.
Full transformation/compatibility keys remain unchanged. Invalid packs and
failed replacements preserve prior bytes; capacity limits retain normal
transformations. Offline replay stays read-only. No draws or shader work are
approximated; native Vulkan modules still need creation each process.

`test-module-learning.py` exercises the actual owner and pack reader with real
Windows file operations, in-process/fresh-process hits, exact compatibility
misses, corruption, capacity, atomic replacement failure and disabled modes.
Latest passing fixture: `module-learning-test-8082cf3d`. Build evidence:
`v552/build/ai-hooks/module-learning-20261221-014122/` (in progress).
This is not measured game-speed improvement. First-use misses still transform;
why the older prepared pack had zero exact-key matches remains unresolved.
Fresh approved population/verification and reuse runs are required.

