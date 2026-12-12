# Heavy-stage FPS investigation — local v1.0.6

The local Windows v1.0.6 integration now enables streaming copies for fresh
upload payloads of at least 64 KiB, with exact byte bounds, original zero padding
and CPU/GPU ordering retained. The known renderer cache candidate is enabled;
GPU-generated draws, parallel copying, upload position hints and alternate
uniform/storage experiments remain disabled. Existing quality, language, input,
memory and dynamic-resolution choices still apply. Maintainers can compare the
ordinary copy path using `--stream-uploads=0`; the default is enabled.

On the Ryzen 5 5600H / RTX 3060 Laptop test PC, the same-executable Far-out
Station comparison recorded 54.9 FPS on versus 50.9 off for pipeline-free
1,000-1,499-draw samples, with median intervals 17.7 versus 19.1 ms. Manual
routes vary; this supports the local candidate rather than a universal gain or
sustained 60-FPS claim. AMD Radeon gameplay remains untested. Prepared shader
compatibility is unchanged. This integration is in release preparation and remains unreleased.

Under **Game Settings → Display → Graphics preset**, Enhanced preserves the
existing 2580x1080 and LOD/mipmap/16x-filtering mods. Performance disables those
two mods and uses the original game's sizing and filtering. It does not change
the aspect ratio, FSR, memory preset, controls or dynamic-resolution setting.
Restart to compare presets in the same stage with the same camera and output
size. No FPS gain is established until that comparison is measured.

The unsafe 720p/900p target-size override remains removed. Performance uses the
original getter path rather than changing only its dimensions. Neither preset
enables asynchronous/pipelined submissions.

Under **Diagnostics → Renderer recording**:

- **Timing** (default): record successful presentation intervals, requested
  presentation interval, pipeline build counts/cost, host replay/encode/fence
  times and draw counts. Keep at most **16,384 intervals**, under 2 MiB of sample
  storage. No per-frame file writes or new GPU timestamp queries. Existing coarse
  host timing totals are logged every 60 presentation attempts.
- **Off**: no frame recorder and no detailed CPU categories.
- **Detailed**: the same recording plus the existing sampled CPU-category scopes
  on every eighth frame. Use for short investigations; it can perturb timings.

Close normally to write `recompdata/logs/performance-frames.csv`. The next gameplay
launch retains one previous recording as `performance-frames.csv.prev`. Read-only
integration checks and shader-only preparation do not rotate it. A crash can
lose the in-memory recording; coarse host timing lines in `game.log` may remain.
When full, the recorder retains recent intervals in chronological order.

The capture includes loading, menus, focus changes and cutscenes. It is not an
automatic stage detector. Host fence waiting is not a GPU execution measurement,
and CPU/GPU overlap prevents adding these numbers into a complete frame budget.
An interval-2 scene must not be judged as a 60 FPS workload.

For maintainers with Python, `v552/tools/analyze-frame-times.py <capture.csv>`
reports average FPS from elapsed intervals, p95/p99 frame times, spikes, host
costs and 300-interval windows. `--start-frame` and `--end-frame` select the
gameplay range; select it using the recorded frames and actual test context.

Graphics presets and recording do not change the shader compiler/cache format
or prepared-shader compatibility identity. Normal Play keeps using the existing
completion record. This remains local and unpublished.


The local helper also enables tighter source-start bounds for upload-cache
invalidations. A fixed 64-KiB metadata table can avoid scanning unrelated entries;
collisions and stale entries widen the original exact scan conservatively.
Source-write and upload epochs, exact erasure and overflow/unknown fallback are
preserved. In a same-executable manual comparison, comparable-draw samples
averaged 52.2 FPS on vs 51.1 off; route variation prevents a controlled gain claim.

Keep streaming copies at **64 KiB**: the paired threshold test recorded 52.4 FPS
at 64 KiB vs 50.1 at 16 KiB. Page-based uniform write epochs remain excluded:
their AC-powered same-executable test recorded 54.0 FPS on vs 55.2 off. These
separate pairs contain different scene/shader/upload work and must not be added
into a cumulative FPS estimate. The existing validated cache behavior is retained;
there is no sustained-60-FPS claim. AMD Radeon gameplay remains untested.

## Reusing unchanged uniform data

The Windows helper enables CPU upload revalidation. A small uniform update can
otherwise cause a fresh 64 KiB copy. After the CPU writes the data, the renderer
compares the affected payload against the existing snapshot. It checks up to
4 KiB per write and keeps the usual synchronization and ring lifetime rules.
Changed spans, GPU-written ranges and spans beyond the budget use the previous
invalidation path.

In two manual Far-out Station runs using the same executable, frames with
1,000–1,499 draws and no pipeline builds averaged 56.4 FPS with reuse and
54.7 FPS without it. Weighting both runs by the same draw-count distribution
gave 17.80 ms versus 18.10 ms per frame. The camera paths differed, and long
stalls occurred in both runs. These measurements do not establish a steady
60 FPS or guarantee a particular gain on other systems.

## Stage exit cleanup

The Windows helper enables `NX_KEPT_STORAGE_PAGES=1`. An 8 KiB bitset records
the 64 KiB pages where retained command lists start. A page collision or a
stale bit can trigger an extra scan. Possible matches, large spans and
overflowing ranges still use the original address check. Each full scan
rebuilds the bitset while holding the command list lock.

One Far-out Station return per setting released 1,121 pools in a two-draw
frame with no pipeline builds. With the filter on, command cleanup took
9.5 ms compared with 88.1 ms off. The entire frame took 368.8 ms on and
451.6 ms off. Image retirement still took roughly 87 ms in both cases.
These timings measure a transition. The two gameplay routes differed, so
they do not establish a sustained frame rate improvement.

## Image allocation retirement

Normal Play enables `NX_RETIRE_SLICES` and `NX_RETIRE_SIZE_PRIORITY`.
After bulk image destruction, up to 1,024 unbound allocations can briefly
remain in the existing 128 MiB cache. This requires a reported device
allocation limit of at least 65,536. When byte pressure occurs during bulk
retirement, replacing a larger idle allocation with a smaller one preserves
more entries within the same budget. Maintenance sheds up to two excess
entries per call until the usual 128-entry limit is restored. Allocation
failure retains immediate draining and retry.

Two Far-out Station returns measured 6.4 and 11.0 ms in image retirement.
The original cache in the same executable measured 97.1 ms. The full exit
still includes guest processing and command cleanup. The control and repeat
both stabilized around 60 FPS in the hub after three seconds, and both had
initial loading hitches. Heavy gameplay remained variable. These measurements
establish a cleanup improvement without establishing a sustained FPS gain.
