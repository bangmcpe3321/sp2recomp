# Same-PC offline opponents — USA v5.5.2

Status: integration work, **not playable bot matches**. User selected a same-PC
offline backend and explicitly requested existing Octo AI instead of a new bot
controller. Reuse the game's Octoling enemies, actor creation and original AI.
The user confirmed **humanoid enemy Octolings**, not tentacle-shaped Octarians
or playable Octoling characters.
No external server, LAN host or Nintendo connectivity/authentication emulation is
requested. Enemy actors are not automatically multiplayer player slots.

## Existing behavior to reuse

### F9 supported-arena highlight — input-update correction awaiting test

Stage025833 closed normally without FATAL/CRASH, but F9 failed even with the
actual CQ-80 map open. Original save and all842 original/private DLC files stayed
unchanged. The old hook targeted visibility refresh `main_012D0F38`; its heartbeat
could expire while the map stayed open. That function is now left unchanged.
The corrected hook targets SHA-pinned input-update `main_012D0BE8`. Other hidden
or competing owners cannot clear the active request, and stale requests are
discarded before dispatch. Original availability and confirmation gates remain.

The fixture passes96 original lookup/availability/select-event cases, competing
owners, stale requests and entry through the actual patched input-update body
(stopped at its first external call). This does not prove live UI behavior.
New candidate `candidate-offline-octo-selector-update/sp2-v552-offline-octo.exe`
SHA256 `a8c727068ffe6d353d643f40ae6e23959e5557e733fe2c4c7a2b6173fdddfb90`
is linked; stage031602 is prepared, not launched. Renderer/cache/LAN objects and
shared generated sources are unchanged. Fresh approval is required to test F9 in
the original CQ-80 map. No completion or replay prerequisite needs repeating.

### Historical F9 implementation — first test failed; correction above

F9 posts a request while the original Octo mission map is open. Its original
update thread consumes the request, looks up Far Out and Forest Battle through
the game's catalog, checks original availability and dispatches selection event0.
It highlights an available supported arena different from the current selection.
It does **not** confirm entry, spend currency, unlock stages or queue a scene.
Use the original confirmation screen and entry-cost checks to enter the mission.
This is not a standalone arena browser or a direct plaza launch.

Inactive/hidden maps, stale requests and unavailable stages are rejected. The
window thread never calls guest functions. Selection restores the full CPU state;
the original map-update body remains intact. The private patch targets only
`main_012D0F38` in the failed first candidate; the fixture passes96 combinations using unchanged catalog lookup,
availability and selection-dispatch bodies, with UI-effect boundaries as stand-ins.

```powershell
python v552/tools/tests/windows/test-offline-octo-selector.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
```

Candidate `candidate-offline-octo-selector/sp2-v552-offline-octo.exe` SHA256:
`1256082d34b4d301101f397923a2a938e0a775c2d1eb2ef490f9ebbdd5f02f15`.
Only platform window code and private generated389 were rebuilt; shared renderer,
cache, LAN objects and generated sources were preserved. Stage
`playtest-octo-20261222-025833` was launched and closed with failed highlighting. Candidate/source,
driver/shader/environment, original/copied save and both842-file DLC inventories,
independent files and containment passed verification. Fresh gameplay approval
is required. Next test needs only F9 highlighting and normal entry to one intro;
no mission completion or previously confirmed replay test is required.

### Two supported arenas — second-arena replay test closed successfully

Round tracking, the session scorecard, F8 replay and finite series now accept
`Fld_OctAmida01Hoko_OctMsn` and `Fld_OctForestBattle_OctMsn`. Select missions
through the **original mission map**, retaining unlock checks and entry costs.
This is not a standalone browser, direct plaza launch or multiplayer backend.
The overlay now says **Arena series**; replay stays in the current arena.

Before replay, the current map must match the original mission loader's stage
catalog record. Missing, unknown or mismatched stages are rejected without forcing
a scene transition. The original scene registry/queue, busy rejection, full CPU
restoration, map rollback, cancellation and failed-round retry costs remain intact.
Forest Battle uses its unmodified mission, intro, switches and respawns. Only Far
Out retains the previously tested six-linked-opponent respawn preset.

Offline checks pass both arena names, loaded-stage mismatches, 2,484 lifecycle
cases, finite targets/cancellation/concurrency, scorecard bounds, original result
writer (768 cases) and paid retry (960 cases). Platform and private units311/312/368
were rebuilt together; renderer/cache/LAN objects and shared generated sources
were not changed. The round model is2688 bytes; inherited BUILD metadata still
lists2632, with the correction recorded in PREPARED.json and VERIFIED.json.

