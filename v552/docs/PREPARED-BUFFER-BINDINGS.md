# Earlier reuse of read-only graphics buffer bindings — local v1.0.6

`build_sets` normally prepares each buffer input and constructs its descriptor
writes before the existing descriptor-set cache can find an identical set. The
new bounded snapshot can reuse already resolved sets 0/1 and their dynamic offsets
for consecutive unchanged vertex/fragment bindings in the same submit. It avoids
the buffer builder and that portion of descriptor hashing; final Vulkan binding
and draw commands still execute.

The snapshot owns scalar metadata and descriptor handles, not guest byte copies,
scratch pointers, images or GPU allocations. Fixed Windows x64 storage is
**12,856 bytes**, independent of stage count, play time and number of draws.

## Admission and invalidation

Binding commands increase a revision only when uniform/storage ranges, program
or viewport actually change. This includes deferred uniform/storage binds.
After a changed revision/layout, the next draw follows the original builder
without constructing a speculative source key. Stable bindings can then populate
one snapshot. This avoids repeated admission work on a stream of changing binds.

Every candidate checks the upload epoch, submit generation, replay mark, resource
incarnation epoch, program/layout identity, command buffer, descriptor layouts,
dynamic-binding mask, viewport bits and binding revision. Shader identities,
binding locations/types/sources, constant-data pointer/size and fresh guest uniform
source resolutions are compared in declaration order. Uniform size and indexed
zero-padding requirements are included. Driver constants depend only on the
tracked storage-binding state for these graphics stages; support constants depend
on viewport bits. Their immutable host blocks remain valid until submit reset.

Compute/non-vertex-fragment shaders, storage buffers, storage images, pending
GPU-written ranges, invalid/null sources, excessive binding counts, disabled dedup
or set caching, uniform probes and slow-path experiments use the original builder.
Host support/driver-constant scratch fallback rejects publication. A ring reset,
upload invalidation, inline update, compute/counter operation or nested list
boundary changes the existing upload epoch. Submit setup explicitly clears the
snapshot. A changed epoch/resource during texture preparation prevents keeping
the result for another draw.

Texture gathering, readiness, restore/uploads, views, layouts, feedback, clears
and image-set descriptor resolution run for every draw. The image layout is still
corrected after `begin_rendering`, before descriptor-set resolution and binding.
Sets 2/3 are never restored from this snapshot.

The internal native bisect switch `NX_BUFFER_BINDING_REUSE=0` disables the shortcut.
The portable helper intentionally clears inherited `NX_*` experiments, so setting
it in an external shell does not override a normal portable launch.

## Validation before performance comparison

The existing helper option `--descriptor-memo=validate` also makes this candidate
execute the entire buffer builder, then compare actual final buffer sets and
dynamic offsets after texture/layout processing. It records candidates, checks,
mismatches, ineligible/unstable cases and fixed storage at normal close. An output
mismatch rejects the snapshot; the original builder's current outputs are used.
Research mode never takes the buffer skip path.

The next approved gameplay run should use validation in a heavy area. A following
approved run with validation Off is needed to measure actual performance. Neither
the offline checks nor a zero mismatch count establishes a universal FPS gain.

## Offline results

- The actual production buffer builder, set resolver and final binder are
  extracted into a no-GPU differential fixture. Reuse On, Off and Validate produce
  the same descriptor-referenced byte/image-layout digest across 1,938 draws and
  **25,407 checks per mode**, on Windows and under Clang ASan/UBSan.
- Cases include changed bindings, fresh GPU-address mappings, invalid addresses,
  upload invalidation, submit/list/resource changes, dynamic padding/offsets,
  texture view/layout changes, storage/compute exclusions, support/constant block
  capacity overflow and validation mismatch rejection. No-dedup and no-set-cache
  modes match the same digest. The fixture also verifies production direct and
  deferred binding commands use the revision helper.
- Existing extracted uniform-upload/dedup checks pass (52,166) and support-block
  byte/cap/reset checks pass (9,250). Both changed native translation units compile
  and link into the Windows game.
- Seven alternating Windows samples of 200,000 full synthetic builder/binder
  draws: stable inputs **38.782 → 25.246 ms** median, one changed bind per four
  draws **40.606 → 38.882 ms**, changing every draw **43.410 → 43.647 ms**. The
  fixture simplifies resource lookup and device behavior. These timings are
  isolated CPU work, not gameplay FPS predictions; miss overhead remains possible.

Evidence: `D:\nintendo\sp2-buffer-bindings-20261208\validation.json` and the
production-extraction fixture in `tools/tests/windows/test-prepared-buffer-bindings.py`.
The prior gameplay run and its 49.8 FPS interval-1 average tested the earlier
uniform/texture lookup hints, not this new snapshot. No new gameplay has run.

Shader/compiler compatibility is unchanged. Keep prepared shader receipts and
the indexed pack. This change is local v1.0.6; nothing pushed or published.

## Subsequent local gameplay

The approved validation run completed 473,122 comparisons with zero mismatches
and a 5.87 GB reported private-memory peak. The following normal run exercised
529,793 reuse candidates and averaged 52.44 FPS in interval-1 sections, versus
49.79 FPS in the preceding normal capture. The 1000–1499-draw group measured
51.47 FPS and 16.19 ms host replay, versus 49.40 FPS and 16.94 ms before.
These captures differ in workload and length, so they show a promising observed
comparison rather than a controlled causal gain. No explicit visual-artifact
report was supplied. The early 3.229-second loading gap remains unexplained.

The next local step adds [immutable upload hints](IMMUTABLE-UPLOAD-HINTS.md) for
support/driver/shader constants even when the larger prepared-set key changes,
plus bounded loading diagnostics. It requires its own gameplay measurement.
