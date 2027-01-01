# Rival AI observation — USA v5.5.2

Offline-opponent scope: reuse this existing Octoling AI, not a custom controller.
The same-PC backend's actor/scene prerequisites and remaining work are tracked in
[OFFLINE-BOTS.md](OFFLINE-BOTS.md). Observation probes are not spawning support.

Status: latest decision playtest closed normally with **60 events**,
confirming FastOcta Offense early-return, Search-request and controller-action-
gate branch entry. AttackTarget/Escape branch sites were not observed.
Octa Standby/Offense update probes remain unobserved. Named callback mapping is
checked offline; full transition completion and actor identities remain
unverified. No behavior
changes. Reflections are paused. No LAN bots, adaptive difficulty,
learning, movement overrides, or save changes are implemented.

## Evidence and scope

### Action-gate follow-up — linked, awaiting approved playtest

`011DFBF4` rejects when the first kind lookup is zero, controller byte `+0xec9`
is set, predicate `011D5714` fails, or both candidate lookups fail. Kind 10 adds
a float comparison against current-image constant **45.0**. The original
AArch64 `b.le` accepts unordered/NaN as well as values below/equal; preserve that
behavior rather than replacing it with a host-language `<=` expression.
These numeric fields/predicates are not established weapon or distance APIs.

Accepted path `011DFC84` tail-calls `011D46B0(controller, 0)`, which sets bytes
`+0xeec/+0xec8`, clears word `+0xecc`, and calls `011CC7E0` on controller `+0x910`.
That callee sets a linked flag and clears several fields including a nested flag.
This is controller-state mutation, not verified movement or shooting execution.

New `test-ai-action-gate.py` executes the exact SHA-guarded gate and both original
reset functions with synthetic memory and prerequisite stubs. Original/patched
versions pass enabled/disabled observation, rejection/fallback paths, threshold
and NaN boundaries, direct-call mode-bit semantics, full-array write comparisons
and callee-saved register/stack checks. Evidence:
`v552/build/ai-hooks/action-gate-test-525c0a5e/`. Patch/default-off/concurrency
regression `test-e47b5147/` and existing Offense `offense-test-cb22f8ff/` pass.

Three once/site probes cover `011DFBF4` entry, `011DFC74` rejection return and
`011DFC84` accepted tail; all original instructions remain and no guest memory
is read by a probe. This does not prove reset completion or per-actor causality.
Source is **linked** in
`v552/build/ai-hooks/action-gate-retry-20261217-235203/candidate/sp2-v552-ai-observe.exe`,
SHA256 `8dfe628ca2ea5a993722778c22e24cdc0510246c6a203aac2596be0f01a980df`.
Both private modules compiled; pre-link Windows free RAM 8,450,808 KiB (8.06 GiB),
no conflicts or waiver. Independent verification checks candidate, all three
sources, both shared/private generated modules and unchanged paused reflection
binary; original object size/mtime checks passed, not all objects hashed.
Post-link `action-gate-test-dc2ae288/` passes original/patched observation off/on.
No gameplay began; fresh approval is required to observe the new gate probes.
Historical first attempt `action-gate-20261217-231731/` stopped at startup with
7,112,932 KiB (6.78 GiB), below the retained 7 GiB gate.
Guarded retry `action-gate-retry-20261217-234544/` also stopped at startup:
6,125,448 KiB (5.84 GiB) free, no conflicting processes; no compile/link/gameplay.

Latest offline decision follow-up:
`v552/build/ai-hooks/decision-map-20261217-230103/mapping.json` verifies the
exact live FastOcta Offense body `011DEFE4`, current-image constants and named
request IDs. Its local branches can return early, request AttackTarget (2),
Escape (6), Search (5), or tail-call controller-action gate `011DFBF4`.
That gate can itself return without issuing an action. Sensor/weapon field
meanings, visibility guarantees and actual movement/shooting remain unverified.
Do not label the numeric metric as health, ink or distance without further proof.