Candidate `candidate-offline-octo-arenas/sp2-v552-offline-octo.exe` SHA-256:
`031eab38a1eb4ad68e4b94264af29a0f9316c7a66613f96d62780fe94ef7bd04`.
Stage `playtest-octo-20261222-022835` closed normally, with no FATAL/CRASH and
no remaining game/driver. The user reported **it returned**. Logs identify
`Fld_OctForestBattle_OctMsn`, successful ResultWritten/Goal, original scene queue
accepted=1 and generation2 construction. Two death/respawn callback pairs were
also observed; these do not establish unique death or kill counts. No second
completion is needed. Original save and all842 original/private DLC files stayed
unchanged; isolated save changed. RESULT.json records log SHA-256
`6a8e87c673cfc520947ba962c96c6100cc2e2e7df69a90cc8c2a043356699577`.
Approval is consumed, with no automatic retry or new gameplay approval. This
confirms second-arena tracking and explicit same-arena replay, not a standalone
match browser, multiplayer rules, kill scoring or save commit.

### Finite Far Out series — test closed; progress and cancellation user-confirmed

F6 cycles **1 / 3 / 5 clears** while no series is active. F7 starts a selected
series during the current Playing attempt, or cancels an active series. This
does not select another arena or start a mission from the plaza. Enter Far Out
Station through its original menus, with the existing humanoid Octoling AI.

Only paired successful result/Goal events advance the series. Before the target
is reached, its next round uses the already-confirmed original result-exit replay
queue, without forcing a busy scene or skipping result flow. A failed round,
rejected queue, exception, unexpected reconstruction or cancellation stops the
series; original failure/retry costs remain unchanged. F8 is unavailable while
a series is active. Cancellation is serialized with queue submission; cancelling
after an accepted request stops the series but cannot undo that queued intro.
At the selected target, no further replay is submitted. Totals are process-local.

Offline fixtures pass finite 1/3/5 targets, duplicate results, failed results,
cancellation before and after queueing, rejection/exception rollback, stale
lifetimes, concurrent F8/F7 requests, all series labels and exact buffer bounds.
Existing 1,000-result, cross-unit, original result-writer (768 cases) and paid-retry
(960 cases) regressions pass. All three round-state consumers were rebuilt:
platform code and private mission units311/312. Renderer/cache/LAN objects and
shared generated sources were preserved.

Candidate `candidate-offline-octo-series-linked/sp2-v552-offline-octo.exe` SHA-256:
`609317db0e76e5072b4c19c07d6252b5c10405b183961ebd2c1c598512874da2`.
Stage `playtest-octo-20261222-020007` closed normally with no FATAL/CRASH; no game
or driver remains. Logs show selection/start requests, one successful result/Goal,
original replay queue accepted=1, generation2 construction and a second start/stop
request. The selected target, displayed 1/3 and final cancelled state are not
independently logged. The user subsequently confirmed **1/3** and **F7 showing
the series stopped**. USER-CONFIRMATION.json preserves this report separately
from the original RESULT.json; no repeat run is needed.
Original save and all842 original/private DLC files remained unchanged; isolated
save changed. RESULT.json records log SHA-256
`85df9551bfcc2e4b4f9fdc2fa78eda5ea84c7ae3637b4eecf8340e1b5616a208`.
Approval is consumed. Finite-target completion is fixture-tested, not yet
live-tested. This remains a finite series over one original mission, **not a
standalone match browser, Turf War/4v4 backend or kill-scoring implementation**.

### Session scorecard — test closed; displayed result user-confirmed

The existing round tracker now counts clears and failures only when the observed
result writer and matching terminal callback agree. Duplicate notifications do
not score twice; interrupted attempts and result-writer-only events do not score.
Totals survive mission reconstruction and the 64-entry history ring wrapping,
but reset when the process exits. No game save or separate result file is written.
The existing overlay shows these totals plus current **death/fall and respawn
callback counts**. These are not verified distinct deaths, enemy kills, turf
scores or multiplayer wins. Replay remains the already-confirmed explicit F8 path.

Fixtures pass 1,000 alternating completed results, duplicates, wrong-owner and
unpaired/interrupted events, history rollover, buffer bounds and maximum counters.
Existing replay checks and the original result-writer (768 cases) and paid-retry
(960 cases) checks also pass. Only platform code and private mission units311/312
were rebuilt because the shared inline round-state layout changed; renderer,
cache and LAN objects were preserved.

