# Full input recording and replay

Status: offline round-trip checks pass; isolated candidate **linked**. First live
recording parsed successfully; first replay **diverged**. User accepts it for
rough smoke testing only, not deterministic routes or performance comparisons.
Both runs closed normally with no active game/driver processes. Candidate:
`v552/build/ai-hooks/full-input-20261218-112616/candidate/sp2-v552-ai-observe.exe`,
SHA256 `1c4ff0c50ab88c6d959859def7ca56b4018c1ec44c95c4a15afadac5b6650f64`.
Four translation units compiled and linked with 7,727,808 KiB (7.37 GiB) free
immediately before link, no conflicts or waiver. Parent `verification.json`
checks six source hashes, both shared/private generated modules and candidate;
previous AI/reflection binaries and original object size/mtime are preserved.

Live evidence:
`v552/build/ai-hooks/playtest-recording-20261218-113830/RECORDING-RESULT.json`
records 7,875 pad polls, both sticks, 220,508 bytes, neutral final input and 76
AI events. Sensor 0 returned no samples in 7,875 polls. Tape SHA256
`53ae7f56c39ca20eb82712cada6da54c557ee6acd81fa210b60a6523b7b316dc`.
`playtest-replay-20261218-114311/REPLAY-RESULT.json` preserves user-reported
divergence despite identical tape/candidate and restored starting save; 64 AI
events, no replay-complete message before normal close. Full tape consumption
is unverified. Root cause of divergence is not established. No automatic retry.

## Use

Set exactly one of these before starting the game:

- `NX_INPUT_RECORD=<new absolute path>/route.nxi` records input. `1` uses
  `<NX_DATA_ROOT>/input_record.nxi`. Existing files are never overwritten.
- `NX_INPUT_REPLAY=<absolute path>/route.nxi` replaces live input with a recording.
- Leave both unset for ordinary controls.

Use isolated saves. Preserve a copy of the **starting** save, candidate hash and
configuration alongside each recording. Replay must start from that original
save, not the save written when recording finished. Use the same input and
motion-control settings. Do not combine either mode with `NX_INPUT_SCRIPT`,
`NX_INPUT`, `NX_ZLZR_HOLD` or `NX_STICK_SEEK`; conflicting modes are rejected.

For the first AI test route, use **Motion Controls off** in the game's settings
and `NX_MOUSE_GYRO=0`. Mouse movement then drives the right stick; the physical
controller's right stick also works. The environment variable alone does not
disable a physical controller's gyro. Start with the same save/settings for both
runs, or include the settings change in the recorded menu navigation.

Recording starts at the first input poll, including title/menu navigation. All
buttons (including stick clicks and D-pad), both signed analog sticks, and the
guest-facing six-axis response bytes are retained. Release controls before
closing normally. Each response is flushed immediately; a partial final record
is rejected rather than guessed during replay. Do not reuse a recording path.

At pad EOF replay supplies neutral input and logs completion; it never closes
the game. Motion EOF returns no new samples. Live pad/gyro values do not replace
recorded values. The player can still close the window normally.

## Coverage and limits

- Binary format `NXINP002`; little-endian pad records and exact six-axis payloads.
  This replaces the old lossy `NX_INPUT_RECORD` text output. Existing inline
  `NX_INPUT_SCRIPT="seconds:button:hold;..."` scripts remain supported unchanged
  when recording/replay is disabled; `NX_INPUT_REPLAY` does not read those files.
- One pad cursor and one cursor per sensor preserve each stream's **poll order**,
  not wall-clock timing. Shader stalls do not directly skip recorded input.
- This is not a simulation-frame lock, cross-thread scheduling replay or a
  deterministic-gameplay guarantee. Different polling frequency or interleaving
  can move pad and gyro out of alignment. Enemy decisions, random seeds and
  asynchronous game state are not recorded. Starting-state/candidate/config
  identity and reaching the expected AI events must be checked in a live test.
- Motion request capacity must match its recorded request; mismatch is an error.
  Both sensors retain up to 16 returned samples per poll, including empty polls.
- Tapes are bounded to 64 MiB and one million total polls. Invalid format,
  truncated records, out-of-range sticks, nonfinite motion, conflicting modes,
  open/write/flush failures and bound exhaustion are reported as errors. Files
  are not silently overwritten or truncated to fit.
- Per-poll disk flushes can add recording overhead. Do not treat a recording run
  as an unbiased performance benchmark.

## Offline proof and next live check

`python -B v552/tools/tests/windows/test-input-tape.py` compiles the actual
recorder implementation and tests full-state pad/motion round-trip, independent
stream ordering, neutral EOF, capacity mismatch, legacy additive scripts,
default-off behavior, non-overwrite and malformed/oversized/nonfinite rejection.
Latest evidence: `v552/build/ai-hooks/input-test-355e3581/`. It uses synthetic
input and does not establish live HID integration or route reproducibility.

Build an isolated AI-observation candidate with
`experiments/lan/build-ai-observe.py --input-tape` plus its normal generated,
exefs and new output-directory arguments. This replaces only the two private AI
generated objects and the HID/recorder objects in the preserved original link
graph. The normal memory/process link guards remain active.

After successful link and explicit launch approval: record title/menu navigation
and one short Far Out Station engagement, close normally, inspect the tape and
AI events, then separately approve replay from the original isolated save.
No automatic launch, input injection, shutdown or LAN testing is authorized by
building this candidate. Reflections remain paused.
