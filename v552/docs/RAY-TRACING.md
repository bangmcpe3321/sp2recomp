# Ray-traced reflections development

Updated 2026-12-14. This is local v1.0.7 research, not a released game effect.
There is no player Ray Tracing toggle. An opt-in live static-floor adapter ran
in one isolated gameplay session and closed normally. Hardware rays find
geometry; reflected color comes from the current pre-HUD scene image.
This is a hybrid prototype, with incomplete geometry/material coverage and no
offscreen radiance.

The requested gamewide implementation is tracked in
[Gamewide reflections](GAMEWIDE-REFLECTIONS.md). A newer local diagnostic uses
semantic geometry recognition and captures bounded read-only texture inputs.
It still lacks independent offscreen material shading and a gamewide pass hook.

## Implemented and tested

- Optional Vulkan ray queries, acceleration structures and buffer device address.
  `NX_RAY_QUERY=1` requests these device features. Off or unsupported hardware
  retains raster rendering. This flag alone does not change game lighting.
- Owned triangle snapshots; BLAS and TLAS construction; compute rays from
  world-space surface positions, normals and incoming view directions. Geometry
  can be replaced within preallocated capacity after all earlier GPU uses retire.
- Closest reflected hit, primitive/instance identity, distance and barycentrics.
  Alpha-cutout, ink material shading, animation/deformation and multi-bounce
  lighting are not implemented by this backend.
- A 64 MiB Vulkan allocation limit, 65,536 triangle and sample limits, checked
  input ranges and finite values. Callers must retire their command fence before
  reading results, reusing sample storage or destroying scene resources.
- On the RTX 3060 Laptop GPU, 18,446 reflected rays matched a separate CPU
  triangle reference, including misses, near/far surfaces and oblique/back-facing
  normals. Four scene lifetimes used at most 5,250,560 allocated bytes and
  produced zero Vulkan validation errors. This is not gameplay performance.
- Twenty device-policy cases cover Off, missing extensions/features, and the
  minimal enabled feature chain. The modified Windows renderer unit compiles.
- A GPU color compositor projects reflected hits into the supplied scene image;
  a third camera-to-hit ray rejects occluded color lookups. Linear-space blending
  preserves alpha and zero-strength source bytes. All 1,728 synthetic color
  pixels matched an independent CPU reference within one channel code value.
  Seven invalid camera/grid cases were rejected before dispatch.
- Color uses separate encoded-sRGB RGBA8 UNORM source and RGBA8 storage output.
  Crop coordinates use whole pixels; dimensions are at most 16,384 and output is
  at most 230,400 pixels (640×360); raw sample/hit SSBO tests retain their separate
  65,536-sample cap. Integer center mapping avoids downsampling rounding just
  below source-texel boundaries. Caller-owned images are outside the backend
  allocation cap and must remain valid until their command fence completes.
- The current mask selects horizontal faces. Ink/material classification,
  roughness/denoising and offscreen radiance are not implemented.
- The live overlay uses linear RGB10A2 scene color and an RGBA32F reflection
  layer. Full-resolution blending preserves target detail and alpha; unmatched
  pixels remain untouched. A per-pixel horizontal-plane depth check rejects
  foreground geometry. Source-texel raster depth also rejects reflected color
  hidden by geometry absent from the static acceleration structure.
- 13,824 synthetic RGB10A2 overlay pixels and 864 reflection-layer samples passed
  independent CPU references, including exact untouched texels, foreground
  rejection, alpha preservation and changed geometry in reused AS allocations.
  Vulkan validation reported zero errors. A fenced non-precise occlusion query
  reports overlay sample passage; it is not an FPS or visual-correctness result.
- Reflection reconstruction now combines four neighboring samples with bilinear
  weights and independent floor-height/depth tests. It never interpolates the
  height/invalid sentinel channel. Missing neighbors reduce reflection opacity,
  avoiding a hard block boundary. The closest visible floor-height group is
  selected before color filtering, preventing blending between separate levels
  even with compressed normalized depth. The original scene color stays sharp.
- Tests cover empty layers, foreground occlusion, a height step, small projection
  near planes, exact untouched texels and partial reflection coverage. A 640×360
  GPU layer dispatch and reconstruction also passed; its image/camera allocations
  used 3,932,352 bytes. Explicit layer allocation is capped at 4 MiB and combined
  reflection allocations still must fit 64 MiB. No temporal accumulation or
  material roughness model is implemented, so filtering does not restore missing
  fine details or establish freedom from shimmer.