Candidate `candidate-offline-octo-scorecard/sp2-v552-offline-octo.exe` SHA-256:
`aa6c77c9ce6651c6202f6fe88b7294540bb3d0cc6e2707dcb84e4b37793525ea`.
Stage `playtest-octo-20261222-013026` closed normally after the user reported
`closed`. Logs show one successful result writer followed by Goal/ResultReady;
no FATAL/CRASH. Processes exited, original save and all842 original/private DLC
files remained unchanged. The user subsequently confirmed the overlay showed
**1 clear / 0 fail**. USER-CONFIRMATION.json preserves this report separately
from the original RESULT.json; totals are not independently logged. No repeat
completion is required.
RESULT.json records log SHA-256
`854fcc7b91f8aa92ca9ba61f6d572b776f014e6a7ff495d31874ef33d22e5e3d`.
Approval is consumed. Standalone selection, kill scoring and save commit remain
unfinished/unverified.

### Early-armed F8 replay — live handoff confirmed; test closed

F8 can now arm replay **during the current Playing attempt** or after a successful
result. The existing overlay immediately shows **Replay ARMED: finish once, then
exit results**; successful arming enables that overlay. Ineligible or duplicate
keypresses are logged rather than silently ignored. The request remains bound to
owner/generation/attempt and acts only at the original successful result-exit.
Failure cannot replay through this path. Stale requests do not carry into a new
attempt. Queue acceptance/rejection is visible; there is no automatic retry.
A new F8 press can explicitly re-arm a rejected request.

Fixtures pass early/result arming, both successful result kinds, actual original
registry/queue acceptance, failure/stale/duplicate rejection, busy-state map
rollback, exception CPU restoration and status labels. Round UI buffer/phase
checks pass, including the replay line and oversized text. Only window code and
private `code_312.cpp` were recompiled; the generated replay patch is unchanged.
Renderer/cache/LAN objects and all earlier candidates were preserved.
Candidate `candidate-offline-octo-replay-armed/sp2-v552-offline-octo.exe` SHA-256:
`1f5c52c97b50dbca17e0c4f731f0b0bf591acdad72c1f2933f1b50b0165e3b02`.
Stage `playtest-octo-20261222-011639` closed normally without FATAL/CRASH; no game
or driver remains. The log records F8 armed, a successful result/Goal, original
scene queue **accepted=1**, and generation2 construction. The user confirmed the
same mission intro returned. Explicit replay handoff is therefore live-confirmed;
a second completion was not requested. Original save and all842 original/private
DLC files are unchanged; only the disposable save changed. Log SHA-256:
`e144b5572246530d015789dfa34198f7454b363dd55c8c877b6808f7afdecc37`.
Approval is consumed, with no automatic retry or further gameplay authorization.
Save commit and standalone match selection/scoring remain unverified/unfinished.

Completed manual check: enter Far Out Station, press F8 once **while
playing**, and confirm the ARMED line before completing it once. Exit results
normally; stop at the next intro. A second completion is not requested. This tests
replay control, not a completed standalone bot-match backend.

### Historical explicit F8 replay — candidate test closed; F8 action unverified

`offline_octo_replay.h` adds a one-shot request from the existing window's F8
handler. That earlier candidate armed only for successful `ResultReady` (kind1 or2), bound
to the exact owner, construction generation and attempt. The window thread never
calls guest code. Failed-round retries and their original costs remain unchanged.

`patch_offline_octo_replay.py` adapts only the original successful result-exit
scene request in `main_00F11E8C` at return address `F11FDC`. The original result
and exit work runs first. At that request, the adapter validates the same Far Out
Station mission, stage/catalog presence, scene registry, destination buffer and
current owner/generation/attempt. It uses the original `MissionOcta` registry
lookup and scene queue with **force=false**. Missing prerequisites use the original
exit route. A rejected queue restores the previous map buffer; exceptions restore
that buffer and the full CPU state. There is no automatic restart or retry.

The fixture executes unchanged `01980078` registry lookup and `0197FE88` scene
queue: accepted states0/3, busy rejection, missing registry, stale/foreign owners,
failed-result refusal, duplicate requests, rollback and CPU preservation pass.
Registry/state virtual services are explicit stand-ins; the complete result-exit
routine and live scene reconstruction are not verified by this fixture. The round
UI fixture also passes. These checks do not establish a committed save.

Only `platform_win.cpp` and private `code_312.cpp` were compiled over the previous
round UI candidate. Existing renderer/cache/LAN objects and earlier candidates are
unchanged. Candidate:
`candidate-offline-octo-replay/sp2-v552-offline-octo.exe`, SHA-256
`15c78fe9dd865167f6b149a5ba62d74bad8e9e8c66ef0c36348d2014bf76bdec`.
Stage `playtest-octo-20261222-010038` closed normally, with no FATAL/CRASH and no
remaining game/driver. The log records a successful first result/Goal and a
second generation's **attempt2 Progress**. No F8 replay event was captured, so
the explicit action remains unverified; the normal second attempt is not proof
of F8 acceptance. Original save and all842 original/private DLC files are unchanged;
the disposable save changed. Log SHA-256:
`9866305e9d0351ea612641a90195441ea6b8e0d98c544e50e4f4d64e5b85e919`.
Approval is consumed. Do not ask the user to complete the mission again solely
for the missing event. Standalone match selection, independent scoring and
4v4/Splatfest match rules remain unfinished; save commit is not verified.

