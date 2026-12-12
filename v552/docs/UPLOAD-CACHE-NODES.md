# Upload-cache node allocation — local v1.0.6

The focused 720p/FSR diagnostic on 7 December closed normally at roughly 6 GiB
private RAM. Across 743 sampled frames in the 99 profiling groups with at least
20 ms of exclusive host time, upload reuse/copy averaged 6.02 ms out of 24.76 ms
total. Some groups reached 9–10 ms. These are instrumented host times, including
measurement/lock overhead, rather than GPU execution timestamps or clean FPS.

The upload cache's ordered map allocated and freed individual bookkeeping nodes
through the system heap. A new fixed node resource supplies up to 4,096 small
nodes in constant time, reuses nodes after invalidation, and resets only after
the per-submit map is cleared. Its fixed metadata is approximately 520 KiB.
Overflow, oversized and unusually aligned allocations use the normal allocator
and are returned normally. No GPU upload bytes live in this pool. Source ranges,
ordered lookups, reuse decisions, padding, alignment, invalidation, upload-ring
capacity, writebacks and generation/reset behavior retain their original policy.

A generic standard-library pool was rejected after a large Windows benchmark
regression and was never installed. The fixed resource's node-heavy Windows
microbenchmark measured median 98.47 ms baseline versus 84.26 ms pooled for
960,000 requests per pass, about 14% lower elapsed time in that synthetic workload.
This is not renderer or gameplay performance evidence; real FPS benefit remains
unmeasured and this small change does not establish a steady 60 FPS.

The actual production cache is compared with the exact pre-change source by
`tools/tests/windows/test-upload-node-pool.py`. Tests check bytes, returned
offsets, alignment, zero tails, invalidations, front collisions, reset during
allocation, mixed-update fuzzing and no-reuse mode. The resource also exercises
slot exhaustion, slot reuse and oversized/aligned fallback. ASan/UBSan and Windows
fixtures pass. Shader compatibility, rendering profiles, controls, physics timing
and memory guards are unchanged. This build remains local and unpublished.
