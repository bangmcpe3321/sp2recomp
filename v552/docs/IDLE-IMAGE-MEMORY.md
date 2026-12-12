# Idle renderer memory cleanup — local follow-up to v1.0.5

Pool finalization already drops descriptor image owners, synthetic targets and
recorded commands. This change addresses empty backing allocations and transfer
scratch that can remain after that cleanup, rather than destroying live images.

- The 128 MiB image-allocation reuse cache releases entries unused for ten
  seconds. Each maintenance call releases up to a soft 16 MiB slice; a larger
  indivisible allocation is released alone. Active allocations remain untouched.
- The synchronous paging/restore context and asynchronous spill context release
  their idle mapped transfer buffers after ten seconds. Each can grow to 64 MiB.
  Cleanup runs only with no pending spill image, after the GPU fence and disk
  worker have relinquished the borrowed readback buffer. No new GPU wait is added.
- Recent reuse remains cached. Preserved disk-backed image contents and live
  texture ownership are unchanged. Logs report the bytes released by each path.

These pools can retain up to 256 MiB in aggregate under their current limits.
That is allocation capacity, not a measured reduction in process private RAM;
driver accounting, actual pool sizes and workload determine the observed saving.
This does not establish the source of the remaining multi-GiB overhead or fix
the invalid Yaz0 input report. No stage transition is inferred from a timer.

## Offline validation

`python3 tools/tests/windows/test-image-idle-memory.py` from `v552/` compiles the
production allocation cache and paging cleanup methods with fake allocations.
ASan/UBSan checks cover idle reclamation, active/recent ownership, clock rollback,
the soft release slice, reuse refreshing the idle age and exactly-once unmapping
and resource destruction. The existing cache ownership/pressure/device-loss and
8,000-allocation churn fixture also passed against the changed production header.
All three changed Windows native units and the combined native executable built.

Gameplay, actual before/after memory savings and frame-time effects are untested.
The local installed executable is backed up before replacement. No release is
published by this follow-up.