Manual check: after a successful result is observed, press F8 once, then continue
through the original result UI. Verify the same mission starts again with its
original intro and enemies. If F8 is not acknowledged or no restart occurs, report
that result; do not force another route or repeat the key automatically.

```powershell
python v552/tools/tests/windows/test-offline-octo-replay.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

### Round status overlay — prepared; redundant visibility test cancelled

The existing FPS overlay now displays the observed mission attempt and phase using
`offline_octo_round_ui.h`. It reads the synchronized round snapshot and adds no
new timer, gameplay action or automatic restart. Result labels explicitly say
**save unverified**. Invalid/unbound snapshots show nothing. The existing overlay
must be enabled to see these lines.

`test-offline-octo-round-ui.py` passes every phase/result label, invalid states,
null/tiny/exact buffers, maximum attempt IDs and actual snapshot transitions from
construction through result and re-entry. This is not a live UI rendering test.
Only `platform_win.cpp` was recompiled in the isolated candidate; renderer/cache,
original objects and all previous candidates remain unchanged.

Candidate `candidate-offline-octo-round-ui/sp2-v552-offline-octo.exe` SHA-256:
`d70d8c952316a533d5f1fe2aa8839d581ac00c8ff69ae2d3c7895c8f2e4e12a6`.
Stage `playtest-octo-20261222-002838` has a fresh verified disposable save and an
independent DLC/preset copy. It has not launched; fresh approval and normal AC/RAM
gates remain required. The user clarified that the earlier clear/return/re-entry
flow was already completed. That manual flow is user-confirmed; a second Progress
was not captured in the earlier log. The proposed repeat test is cancelled:
overlay visibility alone does not justify repeating gameplay. The new overlay
remains live-unverified. Do not force a missing original-menu route.

```powershell
python v552/tools/tests/windows/test-offline-octo-round-ui.py
```

### In-process round tracking — one live result observed; second Progress pending

`offline_octo_rounds.h` now supplies a bounded host-side attempt state alongside
the original mission. The backend observes successful construction/destruction,
Progress, Goal, Continue/GameOver menu and retry callbacks. Result notices are
recorded only after the original result finalizer call actually returns; the
original missing-input guards still skip that notice. A result writer alone
does not finish an attempt: the matching Goal or failure-menu callback must also
return. `ResultReady` describes those observations, not a verified save commit.

Construction assigns a new generation even when the original allocator reuses
the same address. Death/respawn and repeated Progress callbacks within an active
attempt keep its ID. Original retry requests remain pending until a subsequent
Progress entry starts another attempt; normal re-entry after a result likewise
starts another ID. Interrupted instances are retained distinctly. The model has
64 history slots and uses 2,632 bytes, excluding mutex/log service bookkeeping;
logs stop at 256 events while the fixed-size state continues updating. The host
snapshot accessor copies state under the same mutex. No recurring frame hook,
network listener, guest-memory write, custom AI, fabricated result, forced
scheduler transition, currency bypass or automatic restart was added.

`patch_offline_octo_rounds.py` adapts 12 SHA-guarded original functions in private
`code_311.cpp`/`code_312.cpp` copies. It uses the existing explicit
`NX_OFFLINE_OCTO_LIFECYCLE=1` configuration and its no-LAN/isolated-data gates.
Construction/destruction track object identity independent of current map
selection; mission events/result notices additionally require the exact training
map and original scene mode. The old callback-only candidate remains preserved.

`test-offline-octo-rounds.py` passes lifetime reuse, duplicate/out-of-order events,
paired result/terminal gates, 1,000 simulated attempts, bounded history, exception
unwinding, and shared service state across compiled units. With the production
adapters enabled, it also executes the unchanged result/retry routines through
all 768/960 existing contract cases. Lookup/writer/scheduler services remain
explicit stand-ins. `test-offline-octo-menu.py` separately passes **672 cases**
executing original ContinueMenu update: timing, special-stage UI branch, context
type query, UI acceptance and original retry dispatch. The real UI/scheduler
implementations do not execute in that fixture.

```powershell
python v552/tools/tests/windows/test-offline-octo-rounds.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
python v552/tools/tests/windows/test-offline-octo-menu.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

