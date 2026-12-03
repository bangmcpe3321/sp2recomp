# What to do: investigate the Yaz0 crash

Handoff for the next developer, prepared 2026-12-04.

Follow-up: the partner has implemented filesystem correlation/hardening and a
snapshot-based Yaz0 guard with bounded capture and version-checked hooks. Three
review findings were corrected and the revised offline hook and Windows guard
suites pass. See `PARTNER_REVIEW.md`. Full executable integration and gameplay
remain pending; the original crash trigger is not yet confirmed.

Repository: https://github.com/bangmcpe3321/sp2recomp

Current published source: `efe04b18b083c5fdfa9c2b1a84779599e653b516` (v1.0.3).
The reports below concern **v1.0.2**. A fix for this crash has not been established
in v1.0.3. Do not mark either issue fixed based on the startup/mouse changes.

## Reports

- https://github.com/bangmcpe3321/sp2recomp/issues/9
  Access violation after 116 seconds.
- https://github.com/bangmcpe3321/sp2recomp/issues/10
  Access violation after 258 seconds; Windows 11, GTX 1080.

Both contain matching stack/register data. Treat them as the same reported
signature; the matching data alone does not establish two independent reproductions.
Exit `-1073741819` / exception `c0000005` is the reported failure.

## What has been established

Symbolizing the reported address against the v1.0.2 native build maps it to
`main_01AA9E5C`, the game's Yaz0 decompression routine. Its caller is
`main_01AA7FA0`, called by `main_019F742C` in asset loading.

| Evidence | Value |
| --- | --- |
| Reported host location | `sp2.exe+1590a0a74` |
| Failing instruction at image VA `0x1590a0a74` | `movb %r12b, (%r13)` |
| Corresponding guest byte store | `main+1aa9ec8` |
| Guest return address | `main+1aa8024` |
| Expected decompressed bytes | `0x23ba4` = 146,340 |
| Caller allocation size, rounded | `0x23bc0` = 146,368 |
| Output start inferred from saved caller register | `0x501caca900` |
| Faulting destination | `0x50c9400000` |
| Destination advancement | `0xac935700` = 2,895,337,216 bytes |
| Remaining-byte counter at fault | `0x536ee4a1` |

The registers are consistent with a runaway copy after unsigned counter wrap:
`(0x23ba4 - 0xac935700 - 3) mod 2^32 == 0x536ee4a1`.
The three-byte difference matches the pending backreference-copy work at the
fault. The decoder subtracts a complete run from the remaining count and tests
for equality to zero, without rejecting a run larger than the remaining output.
This identifies the failure mechanism; it does **not** establish why the stream
or decoder state became invalid in the reported run.

## Local checks already completed

Examined 3,966 local `.szs`, `.sarc`, and `.pack` file headers. Two Yaz0 files
had the reported decompressed size:

- `Map/Fld_ShakeupTutorial1_Cop.szs`
- `Map/Fld_ShakeupTutorial2_Cop.szs`

Each local compressed file is 42,425 bytes. Both pass a bounded reference
decoder. The exact generated `main_01AA9E5C` body was also compiled into a small
isolated Windows fixture: both outputs match the reference byte-for-byte, and
the canaries after their output buffers remain intact.

These are **candidate files based on size**, not confirmed failing assets.
Their successful local tests do not prove the reporter's copies or in-memory
buffers are identical. Corrupt input, a short read, lifetime/concurrent mutation,
or some other runtime state error still needs investigation.

## Next work, in order

1. Add a targeted diagnostic at the Yaz0 wrapper/decoder entry. Record the
   originating asset path, source pointer and actual compressed length, output
   pointer and allocated capacity, Yaz0 header, and a hash of the compressed
   bytes. Correlate file reads with the compressed buffer rather than assuming
   the two local size matches identify the file.
2. Capture the compressed bytes on an affected run before the first invalid
   operation. Keep captures local/private: they contain game data. Bound capture
   size and count so diagnostics cannot cause another memory/storage problem.
3. Detect truncated input, invalid backreference distances, and run lengths
   exceeding the remaining output or allocation. Stop before the invalid write
   with a useful diagnostic. Do not clamp output and claim successful loading;
   that could turn this crash into silent asset corruption.
4. Replay the captured stream offline through a bounded reference decoder and
   the actual translated decoder. If the input is valid but results differ,
   compare the original ARM instructions/emitter behavior on that same input.
   If the stream is already invalid, trace its file read, extraction, ownership,
   and changes between loading and decompression.
5. Fix the demonstrated cause, then test valid streams, truncated streams,
   invalid distances, final-run overflow, and destination canaries. Confirm the
   affected loading path on a new explicitly requested gameplay test before
   claiming resolution. Keep the issue open until that evidence exists.

## Code and local evidence

- `v552/runtime/src/hle_fs.cpp`: `ReadFile`, `ReadFileOut`, and `read_at` are
  relevant to tracing reads and checking short-read behavior; no causal defect
  in those functions has been demonstrated yet.
- `v552/recomp/emit.py`, `emit_int.py`, and
  `v552/runtime/include/nx/cpu.h`: instruction emission, memory access, and flags.
- Private generated code on this workstation:
  `/home/hexa/sp2port-v552/gen/main/code_553.cpp` contains the decoder/wrapper;
  `code_539.cpp` contains `main_019F742C`. Generated game code is not shipped in
  the public source repository. Avoid editing generated output as the only fix.
- Local evidence directory: `D:\nintendo\sp2-issue-crash-20261204`.
  `diagnosis.json`, `asset-check.json`, `check-assets.py`, and `test-decoder.py`
  describe the analysis and fixture. The directory also contains private
  generated code/output, so do not publish the whole directory.

## Working constraints

Use local code inspection and targeted offline fixtures. The user explicitly
requested avoiding Daybreak; no Daybreak/security scans were used in this
investigation. Obtain a new launch request before starting gameplay, and do not
build while the user is playing: a previous concurrent build likely contributed
to a low-RAM shutdown. Preserve saves, controls, dynamic resolution OFF,
ultrawide OFF, the 10 GiB private-memory guard, and the 2 GiB free-RAM floor.

This investigation changed no runtime source or installed game files and did
not launch gameplay. This handoff is not a claim that the crash is fixed.
