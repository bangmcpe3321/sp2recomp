# Native 720p profile and DLSS research — local v1.0.6

**Display → Internal rendering → 720p handheld (experimental)** selects the
game's own handheld profile. Operation mode, performance mode and the default
display dimensions all agree on handheld/1280x720. The game's existing crop and
presentation path select the rendered region. The original docked/window-size
getter remains unchanged; this does not restore the removed getter-only patch.
The forced 2580x1080 patch is disabled for this profile. Filtering, FSR, output
window/fullscreen size, aspect and dynamic-resolution settings stay independent.
Native docked remains the default. Changes require restarting the game.

The helper accepts `--render-mode=native` or `--render-mode=handheld`. The old
`--render-resolution` arguments remain ignored. Dynamic resolution defaults OFF.
The profile does not change presentation intervals, clocks, simulation step sizes
or frame caps. Prepared shaders and the indexed cache remain compatible.

For a first visual test, select handheld 720p with a 1920x1080 output and FSR 1,
then check the full picture, HUD edges, aiming, pause menus, a heavy stage and its
outro. Compare the same scene/camera with Native using timing recording. Game
assets and some intermediate targets can keep their original sizes. A lower
profile does not guarantee an FPS gain when CPU processing limits the frame.
Gameplay verification remains pending; an approved run is required.

## Temporal inputs

**Diagnostics → Temporal input inventory → Record (research)** enables
`--temporal-audit=1`. Close normally to save `recompdata/logs/temporal-inputs.csv`.
The next recorded gameplay run preserves one previous file as `.csv.prev`.
The recorder samples one presented frame in every 120 and keeps at most 2,048
distinct recent image/view uses in memory, with the latest representative shader
and pass relationship for each. It writes only on close. It inspects descriptors already present after
successful graphics draws; it does not create images, retain GPU image owners,
perform GPU readbacks or alter command buffers. Off is the default. Recording
can add CPU overhead, so disable it for comparable FPS benchmarks.

The inventory records color/depth attachments and sampled images, logical and
native dimensions, view levels/layers/formats, viewport, depth state, shader
hashes, draw/frame ranges and pass relationships. RG floating-point textures are
only format candidates. **No motion vector is marked verified.** Depth encoding
is also unverified. Compute write provenance and actual pixel values are outside
this metadata capture; existing frame/readback tools may be needed afterward.

The first gameplay capture on 7 December confirmed a 1280x720 crop and FSR to
1536x864, and the user confirmed the full picture/HUD and normal gameplay speed.
FPS was still slow. That initial diagnostic implementation churned its index
(20,530,599 evictions), so its timing is unsuitable as a clean benchmark and its
missing native metadata cannot establish absent motion vectors. The corrected
recorder groups stable image identities, samples sparsely, and observes native
descriptor-cache ownership without allocation, restoration or LRU updates.
Its fixed collector still needs a new gameplay capture. Use diagnostics Off for
a clean FPS comparison. The first capture's largest stall was 8.65 seconds at
frame 3450, including 8.17 seconds creating 266 Vulkan pipelines. Prepared shader
coverage is separate from warm driver-pipeline coverage.

DLSS is not implemented. Its remaining requirements are to identify/generate
correct object and camera motion vectors, main-scene depth, projection jitter,
exposure and reset signals, and a color image before the HUD/post effects that
must remain at output resolution. Validate these in camera movement, ink,
particles, animated actors and scene transitions before integrating the NVIDIA
SDK. The current FSR 1 pass scales the composed frame and does not provide those
temporal inputs. Neither ray tracing nor frame generation is added here.

## 120 FPS and gameplay speed

Raising the frame cap is not a timing fix. True 120 FPS requires separating the
fixed-rate gameplay update from rendering and interpolating render state between
simulation ticks, including animation and camera motion. Frame generation is
another presentation option, while gameplay/input updates retain their original
rate. Both need further engine work; this change preserves the existing timing.