Private candidate:
`v552/build/mods/local-delivery-20261221/candidate-offline-octo-rounds/sp2-v552-offline-octo.exe`,
SHA-256 `6089c0443a18784daa9acb3fa260de3a2c3f6f24c98df1a687dd9b02f4b04b29`.
Only private code311/code312 were compiled over the tested lifecycle candidate;
original objects, baseline binary, shared runtime/generated and input hashes
were checked unchanged. Stage `playtest-octo-20261221-221659` closed normally;
no game/driver remains and the log has no FATAL/CRASH. It recorded generation1,
attempt1 Progress, finalized kind1 result and Goal/ResultReady, then generation2
construction at the same address. No second Progress was observed. Original save
and all842 original/private DLC files are unchanged; disposable save changed.
Log SHA-256 `707f02da4cacd46e9739c4a5401ba5dbbb5a7b5b0abd65527c07626ad6a0967f`.
Approval is consumed; these callbacks do not prove a committed save.

The user confirms the earlier normal clear/return/re-entry flow was completed;
do not repeat it or the confirmed death/respawn prerequisite just for instrumentation.
The log does not independently establish a second playable attempt. Standalone
match entry, scoring, automatic replay and 4v4/Splatfest rules remain unimplemented;
the status overlay above does not replace the original mission menus/objective.

### Mission lifecycle observation — closed run captured Progress and Goal

`playtest-octo-20261221-214720` closed normally. No game/driver process remains;
the log contains no FATAL/CRASH. It records Progress entry return followed by Goal
entry return for the same mission owner. The user confirms death/respawn worked
and that they completed the stage once, without re-entering. No death/fall/respawn
callback events were emitted, so that behavior is user-confirmed rather than
independently instrumented. Re-entry remains untested. The original save, original
842-file AOC inventory and private AOC inventory are unchanged; the disposable
save changed. Log SHA-256:
`295d7de8ab1f6e53c4124074160d10cb1aa432af6cf82ccc4d4d4fb8c3212fc4`.
This is evidence of the two callback returns, not persisted result semantics or
standalone round/replay support. Approval is consumed; do not automatically relaunch.

`patch_offline_octo_lifecycle.py` adds default-off, successful-return observations
to five SHA-guarded original callbacks in a private `code_311.cpp` copy:
Progress entry `00F0B1EC`, Goal entry `00F0AD98`, death entry `00F0C198`,
fall entry `00F0C408`, and respawn entry `00F0C760`. The original callbacks,
including the goal callback's tail call, execute normally. Exceptions do not emit
a completed-callback event. No scheduler state, guest save or AI state is written
by the observer. A callback returning does not establish a committed mission
result, a new round, a respawned actor or a safe restart API.

`NX_OFFLINE_OCTO_LIFECYCLE=1` additionally requires `NX_OFFLINE_OCTO=1`, nonempty
isolated-data configuration and no LAN peer. Observation is restricted to the
existing Far Out Station mission and original scene mode 15. The mode-query
adapter restores the entire CPU context, including on exceptions. Logging uses
a fixed 256-event process journal, serialized across threads; logging failure
does not propagate into guest callbacks. There is no recurring update hook,
heap-growing event list, automatic gameplay input or automatic restart.

```powershell
python v552/tools/tests/windows/test-offline-octo-lifecycle.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

The fixture passes **2,484 original death/fall/respawn callback parity cases**,
comparing complete CPU and guest object bytes with the unmodified bodies.
It also checks bounded journal overflow, invalid configuration, missing/wrong
map/scene, nested successful returns, exception unwinding, logging failure,
concurrent event limits, exact patch scope, idempotence and tamper rejection.
Progress/Goal bodies are hash checked but their full mission graphs are not
executed by this fixture; their scope mechanics use explicit test stand-ins.

Private candidate:
`v552/build/mods/local-delivery-20261221/candidate-offline-octo-lifecycle/sp2-v552-offline-octo.exe`,
SHA-256 `228d08473a1370d3289976f80b1b743d4603495dc723b9ecf5a253f4a58b68ee`.
Only private `code_311.cpp` was compiled over the tested intro-corrected candidate.
The build verifies unchanged original object metadata, input/runtime fingerprints
and prior binary. It used the existing build-only RAM waiver; gameplay guards
remain unchanged. The closed run above supplies the scoped live evidence;
visual correctness beyond the user's reported checks was not independently verified.

Normal re-entry through the original UI remains unverified. Continue offline
checking the original menu/result/lifetime gates before connecting local rounds;
do not repeat the unchanged intro/combat/death prerequisite test. Callback
observations do not supply independent rounds or scoring. Any further manual
run needs fresh approval and the normal isolated-save/content/AC/RAM checks.

### Original result and retry contracts — verified offline

`test-offline-octo-result.py` executes unchanged `main_00F11258` (SHA-256
`c8fe6b0b8d4b8b9d28d4cc738ba634e5520e2cebdebd8c49c0528c798e0297ec`)
against explicit profile lookup and typed-writer/finalizer boundaries. **768 cases
pass**: absent required inputs and invalid stage `-1` skip every writer; valid
inputs emit the original 13 fields in order, including the integer `is_clear`,
signed weapon/money/debt fields, frame-count/60 play time, stage-100 lookup remap,
stage-94 miss-count override and medal lookup/mask. The original owner/profile
objects and callee-saved registers remain unchanged. Actual file persistence,
result finalizer implementation and scene/replay lifecycle are outside this fixture.

`test-offline-octo-retry.py` executes unchanged `main_00F134BC` (SHA-256
`6ca0a178e9c6877161ad0bfbb2bc2ac293abc20e31d858b3e7ce68d3c93e3e08`)
with explicit monetary/stat/scheduler boundaries. **960 cases pass**: original
cost deduction with a zero floor, stage-44/challenge exceptions, optional stat
updates, life restoration from owner+0x5c8 into +0x5c4, retry flag +0x550 and
original state request 14. Only those original owner fields change; original
call order, input objects and callee-saved registers are checked. This routine
charges mission currency and depends on existing objects; it must not be called
as a generic free round reset. The scheduler itself is not executed by this fixture.

```powershell
python v552/tools/tests/windows/test-offline-octo-result.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main" --main-image "<content>/analysis/main.bin"
python v552/tools/tests/windows/test-offline-octo-retry.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

