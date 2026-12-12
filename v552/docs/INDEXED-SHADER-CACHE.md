# Indexed shader storage — local v1.0.6

The pre-title loader installs thousands of prepared shaders. Previously it
opened each stage's SPIR-V and resource record separately, repeatedly checking
their parent paths. A sampled loading thread on the development HDD spent
138 of 161 samples in file read/open calls while the loading picture kept
rendering. The run eventually reached the menu; it was not a confirmed deadlock.

After shader preparation completes, the helper consolidates the validated
stages into `recompdata/cache/spirv/prepared-v1.pack`. A visible, cancellable
**Consolidating shader cache** step runs once for each completed preparation.
This can take several minutes on an HDD. It copies existing shaders without
recompiling them. The original individual cache remains as a fallback, so the
pack needs additional disk space approximately equal to its SPIR-V contents
(about 2 GiB for the development cache).

Ordinary Play checks a small pack receipt tied to the existing preparation
receipt and file stamps. It does not scan every shader again. Verify / Repair
rewrites the preparation index and rebuilds the derived pack. Shader/compiler
compatibility is unchanged by this storage update; language/input changes do
not require shader recompilation.

The runtime maps the pack read-only and brings pages into memory on demand.
It does not copy the complete pack into private RAM.
On Windows, consumed payload pages are released from the process working set
after copying; their immutable file backing remains available to the OS cache.
Sorted, bounded index records and per-entry checksums protect the reads; existing SPIR-V reflection
and stage checks still run. Missing/unusable entries use the original cache.
Memory limits, cache caps and dynamic-resolution settings are unchanged.

For an already prepared local installation, `sp2recomp-helper.exe
--pack-shaders-only --data=<absolute recompdata folder>` consolidates the cache
without launching gameplay or running shader compilation. Normal Play performs
the same consolidation automatically when needed. Cancellation does not
publish a partial pack or start gameplay.

This reduces repeated file opens, but assets, hashing, reflection and Vulkan
pipeline creation still take time. A controlled cold/warm HDD gameplay startup
comparison is required before claiming a measured loading-time improvement.