## Opt-in live experiment

`NX_RAY_QUERY=1 NX_RT_REFLECTIONS=1` enables the local experiment. Normal launches
leave it Off. It currently supports the synchronous renderer, including its
chunked-submit mode; asynchronous/pipelined modes keep raster rendering.

The latest adapter recognizes a verified model/view/projection dependency
contract instead of a vertex hash whitelist. Fragment coverage and native alpha/
blend/stencil state must also permit opaque geometry. It consumes the renderer's actual
copied vertex/index/uniform inputs before descriptor binding compacts their
metadata. GPU-written inputs and unsupported layouts are excluded. No guest or
upload-ring pointers are retained. Frame changes clear CPU geometry and camera;
unchanged world geometry reuses the existing AS. Changed geometry rebuilds into
reserved buffers without recreating pipelines or accumulating scene resources.
Any exhausted scene budget or unrecognized camera/format/boundary skips the effect.

The verified insertion boundary is the captured postprocess-to-UI transition.
It requires the preceding postprocess and current UI targets to resolve to the
same image, a matching 16:9 camera and a full-size D32 depth image. The current
implementation defaults to a 320×180 layer, then blends it into the original RGB10A2
target at 15% strength before UI rendering. It does not replace the scene with a
low-resolution image. Explicit AS/buffer/image allocations are checked against a
combined 64 MiB limit. Driver-managed pipeline/query memory is outside this count.
Previous submit fences retire before reuse; close waits before releasing resources.

`NX_RT_QUALITY=balanced` selects up to 640×360 (half the target dimensions),
doubling reflection detail in each direction at 1280×720 and tracing four times
as many rays as Low. Both modes use the same depth-aware reconstruction. Low
remains the default; Balanced gameplay cost and quality await a fresh test.
The diagnostic launcher exposes `-ReflectionQuality low|balanced` and records
the selected mode in its prepared-run receipt.

CPU transform reuse is implemented and offline-tested after that first run. It
is included in the new smoothing test build. It retains owned source/model/
index snapshots and transformed meshes within an 8 MiB entry-allocation budget
and 256-entry limit, plus small bounded metadata. Hashes and guest identities
only filter candidates: all source vertices, decoded indices and model bytes
must match before reuse. Camera data updates independently each frame. Changed
inputs fall back to normal transforms. LRU eviction and close release snapshots;
no guest/upload-ring pointers or extra GPU resources are retained by this cache.
`NX_RT_GEOMETRY_CACHE=0` disables reuse for comparison in a rebuilt runtime.

6,400 cached/uncached draw comparisons passed, including camera, model, vertex
and index changes, cache pressure and release. The latest private capture's
32,867 distinct supported triangles matched the separate extraction exactly.
In three paired offline runs of 250 repeated 152-draw scene assemblies, median
CPU time changed from 4.325 ms to 1.601 ms per scene, with matching checksums.
The warmed cache retained 6,643,664 entry bytes. This tests repeated captured CPU
assembly only; background system load is uncontrolled and gameplay FPS is not
established by the result.

The revised runtime records assembly CPU time, AS rebuild/reuse counts,
consecutive reflection-stage present intervals and sampled private commit,
working set and system-free RAM. Present measurements include pause/camera
variation and are not simulation FPS or a controlled A/B comparison. Memory is
sampled every 60 applied frames and may miss spikes. These metrics await a run
with the rebuilt executable.

The launch helper's `-Reflections -RunName <new-name> -PrepareOnly` prepares this
mode without starting gameplay. A fresh, approved optimization run is still
needed to verify performance, stage changes and RAM. Other shader/material
families, animated objects and all-stage coverage are not established as supported.

Run `python v552/tools/tests/windows/test-ray-query.py` with the game closed,
WSL LLVM-MinGW, and the Vulkan SDK installed. The test uses no game data and
creates only offscreen synthetic reflection images. It requires the explicit
Khronos validation layer and isolates third-party implicit layers in its child
process. No system Vulkan configuration is changed.

## Scene capture and remaining work

`NX_RT_SCENE_CAPTURE_DIR=<absolute private directory>` enables a one-frame CPU
input capture. Creating `capture.request` in that directory requests the next
observed draw frame. It records up to 2,048 draw metadata entries and retains
at most 16 MiB of shader, shader-constant and buffer payload with exact-content
deduplication. Unmapped and GPU-written CPU ranges are skipped. Shader words,
bounded vertex/index/uniform bytes and draw layouts are saved on normal close.
The material diagnostic separately retains up to 16 MiB of read-only texture
bytes (2 MiB per texture, 128 identities), with layout, binding and sampler
metadata. These are first-observed CPU source snapshots, not verified GPU inputs.
A matching presented image uses the renderer's existing fenced readback.
These captures contain private game data and must remain outside version control.