Read-only registration/relative-relocation inspection maps ContinueMenu state 18
to entry/update/leave `00F0CA9C` / `00F0CB24` / `00F0CE98`, and GameOverMenu
state 19 to `00F0D014` / `00F0D054`. Their entry paths call the same result writer
with integer value 0; Goal entry calls it with value 1 or 2. A writer invocation
therefore cannot alone stand for a newly finished round. ContinueMenu update
reaches the retry coordinator only through the original UI query path; preserve
those prerequisites and original mission lifetime. No production hook, new native
game candidate, automatic input or gameplay launch was added by these contract tests.

### Respawning-opponent preset — corrected test closed, user reports success

`prepare-offline-octo-arena.py` makes a private Far Out Station map archive from
the exact verified USA 5.5.2 source SHA-256
`9ade2cc5c3f82b309a53ab7464259f6ea43526a7ef5398d3ef282a96c534f6e8`.
Six of the eight Octolings have existing active `RivalRespawnPos/OctaSpawner`
links. Only those six get `RespawnNum=10000` and `RespawnWaitFrame=300`.
The two without existing links remain unchanged; no new spawn graph is invented.
These are designer settings, not proof that the original runtime honors every
respawn or that a separate match backend exists.

The installed `oead` archive library is reused. Its BYAML writer merges signed
zeros, so the tool instead updates only the twelve existing inline integer
payloads inside the pinned BYAML, preserving all other bytes. Four counts already
equal 10000, leaving eight changed 32-bit words. The archive is repacked and
round-trip checked. The runnable test restores the changed fields and compares
the entire original map, including all intro/switch/objective/AI links; source
bytes remain unchanged and existing destinations are refused.

```powershell
python v552/tools/tests/windows/test-offline-octo-arena.py "<content>/aoc/101/romfs/Map/Fld_OctAmida01Hoko_OctMsn.szs"
```

First run `playtest-octo-20261221-211436` closed normally, without FATAL/CRASH,
but the game displayed its DLC purchase/download prompt. AOC101 enumerated and
mounted successfully (log lines 85–87); child directory junctions resolved outside
the mounted ROMFS root and violated containment. This is a private test setup
regression, not proof of missing ownership. No respawn test was possible. Original
save unchanged; log SHA-256
`f3abc13b7d5c0ba603b7f99d913e5b5a1ec1d12d3e4d4a25cd8446c162023153`.

Corrected stage `playtest-octo-20261221-212356` uses the unchanged intro-corrected
candidate `6ad37ba3…`, a fresh verified save copy, and an independent copy of all
842 AOC101 files. Hashes, distinct file identities and canonical containment pass;
only the intended mission archive differs from the original. No child junctions
remain inside this mounted DLC. The preparer checks source/copy inventories and
disk space; the launcher rechecks both inventories and refuses reparse points.
Top-level read-only content mounts may still use recorded junctions, because each
mount binds its own canonical root. Containment protection is unchanged.
Corrected run closed normally, without FATAL/CRASH. The user reports "everything
work fine" after the requested DLC/intro/combat/respawn checks. This records a
user-reported pass, not independently instrumented respawn counts or delays.
Original save and all 842 original AOC101 files remain unchanged. Log SHA-256
`c83d74a869adae16038efdcb20434a0c2fdaa139acf098d361f85469a7f76217`.
No native rebuild occurred; approval is consumed and a new launch needs fresh approval. Original
mission win/loss/restart behavior remains intact; this is not a new match menu,
server, 4v4 bot roster or Splatfest match integration.

