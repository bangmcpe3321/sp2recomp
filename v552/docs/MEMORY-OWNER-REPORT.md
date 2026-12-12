# Memory owner report — local investigation after v1.0.5

The last gameplay log peaked at 6.60 GiB of process private commit, including
3.14 GiB committed in the guest heap. The difference is not automatically wasted
memory: module mappings, native allocations, graphics driver memory, stacks and
other allocations can contribute. Owner measurements are needed before eviction.

The portable helper accepts `--memory-report=1` for a diagnostic run. It forwards
`NX_MEMORY_REPORT=1` and leaves shader compatibility unchanged. Reporting is off
by default. The local test manifest enables it in `start.args`; remove that
argument to return to normal logging. No game launch is performed by installation.

While rendering, the report runs no more than once per 30 seconds and records:

- Command recording arrays, deduplicated across active and kept CmdList owners,
  and separately the packed command payload. Shared texture metadata and lists
  retained exclusively by in-flight submits are excluded.
- Cached CPU SPIR-V and constant-buffer capacity, including retired shader records.
  Reflection metadata, queued translations and native driver shader allocations
  are excluded.
- Native image allocation bytes and idle reusable allocation bytes.
- Paging transfer-buffer capacity and the upload-ring capacity.
- Time spent collecting the sample. Busy command/shader locks are skipped.

These are partial category measurements, not a complete allocation profiler.
GPU allocation bytes may overlap driver commit already counted in process private
RAM. Do not add these categories to the process total or label the remainder a
leak. Existing memory-guard samples separately report guest/process commit.

All changed native units and the combined Windows executable built. The helper
passed 91 synthetic startup checks, including diagnostic-option forwarding,
default-off behavior, invalid-option rejection and shader-cache reuse when
enabling diagnostics/changing language. Idle-memory ASan/UBSan checks still pass.

For the next gameplay sample, play through two stages and a return/transition,
then close normally. Compare the owner reports with the memory-guard samples
before choosing the next reclamation change. Any effect of sampling on frame
timing must be checked using the reported sample cost. No further memory saving
or gameplay result is claimed by adding these diagnostics.