CPU source snapshots are diagnostic candidates, not a verified replay of all
GPU inputs. The capture deliberately records `world_geometry_verified=false`.
Static model/view/projection reconstruction now matches the captured vertex
SPIR-V on 456 sampled vertices, but this does not establish complete geometry or
CPU/GPU input coherence. Normal/material interpretation, deformed meshes,
broader shader/material coverage and live gameplay validation still need work.

The completed pre-UI diagnostic records non-owning cached-image identities, formats and
dimensions for targets and texture bindings. At the shader transition observed
in the previous capture, it can copy two candidate color surfaces before UI
drawing, each limited to 1920×1080, through existing fenced snapshot handling.
Both were saved to the private capture directory and inspected: they are aliases
of the same linear RGB10A2 1280×720 scene image and contain no HUD at that moment.
The final presented frame contains the HUD. These shader hashes do not establish
UI semantics for every other stage. No recurring readback is enabled.

The latest capture contains 603 draws. The C++ live geometry adapter reproduced
all 28,742 distinct supported triangles exactly against the separately extracted
scene, with 11 malformed-input/camera/budget/reset checks. A production buffer
builder fixture passed 26,308 checks in both reuse modes with identical output
digests; RT recognition forces complete copied-binding metadata and rejects reads
after descriptor binding. This is not live GPU-input coherence validation.

## First isolated live run

The first live-reflections run applied the pass on 7,485 frames, with no reported
reflection error or memory-guard exit, then closed normally and released fenced
resources. Explicit reflection GPU allocations were 15,682,304 bytes. The saved
frame shows fence reflections on ink while Agent 8 and the HUD remain intact in
that view. That frame does not establish visual quality for every view or stage.

All 13 periodically logged AS decisions reported rebuilding; these are samples,
not a count of every frame's AS decision. The last replay windows report roughly
16–18 ms CPU preparation and 4.3–4.5 ms fence time. These are partial renderer
timings and do not establish total FPS, RT-only overhead or an A/B improvement.
Overall FPS and private-commit peaks were not recorded in this run. A memory
leak has not been excluded by this short test.

## Private captured-stage result

The completed material capture contains 717 draws, including 482 color-writing
draws. Supported static extraction produced 33,372 distinct triangles. The GPU
traced 16,384 camera/reflection rays; 130 sampled rays matched the independent
CPU reference. Maximum reflected-distance error was 0.01747 game units within a
scale-aware bound for this large scene. Skinned, alpha-cutout, missing/truncated
and unsupported geometry remains excluded.

The matching 1920×1080 image was cropped to the actual 1280×720 scene and
composited on the GPU at 320×180. Across zero/partial/full-strength outputs,
1,362 sampled color pixels matched the CPU reference within one channel code
value. All 172,800 output samples preserved source alpha, and every zero-strength
pixel preserved its source bytes. Backend allocations were 9,260,992 bytes, with
zero Vulkan validation errors. The source contains HUD pixels; this is an
offscreen hybrid shading prototype, not a finished game effect or an FPS test.

```powershell
python v552/tools/tests/windows/test-reflection-capture.py
python v552/tools/tests/windows/test-reflection-geometry.py <private-frame-directory>
python v552/tools/analyze-reflection-scene.py <private-frame-directory>
python v552/tools/tests/windows/test-captured-reflections.py <private-static-scene-directory> --color <matching-private-present.ppm>
```

The approved diagnostic launcher is
`experiments/lan/launch-ray-query-capture.ps1`. It uses a separately linked
executable, verified isolated save copies and preserved default display/memory
limits. It never schedules automatic input or an automatic shutdown.
`-PrepareOnly` prepares without starting gameplay. Each actual launch needs a
fresh user approval and new run directory. The launcher requires 7 GiB free at
launch, retains the 10 GiB private cap and 2 GiB system-free floor, and keeps
dynamic resolution and ultrawide Off. Installed executables are not overwritten.

References: [Khronos ray query example](https://docs.vulkan.org/samples/latest/samples/extensions/ray_queries/README.html)
and [Vulkan ray tracing guide](https://docs.vulkan.org/guide/latest/extensions/ray_tracing.html).