### Intro correction — closed test, timing confirmed

The correction removes both early wake-up writes. The selected mission's original
`IsSleepWait` and `IsHiddenWait` values now remain unchanged; the opt-in adapters
only log their values. Original switches, intro progression and AI determine when
enemies activate. This restores existing mission behavior, not a separate match
backend or a new activation mechanism.

The fixture passes 1,656 cases with tracing off/on, including unchanged waiting
bytes, complete CPU restoration and validation/exception paths. Private candidate
`v552/build/mods/local-delivery-20261221/candidate-offline-octo-intro/sp2-v552-offline-octo.exe`
SHA-256 `6ad37ba3b1797d64d36437afcdad520fe517a595d9d9f2e0a85c10e9e41c592d`.
Only private `code_368.cpp` was rebuilt. Runtime/input hashes and original object
metadata remained unchanged; preflight/prelink free memory was 8540488/8554448 KiB,
with no conflicting processes. Manual run `playtest-octo-20261221-210331`
closed normally, with no FATAL/CRASH and the original save unchanged. The user
reports "work fine now" during the intro, then "done". Intro timing is confirmed;
post-start combat, damage and respawn were not separately confirmed for this
correction. Separate bot matches remain unfinished. Log SHA-256
`8b3457cc7bdfb6e8a8d1772c28d7c778b85127b49c0ecdbb9cfadfc348de9ca3`.
Approval is consumed; any further launch requires fresh approval.

### First training candidate — closed test, fighting confirmed

Manual run `playtest-octo-20261221-204926` closed normally: no FATAL/CRASH,
original save unchanged, isolated save changed. The user confirms normal fighting
and reports enemies moving before the cutscene ends. Both waiting-flag adapter
sites were observed for eight actors. This establishes activation and user-observed
combat in the selected existing mission, not correct intro timing, separately
verified damage/respawn or a new local-match backend. The early activation is a
known timing regression; retain original intro/start gating in the next integration.
Log SHA-256 `7adf1d2ec9365834bbcc37974338fca00f24b2abce53029d61b2ab53f8d50a0d`.
No gameplay approval remains; preserve the candidate and run artifacts.

The first candidate used `NX_OFFLINE_OCTO=1` to select a narrow training variant of
`Fld_OctAmida01Hoko_OctMsn` (Far Out Station). It retains the original Octo mission
entry, Rainmaker objective, actor manager, enemies, activation/respawn links and AI.
It is **not** a new Versus match/session backend or a 4v4 player-bot implementation.
Enter the mission through its normal Octo Expansion UI; no scene mode is fabricated.

`patch_offline_octo.py` guards the complete original `011D745C` body SHA-256
`b87adba5b810233a222ef451a991bdfcf5a30d8ca9d440671e8ae3780f478233`.
In that first candidate, after the two original BYAML boolean reads, the parsed
`IsSleepWait` and `IsHiddenWait` bytes were cleared when scene classification was 15 AND
the exact current map is the selected mission. The original reads, remaining
parser, controller, team, respawn and switch logic remain unchanged. CPU state is
restored completely, including on a scene-query exception. Other maps and the
disabled path are untouched. Waiting flags alone are not proof that every enemy
can immediately move/shoot: other activation prerequisites remain original.

The flag accepts only `0`/`1`, requires nonempty `RECOMPLAUNCHER_DATA`, and rejects
`NX_LAN_PEER`. This environment check does not prove save isolation; the private
test preparer must copy and verify the original save before launch. The proposed
test disables festival mode/guest time and keeps input fully manual.

`test-offline-octo-training.py` passes 1,656 scope/flag/CPU cases with trace off
and on, plus malformed configuration, no-LAN and exception-restoration checks.
The two adapter statements execute with an explicit scene-query boundary; the
entire parser/actor lifecycle does not execute in this fixture. Patch checks prove
only `011D745C` changes and reject modified/partial/duplicate adapters.