Five additional once/site branch-entry probes at `011DF07C`, `011DF178`,
`011DF1D0`, `011DF1D8`, `011DF1FC` record the existing owner register only.
They remain default-off and within the shared 256-event cap; all original
instructions and guest state are retained. `test-ai-offense.py` compiles the
exact original and patched Offense bodies with real CPU helpers, synthetic
memory and stubbed callees. Both pass observation off/on across early returns,
all request/action-gate paths, strict thresholds, NaN, counter mechanics and
stack/register checks. Enabled probes report each of the five branches and
function entry once. Evidence: `v552/build/ai-hooks/offense-test-60ac973e/`.
This is a local branch-mechanics proof, not live sensor or action correctness.
Patch/default-off/thread/module regression passes at
`v552/build/ai-hooks/test-6e7b31c8/`.
The isolated two-module build compiled and linked successfully; pre-link free
RAM 8,066,716 KiB (7.69 GiB), no conflicts or waiver. Candidate:
`v552/build/ai-hooks/decision-map-20261217-230103/candidate/sp2-v552-ai-observe.exe`,
SHA256 `af445e2a45483e3fb663e4707616866950c47e56fdac97a2bfc03a2fccd456d9`.
The parent `verification.json` checks all source/shared/private generated hashes,
unchanged build/test sources and git status/tracked diff during build, previous
AI/reflection binaries and original-object size/mtime assertions. No full byte
hash audit of original objects. The subsequently approved manual run
`v552/build/ai-hooks/playtest-decision-20261217-230847/` closed normally after
user `done`: no game/driver processes and final log `window closed` verified.
Final log SHA256
`a45c2b5c06064b7001e8da13a5585e84101fbfbf7a55c7b1882b6b7fca651cdd`.
Its 60 events include `011DF07C`, `011DF1D8`, and `011DF1FC` once each;
AttackTarget/Escape sites remain unobserved. The immutable ready snapshot had
43 events and only the action-gate branch, so final coverage is broader.
These probes confirm branch entry, not completion of requests/actions or stable
actor identity. Seven async shader stage/header mismatches remain separate.
Candidate/source hashes and paused reflection binary remain unchanged.
`OBSERVATION-RESULT.json` preserves closure and counts. Next: offline tracing
of the action gate; fresh approval required for any new gameplay.

Latest offline update-route follow-up:
`v552/build/ai-hooks/update-route-20261217-222440/mapping.json` verifies current
image pointers and exact generated bodies. The controller constructor builds
separate common-plan (`+0x880/+0x888`) and Fast-plan (`+0x938/+0x940`) collections;
this does not establish which plan receives updates. The common Octa route is
`011E074C`, virtual slot `+0x58`, `011E3904`, then `019F86C0`. FastOcta
`011DFAC4` conditionally calls `019F86C0`. FastOcta Offense ID 1 registers
`011DEFDC` / `011DEFE4` as enter/update callbacks. Conditional gate semantics
and actual runtime selection remain unverified.

Five additional exact-body-guarded once/site probes cover those three route
functions and two FastOcta Offense callbacks. Eleven once/site probes now share
the existing 256-event process cap; no guest memory access or decision changes.
Regression `v552/build/ai-hooks/test-6b10a93a/` passes both modules' instruction
preservation, malformed patch rejection, default-off and cross-thread/module
logging bounds. At this build checkpoint the new probes were untested. The isolated two-module
build linked successfully with 7,692,748 KiB (7.34 GiB) free at the unchanged
pre-link guard, no conflicts or waiver. Candidate:
`v552/build/ai-hooks/update-route-20261217-222440/candidate/sp2-v552-ai-observe.exe`,
SHA256 `aafa74d5b9906f7dac343ffd8333d0ef3b565d5511ea594e08a6cdd86a084f06`.
The parent `verification.json` independently checks candidate, all three source
fingerprints, both shared/private generated hashes, unchanged pre-build source
hashes/git status and unchanged previous AI/reflection candidates. Original
object size/mtime checks passed, not all byte hashes. The subsequently approved
run `v552/build/ai-hooks/playtest-update-route-20261217-223623/` closed normally:
no remaining game/driver process, final log confirms `window closed`, and
candidate/source hashes remain unchanged. Final log SHA256
`6dd9d4ff9cf2876a3a47cea85c43de6790bd390773badf95f42b994f910204f0`.
Of 57 events, new sites `011DFAC4`, `011DEFDC` and `011DEFE4` confirm FastOcta
update-route and Offense enter/update execution; the ready snapshot records
all three with opaque owner `50708e7dd8`. FastOcta Standby update also executes.
Common Octa `011E074C` / `011E3904` and `011E07A4` / `011E09BC` remain
unobserved. This is entry coverage, not callback completion or stable actor
identity. Seven async shader stage/header mismatches remain separate. Immutable
ready log and `OBSERVATION-RESULT.json` preserve provenance. Continue tracing
the live FastOcta Offense decisions offline; no behavior change or automatic
relaunch, and any new test needs fresh approval.