```powershell
python v552/tools/tests/windows/test-offline-octo-training.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

Private candidate:
`v552/build/mods/local-delivery-20261221/candidate-offline-octo/sp2-v552-offline-octo.exe`
SHA-256 `29e6c607e7574d80f6bb0454a87c6e1d43564fe96ebd50e0add856a3c33b7b39`.
Only private `code_368.cpp` was compiled; all existing LAN/renderer/cache objects,
shared generated sources and the working festival candidate remain unchanged.
The build recorded preflight/prelink gates, input/runtime hashes and unchanged
original object metadata. The manual result above supersedes its initial untested
status. Fresh approval is required for any further launch. Separate local matches
remain unfinished.

- [AI observation](AI-HOOKS.md) records live FastOcta Standby/Offense execution
  in the user-reported Far Out Station test. These probes do not create actors
  or establish a match-start API. Keep original decision/controller behavior.
- Current generated `main_00A0CC34` creates `RivalMgrOcta` through
  `main_00A0F63C` **only when `main_000E24D0` returns 15**, stores it at scene
  `+0x400`, then registers it. This manager is not established in normal Versus
  mode. Do not transplant enemy objects into a Versus map without its lifecycle.
- `main_00A0F63C` uses `main_011AFF84` to get/create the manager and
  `main_01954C0C` for scene registration. `011AFF84` allocates `0x8d88` bytes,
  constructs it through `011B0010`, and publishes its singleton after construction.
- `main_011A679C` requests `Enm_RivalShooterOcta` through the existing actor
  factory lookup `009FDF00`, retains results in a bounded owner collection and
  invokes `011D20F4`. That last routine only sets bytes `+0xe50/+0xd68`; it is
  not independently established as a complete activation API. Owner initialization,
  links and scene lifetime are prerequisites, not optional null checks.

Current unchanged generated-body SHA-256 evidence:

| Body | SHA-256 |
| --- | --- |
| `011A679C` | `a299106ae33aae87a16dc225cda6a0121986098f901961dbf722dce64392d1e5` |
| `009FDF00` | `4556af632d6005146af6aef1da7332a39a0da7d25f5822d7bcab0ac7f69bdc7b` |
| `011D20F4` | `bfdb65c87ce0f82457d05b1771567d0767e62ac1592d06b3cdb833bde4e6464c` |
| `011AFF84` | `fc00a69fb6216af07840f05eb14408dd9609d7d541a7e55b2870121e238ff2ba` |

These are read-only current-version findings, not executed spawn tests. Historical
symbol inventories use different addresses and must not supply hooks.

## Original creation contract check

`test-offline-octo-spawn.py` executes unchanged `011A679C` and `011D20F4`
with real CPU helpers. All 33 cases pass: empty/default enemy type, an existing
`Octa` name, conversion of `Enm_RivalRoller` to `Enm_RivalRollerOcta`, requested
counts `-1..3`, empty/partly occupied/full retained collections, exact factory
arguments and order, original two flag writes, unchanged inputs and callee-saved
registers/stack. The original routine creates the requested number even when
its retained collection is already full; the fixture preserves that behavior.
It does not invent a capacity check or treat those flags as a complete activation
API.

Actor allocation/construction/registration, name lookup/formatting and SafeString
ensure are explicit boundary stand-ins. Returned actors are non-null, bounded
synthetic objects. This is not evidence of live spawning, targeting, movement,
damage, respawning or match completion. No gameplay candidate was rebuilt.

```powershell
python v552/tools/tests/windows/test-offline-octo-spawn.py "\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main"
```

## Existing map prerequisites

Read-only inspection of the installed AOC `101/romfs/Map/` data found ordinary
Octoling enemies in 11 mission archives, including `Fld_OctForestBattle_OctMsn.szs`
and `Fld_OctDefenseZones_OctMsn.szs`. No files were rewritten.

`Fld_OctForestBattle_OctMsn.szs` SHA-256:
`432b2483befb264efe19efeee4d422d6c802bf6eae6fe416844e5a88695349ce`.
Its decoded map has 491 objects, including four enemies (one each of
`Enm_RivalShooterOcta`, `Enm_RivalRollerOcta`, `Enm_RivalTwinsOcta` and
`Enm_RivalUmbrellaOcta`), four `RivalMoveLimitAreaBoxOcta` objects and three
`RivalRespawnPos` objects. The inspected Shooter and Umbrella entries have
`Team=2`, `IsHiddenWait=true`, `IsSleepWait=true` and `SwitchType=1`.
Those values are existing map configuration, not verified multiplayer team or
respawn semantics. Simply copying an enemy object could leave it asleep or
without required links, bounds and manager resources.

## Integration boundary

First target: the human player against existing Octoling enemy actors in an
offline scene with the required manager and map support. Reuse original movement,
aiming and shooting; do not add virtual gamepad input or a custom decision loop.
Starting and ending a local match, objectives, team assignment and respawning
remain separate integration requirements. Regular 4v4 player bots and Splatfest
match rules are not supplied by this enemy AI alone.

The existing `test-offline-player-slots.py` passes 192 cases against unchanged
`001B30FC` with explicit slot-initializer/configuration stand-ins. It proves slot
population, **not enemy spawning or AI**. Do not use `EnableMaxPlayerTest` as a
bot switch.

Next gate is a verified scene-entry/actor-lifetime route that retains the existing
Octo manager, activation links and update callbacks. No gameplay launch is
currently approved. Preserve the working festival-presentation candidate and
other thread's renderer/cache work; request a disposable-save manual test only
when that integration is ready.