The historical `RivalSquadController` / `RivalMgr` names in
`D:\nintendo\re-work\inventory.txt` are semantic references, **not v5.5.2
addresses**. Current inputs are verified against main build ID
`592c7051a4e620563d0296096d8f0ac500000000000000000000000000000000`
and NSO SHA256
`fa0d9738e319a1fb02280118e243e007394651515a18fb6d3cd0d40af312916d`.

Current generated `main_01196ED4` registers seven named Fast-plan states through
`main_019F83D0`: standby, offense, outwit, paint, search, escape, hidden. The
following routines `011971A4`, `01197270`, `011973F8`, `011974C8`, `011975A8`,
`011976C8`, `011977F0` issue requests through `main_019F8578`. The dispatcher
stores the requested ID and invokes callbacks; **a request log does not prove a
completed transition**. These routines are anchored in current generated
`code_363.cpp`; exact original body hashes are enforced by
`v552/patch_ai_observe.py`. Controller movement/shooting ABIs and the mapping
from every callback to a named state remain unverified.

The user identified the tested route as **Octo Expansion, Far Out Station,
humanoid Octolings**. Current-image ADRP/ADD anchors locate separate Octa state
registration in `code_369.cpp`: `main_011DB73C` registers 16 FastOcta labels,
`main_011DEC0C` registers 8 FastOcta labels, and `main_011E0440` registers 7 Octa
labels. Exact-body-guarded constructor entry probes and adjacent request wrappers
`main_011DDB24`, `main_011DFB08`, `main_011E0780` now extend coverage. Wrappers
adjust the opaque register owner to the dispatcher subobject before requesting
`main_019F8578`; neither value is a durable actor ID. All original instructions
remain intact. Static anchors do not prove which variant Far Out Station uses.
Evidence: `v552/build/ai-hooks/octa-map-20261217-195448/mapping.json`.

`NX_AI_OBSERVE=1` enables at most 256 process-wide events. Other values leave
logging disabled. Each event records the verified function site, an opaque
register value (`owner`), and a requested numeric ID, or
`ffffffffffffffff` for entry. No guest pointer is dereferenced, no guest CPU
register is changed, and no game/save memory is written by the probe. Opaque
addresses are not durable actor identities. Logging is bounded and thread-safe,
but enabled logging has overhead; do not use it as a performance baseline.

The patcher rejects changed function bodies and partial/duplicate/moved patches,
is idempotent, and retains every original generated instruction. Normal
`v552/generate.py` / `v552/build.py` apply the guarded patch. The isolated
builder instead patches private copies and **does not modify shared generated
code, original objects, or the reflection candidate**.

## Offline check and isolated build

Windows, from the checkout:

```powershell
python -B v552/tools/tests/windows/test-ai-observe.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

The check validates real original bodies, instruction preservation, malformed
patch rejection, and concurrent logging/default-off behavior. It runs a host
mock, not guest AI.

2026-12-17 successful retry evidence:
`v552/build/ai-hooks/retry-20261217-180307/{build.log,verification.json}`.
Immediate pre-link Windows free RAM was **7,969,616 KiB (7.60 GiB)**, above the
unchanged 7 GiB guard. No RAM waiver was needed or applied. Candidate:
`v552/build/ai-hooks/retry-20261217-180307/candidate/sp2-v552-ai-observe.exe`,
SHA256 `626c22a719e4236e2ece7d61ce42a44c800a7326fcdf31fb4d49f277a33c8e7d`.
All three source fingerprints, original/shared generated code and private
patched code hashes match. Original object size/mtime and reflection candidate
are unchanged. Regression output: `v552/build/ai-hooks/test-a44beb99/` (pass).
At that build checkpoint gameplay had not launched. The earlier compile-only RAM-blocked attempt remains
preserved in `v552/build/ai-hooks/observe-20261217-175516/`.

WSL build (use a new output directory each time):

```sh
python3 -B experiments/lan/build-ai-observe.py --generated /home/hexa/sp2port-v552/gen/main --exefs /path/to/verified/extract/exefs --output /path/to/new/private/output
```

The isolated executable uses the existing non-RT LAN/kernel-fallback response
graph, replacing only `code_363.o`. It preserves runtime-memory and Discord
objects in the historical Fast-only build. The current Octa extension replaces
both `code_363.o` and `code_369.o`, preserves runtime-memory and Discord
objects, uses serial O1 compilation and a one-thread staged link, and requires
at least 7 GiB Windows physical RAM free immediately before linking. It never
launches gameplay. Output `BUILD.json` records hashes and the unvalidated state.

## First playtest — ask the user when a candidate is ready

The first observation-OFF run `v552/build/ai-hooks/playtest-off-20261217-194222/`
closed normally; independent inspection found no game/driver process. Zero
observation events, reflections off. User reported severe stutter: native
pipeline creation consumed 17,923.2 ms of an 18,436.4 ms submit at frame 826,
and 209.6 ms of 246.1 ms at frame 5726. A driver cache was loaded but did not
cover all combinations; normal close checkpointed 4,558 confirmed combinations.
Preserve that private warmed cache for follow-up. Seven stage/header shader
translation failures and absent individual `spirv/results.tsv` need separate
investigation; their contribution to measured stalls is not established.
`BASELINE-RESULT.json` owns timings and closure evidence. The observation-ON run
subsequently launched with a verified copy of this warmed cache:
`v552/build/ai-hooks/playtest-on-20261217-194904/`. It closed normally with no
remaining game/driver process and **zero events** in the final log, SHA256
`3e03eab2a237820a0bfd97f43b34ab9e2b80b5b098f8118b46c38d05c7fe12b9`.
The stage/enemy identity above is user-reported, not independently resolved from
runtime. `OBSERVATION-RESULT.json` preserves closure and coverage limitations.
Zero Fast-plan events motivate Octa-specific coverage, not an AI absence claim.

Octa extension build: `v552/build/ai-hooks/octa-map-20261217-195448/candidate/`,
candidate SHA256 `eb5362dae4bc7be701af334599fd7da7978ce7b783ef8ad9afbd9cae2a802eb0`.
Both isolated modules compiled and linked with 7,653,660 KiB free at the normal
pre-link gate. Shared generated code/original objects/reflection candidate are
preserved. Offline regression `v552/build/ai-hooks/test-a8bb9153/` checks both
modules, exact instruction preservation, rejection paths, and a shared 256-event
cap across two translation units and eight threads. The subsequently approved
run `v552/build/ai-hooks/playtest-octa-20261217-205754/` closed normally, with no
remaining game/driver process. Final log has 56 events: 24 constructor entries,
16 wrapper entries and 16 requests. `011E0780` requested ID 0 six times and ID 1
four times; `011DFB08` requested ID 0 six times. `011DDB24` was not observed.
Offline registration tracing now maps `011E0780` IDs 0/1 to
`RivalPlanIdOcta::cStandby` / `cOffense`, and `011DFB08` ID 0 to
`RivalPlanIdFastOcta::cStandby`. Constructors `011E0440` / `011DEC0C` pass
those IDs and current-image string labels to `019F83D0`; the wrappers adjust
the owner by `0x1598` / `0x80` to the corresponding dispatcher. This maps
registered request names, not completed transitions or the callbacks' effects.
`OBSERVATION-RESULT.json` owns closure and final log provenance; the immutable
ready snapshot preserves the earlier 40-event observation. Seven shader
stage/header mismatches remain. This is live path coverage, not behavior
improvement, completed-transition or LAN-bot proof. Fresh approval is required
for another launch; continue callback identities and update-path mapping offline
first. The name mapping itself required no behavior modification or new build.

## Callback observation follow-up

Current-image registration, vtables and generated-body checks map Octa Standby
enter/update to `011E079C` / `011E07A4`, Octa Offense enter/update to
`011E09B8` / `011E09BC`, and FastOcta Standby enter/update to
`011DEF28` / `011DEF2C`. The common request dispatcher `019F8578` invokes
exit/enter adapters; update dispatcher `019F86C0` invokes the update adapter.
Static update routes pass through `011E074C` / `011E3904` and `011DFAC4`.
Evidence: `v552/build/ai-hooks/callback-map-20261217-211021/mapping.json`.
These checks do not establish complete callback effects or stable actor identity.

Six exact-body-guarded entry probes now use `ai_observe_callback<site>`: at most
one event per callback site per process, still within the shared 256-event cap.
This avoids per-frame logging; it is not per-actor tracing. No guest memory is
read/written and no original instruction is removed. Offline regression
`v552/build/ai-hooks/test-8625208a/` passes both module guards, default-off
behavior, the shared event cap, and once/site behavior across two translation
units and eight threads. Callback execution remains unverified until a fresh,
explicitly approved live test at this source checkpoint. The subsequently
approved result below supplies partial live coverage. Reflection work remains paused.

Linked callback candidate:
`v552/build/ai-hooks/callback-map-20261217-211021/candidate/sp2-v552-ai-observe.exe`,
SHA256 `e582b5baa66d28372b446fe28d20ab4c775e5fc0300aa22c0db59d9faaa8f2a5`.
Two private modules compiled and linked with 8,933,596 KiB free at the unchanged
7 GiB gate. `verification.json` checks candidate, all three source hashes, both
shared/private generated hashes, and unchanged prior AI/reflection candidates.
Original objects retain their size/mtime (not independently all byte-hashed).
No gameplay was launched by the builder. The subsequently approved run
`v552/build/ai-hooks/playtest-callback-20261217-221801/` closed normally with
no remaining game/driver process. Final log SHA256
`8e165c432faa53a5d633d7061a8937254c37e5edfa54d8bfa45b6c40edb5adb7`.
Of 86 events, four once/site callback probes fired: `011E079C`, `011E09B8`,
`011DEF28`, `011DEF2C`. Event 44 requests Octa Offense (ID 1), followed by
event 45 entering `011E09B8` with the matching owner. This verifies entry
execution, not callback completion or behavior improvement. `011E07A4` and
`011E09BC` remain unobserved; inspect actual update dispatch/selection offline
before attributing their absence. Seven async shader stage/header failures
remain separate. Immutable ready/engagement snapshots and
`OBSERVATION-RESULT.json` retain evidence. No controlled performance comparison,
automatic input/shutdown or new launch approval. Reflections remain paused.

Use an isolated save and a known single-player stage with existing enemy
Octolings; keep reflections off. Run the same candidate with observation off
and then on. Confirm normal enemy activity and collect the bounded `AI observe:`
lines. No automatic gameplay, input, shutdown, or LAN match. A stage may use a
different plan or the Octa variant, so zero events is a coverage result, not
proof that the game lacks AI. Do not change behavior until the live path and
callback identities are established. Parameter hash names, player ownership,
and LAN synchronization remain separate investigations.
