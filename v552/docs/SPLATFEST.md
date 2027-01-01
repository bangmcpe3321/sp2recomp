# Offline Splatfest — explicit local entry linked, activation unverified

Target: USA v5.5.2, local festival selection and matches alongside the requested
offline bots. Existing LAN transport, AI observation probes and the RomFS overlay
do not implement this feature. No festival assets are bundled with the runtime.
The mod smoke tests did not configure a festival; no festival gameplay has launched.

## Latest TV-correction test — closed, visible plaza presentation passed

Candidate `29457a64…`, run `playtest-festival-20261221-194041`: screenshots show
festival stage/decorations/flags/sky in title AND playable plaza. User reports no
issue except occasional stutter, assigned to another thread, and no news.
Final log has local load/validity, active day and TV suffix traces, normal window
close and no FATAL/CRASH. Original save unchanged; isolated save changed.
Log SHA256 `0959d4230be09065344db730daea603aa31933edabbd0ff24108a4f280a93455`.
News playback, bots and local matches remain unfinished; full activation is not
claimed. Approval consumed, no new launch authorized. Older build notes follow.

## TV animation resource correction — build and fixture record

The day candidate's crash stack reaches the second model load in original
`00DDE270` (SHA256 `c3b9860b4e3a07d3fa659a2d16f34ab2d0b29f5012d7af1f40f626fd1c1076a2`).
That function selects `%s_anim` or `%s_fes` using the shared lighting predicate.
The extracted content has festival variants for `Obj_PlazaTVA`, `Obj_PlazaTVB`
and `Obj_PlazaTVC`, but no TVA/TVB `_anim` files. The precise live model name
was not captured; this is a verified suffix-selection inconsistency, not yet a
proven resolution of the crash.

`patch_local_festival_tv.py` changes only that private generated body, after its
original model-name virtual call. In explicit local mode, only those three exact
names use `_fes` when original festival validity and phase 2 are present.
Original predicate calls, other models, inactive/disabled behavior and the shared
lighting boolean remain unchanged. No null guard, scene-object fabrication,
account/network success or session eligibility override was added.

The fixture executes the adapted original path through both model-load requests:
400 cases with tracing off and on, with resource loading/formatting/model-name
boundaries explicitly stubbed. It checks exact requested names, original query
count, unchanged owner/resources, asset inventory and strict one-body patch guards.
It does not execute GPU resource creation or prove the live failing model.

New private candidate:
`v552/build/mods/local-delivery-20261221/candidate-local-festival-tv/sp2-v552-local-festival.exe`
SHA256 `29457a645ed35b22f65a27159685a77dcfd0861df5711d17226b1cd627c1672b`.
Only private `code_286.cpp` was recompiled; existing LAN/renderer/cache/runtime
objects, shared generated inputs, failed candidates and logs are preserved.
Before/after source/input/object guards passed. No game launched; fresh approval
and a fresh verified isolated save are required. Festival activation remains unverified.

## Offline plaza layer prerequisite — original filter verified

The base `Map/Fld_Plaza00_Plz.szs` contains `Obj_PlazaStage` in the `Night`
and `Plz_DayBeforeFest` layers; its model also exists in the extracted content.
Map SHA256: `1a99794e2ca0f932f4c1cc4125a0a3ad0368d4cc275fd6f2a406caa0afd08f76`.
This is not evidence of a missing dump asset. No map or model was modified.

The original object filter `00165294` runs before object processing. Its day-name
decoder `00166B84` maps `cDay` to 0, `cSunset` to 1 and `cNight` to 2. For a
present player and child object it compares that value with `[player+0x2f0]+0xa8`.
The separate status field `+0x3cc` selects game variants, **not** time of day.
Without the player or child, the original day-layer check falls through; this
does not establish which pointers or values existed during the failed playtest.
Festival day layers additionally use the original schedule queries. Enabling a
later lighting predicate does not perform any of this object selection.

`test-festival-plaza-layers.py` executes both unchanged, SHA-pinned bodies across
31,104 cases: all named layers plus unknown/missing names, player/child presence,
day and variant values, status modes and schedule-query combinations. It checks
callee-saved registers, stack restoration and unchanged owner storage. BYAML
string access, enum lookup, player lookup, SafeString and schedule boundaries
are explicit stand-ins. This proves the filter contract, not actual scene
construction, early-load ordering, GPU readiness or festival activation.

```powershell
python v552/tools/tests/windows/test-festival-plaza-layers.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
```

The filter itself remains unchanged. The separate private day-query adapter below
is fixture-tested and linked; its manual test crashed as recorded below. Failed candidates remain blocked;
no gameplay approval is active.

### Original day initializer — offline contract verified

The same fixture now executes unchanged `00A40AA4`, SHA256
`cfed3a8e56802978c0e7539ba137e77c7d24ecb70560579c48b02f5e06ed4f02`.
It writes the child object's `+0xa8` day field from the original festival query
and other existing conditions, then applies the stage configuration's `+0xc8`
override last. The stage's `+0x1f8` byte is copied to owner `+0x518`. A valid
stage configuration is a precondition: the original final byte read is unconditional.

PASS: 6,144 combinations of initial day, map mode, schedule/status/product flags,
stage day override and stage byte. Each result is passed into the original
Day/Night layer filter. Whole owner writes, unchanged status/catalog/player data,
query counts and callee-saved registers/SP are checked. Catalog/map-mode queries
remain explicit stand-ins; no real scene or GPU initialization occurs.

Read-only relocation evidence places this initializer in method tables at
`0x2aeb7d8`, `0x2bf2870` and `0x2c18bf8`. No direct branch caller was found in
the scanned main-code range. Its live invocation time relative to local festival
loading remains unverified. This does not justify forcing night, enabling lighting
early or retrying the failed candidate. No binary changed for that original-body proof.

### Local plaza day query — test closed, crashed

Run `playtest-festival-20261221-191244` crashed with `c0000005` at data address
`0x8`, guest LR `main+19745fc`; stack includes `1973ca8`, `19f6d6c`,
`196ebf4`, `dde390`. Both game and driver exited. Local loading reported
`load=1 valid=1` and the scoped day query returned 1 before the crash. This
does not establish successful Night-layer construction or decorations. This stack
differs from the earlier forced-lighting crashes; its root cause and specific
missing resource/object are not established. No null guard or further predicate
override was added. Original save unchanged; isolated save changed.

Log SHA256: `663121731b00d5a318ca19a389cc691f48c064d245b528866ec80cd3c7bdf393`.
Result, candidate and cache/log evidence are preserved. Approval consumed;
no automatic retry, new candidate or active gameplay permission.

`patch_local_festival_day.py` changes only the result of the existing `0032A778`
call inside `00A40AA4`. It retains that call, the original blocked-mode gate,
all original day writes and the final stage-config override. Explicit local mode,
map name `Fld_Plaza00_Plz`, original resource validity and phase 2 are required
to augment the result. Other maps, missing data and disabled mode retain the
original query result. Shared eligibility and the later lighting branch are unchanged.

PASS: 1,152 adapter cases, including original active/blocked results, absent manager
or festival, invalid/inactive data, map exclusions and all stage overrides. The
original 31,104 filter and 6,144 initializer cases also pass with the adapter
disabled. The actual validity/phase accessors execute unchanged. No asset writes,
shared generated edits or game launch occurred during those fixtures.

Read-only relocation evidence resolves the scene method table at `0x2aeb720`:
slot `+0xb8` is `00A40AA4`. Original `0010AD70`, SHA256
`4e99d0b7a4da54f4ea1cc164a5f968c204551f8e34357b8c6d3607603e94f10b`,
invokes that slot at guest return `0010B140`, then slots `+0xc0`, `+0xd8` and
later `+0xe8`. This establishes static setup order, not live timing relative to
local event loading or successful stage construction. The other two tables reuse
this initializer. Do not relaunch the failed lighting candidate. The new integration
preserves the original lighting boolean and diagnoses the original day-query result.

New candidate:
`v552/build/mods/local-delivery-20261221/candidate-local-festival-day/sp2-v552-local-festival.exe`

SHA256: `a1626515b3840eeb4f07b574f482408134dc3ea258a7fc316112c565f615d3bb`.
Only private `code_208.cpp` and `code_401.cpp` were compiled. Existing LAN,
renderer/cache/runtime objects, shared generated sources and all earlier artifacts
remain unchanged. The presentation patch now changes only `0135A398` / `0135A404`;
`0135A334` is byte-for-byte original, including the previously forced lighting call.
The revised selector fixture passes 1,072 cases with tracing off/on, including
original eligibility at every lighting caller. Build manifest and before/after
source/input/object checks pass. No launch or save modification occurred.

The failed test establishes that the scoped day query observed valid active data,
but not that the original Night-layer path successfully constructs plaza objects.
Stage overrides and the original blocked gate remain authoritative. Decorations,
lighting, activation, bots and local matches are not verified by this build.

## Plaza-only boolean correction — test closed, crashed

Run `playtest-festival-20261221-164231` crashed with `c0000005` at data address
`0x338`, guest LR `main+120626c`; both processes exited. Local loading/validity
passed and the scoped boolean returned 1. The earlier texture-binding crash did
not recur in this log, but the targeted lighting branch itself lacked its required
stage object. Original save unchanged; isolated save changed. Result log SHA256:
`6f25365021171335a15ed310ef58351c2f25a7b3b59ed3344077c90660858a4b`.

Original `01206070` iterates scene objects looking for `Obj_PlazaStage` using
`0195616C` / `01956248`. After the iterator returns zero at `0120626C`, the code
still reads `[x21+0x338]` and `[x21+0x320]` before binding `PlazaLightAnim` through
`012000E4`. Observed `x0=0`, `x21=0` and fault address `0x338` support an unsuccessful
stage-object lookup. Metadata/texture validity does not prove scene-object readiness.
No retry of that failed candidate or new null guard. Approval is consumed; the
new day-initializer candidate above is separate and requires fresh gameplay permission.

The corrected `0135A334` adapter requires both guest return address
`main+0120618C` and context `4`, identifying the call at `01206188` inside
`01206070`'s plaza stage/light-animation path. Every other boolean caller executes
the complete original eligibility logic, including all four calls inside the crashed
`00F4BAE4` binding function. The two earlier type selectors remain unchanged.
Resource validity and active phase are still required; no null guard, player-team
write or shared eligibility bypass was added.

Fixture passes 1,064 cases with diagnostics off/on, including non-target return
addresses, wrong context at the target address, original blocked/active/direct
branches, CPU preservation and patch rejection. The caller's complete original
body is pinned to SHA256 `107f5dfd92e188db4d98ce9b7ba8c95032ea11b511d2fb5849fa9768993efb8c`
in both fixture and private build. This proves call-site exclusion, not that the
remaining lighting path has every runtime prerequisite or that decorations activate.

Candidate used for this failed test:
`v552/build/mods/local-delivery-20261221/candidate-local-festival-plaza-only/sp2-v552-local-festival.exe`

SHA256: `a917c31f852458f3cab138319bc9114286b8952e9a4964f15b8ad130b1bd2d1a`.
Only private `code_401.cpp` compiled; existing LAN/renderer/cache objects, runtime
sources, older candidates and crash artifacts were preserved. Do not relaunch this
candidate. A corrected manual test needs fresh approval and normal gameplay gates.
Bots and local festival matches remain unimplemented; plaza activation is unverified.

## Previous broad plaza boolean — test closed, crash confirmed

Approved run `playtest-festival-20261221-162131` crashed with access violation
`c0000005`, data address `0x88`, guest LR `main+17df530`. Both processes exited.
Local loading/validity passed and `0135A334` returned 1 before the crash; this is
not proof of plaza presentation. Original save unchanged; isolated save changed.
Result log SHA256: `1a9692ae89acd7f4947acbf02dbb546219a4a73b84880d9de75adac5b8722876`.

Current generated code traces the stack through `00F4BAE4`: the newly enabled
context-2 branch gets a festival texture through `003242E4`, passes it into
`017DF560` / `017DF394`, then `01753780` reads source pointer + `0x88` without a
null check. Crash registers support a null source texture. The failed index/resource
prerequisite is not established. The boolean is therefore not exclusively a plaza
lighting selector; its broad override is unsafe for the tested resource state.
Do not relaunch this candidate or mask the crash with a null guard. Narrow the
responsible call path and establish its resource prerequisites offline first.
Approval consumed; no automatic retry or fresh gameplay permission.

The previous title-only test left `main_0135A334` unchanged. This separate boolean
also calls shared schedule eligibility, and is used by `main_01206070`: in plaza
mode 3, it gates the `Obj_PlazaStage` / `PlazaLightAnim` path (call at `01206188`,
argument 4). Plaza object logic also calls it. These are static call-path findings,
not proof that changing it activates all decorations or that every caller is visual.

`patch_local_festival_presentation.py` now changes three private selector bodies:
`0135A334`, `0135A398`, `0135A404`. The new boolean uses the same existing festival
object, original resource-valid predicate and active phase check. It does not force
validity or patch the shared schedule/session eligibility function. Its original
body SHA256 is `4d3e4adae2629dcbe14733d033129ae52c69a59f5febff811a5f2f2944a3d675`.
Disabled mode retains the complete original body. The fixture passes all 880 cases
with diagnostics off/on, including the new boolean, full CPU preservation in local
mode, no local online calls and strict three-body patch guards.

Candidate used for this failed test:
`v552/build/mods/local-delivery-20261221/candidate-local-festival-plaza-gate/sp2-v552-local-festival.exe`

SHA256: `96646de808fbe09a8370326d8d6cef9abbf40425780598cb0f2a8c96fd842dc9`.
Only private `code_401.cpp` was compiled; original objects, runtime sources and older
candidates stayed unchanged. LAN/renderer/cache objects are reused, not rebuilt.
Full plaza activation, bots and local festival matches remain unverified/unimplemented.
No game remains running. A corrected candidate, fresh approval, a disposable
verified save and normal gameplay gates are required before another manual test.

## Previous two-selector test — closed, title-only effect

Manual run `playtest-festival-20261221-160428` closed normally. User reports
"only the title has splatoween, i saw no decor, closed"; screenshots show daytime
plaza without festival decorations. Local loading reports `load=1 valid=1` and
selector `0135A398` now returns type `5`; `0135A404` produces type-match results.
This verifies the selectors execute, not complete plaza activation. Final log has
no FATAL/CRASH,831 checkpointed native combinations and window-closed confirmation;
independent process check finds no game/driver. Original save unchanged, isolated
save changed. Result log SHA256:
`0fa7ba77b3d48745e007cbd3b74afaeb4a8e0a86e31717edba45ea22f91a02d1`.
No automatic retry; plaza-specific resources/state need offline tracing.

The original resource-type selectors `0135A398`/`0135A404` use shared schedule
queries requiring network-clock readiness plus versus/coop schedules. Loading
only festival resources does not satisfy those queries. Their callers include
resource-name suffix selection (`01140660`) and resource loading (`00614888`);
the effect on plaza presentation is not yet verified.

The previous `patch_local_festival_presentation.py` changed only those two selector bodies
in private `code_401.cpp`. Explicit local mode uses the existing manager's festival
object, original validity predicate `0032420C`, phase accessor `00324204` and type
accessor `00324438`. Only valid resources in active phase 2 produce a type/match;
missing objects, invalid resources or another phase return inactive results.
CPU context is restored except the return register; guest resources are not written.
Disabled mode retains both complete original bodies. Shared `0032A500` eligibility,
network/account/session checks and match rules remain unchanged. This is a local
resource-selector override, not proof of a presentation-only call graph or matches.

`test-local-festival-presentation.py` passes 880 local/disabled cases with bounded
diagnostics off/on: missing owners, validity/phase/type combinations, exact CPU
preservation, no local online-query calls, original disabled branches and strict
two-body SHA/idempotence/partial-patch guards. Three real accessors execute unchanged;
online-query callees in disabled tests are explicit stand-ins.

Candidate used for this closed test:
`v552/build/mods/local-delivery-20261221/candidate-local-festival-presentation/sp2-v552-local-festival.exe`

SHA256: `4c672177290f4d01bcb8412d4a7dc75e5193e15d24d513ebe0cdb95b70e0b7b8`.
Only private `code_401.cpp` compiled. All runtime/shared-input hashes, original object
metadata and prior candidate hash stayed unchanged. Existing LAN/renderer/cache
objects are reused. Approval for this run is consumed; another run requires fresh
manual approval, a verified disposable save and normal gameplay gates.
Activation, bots and local festival matches remain unverified/unimplemented.

```powershell
python v552/tools/tests/windows/test-local-festival-presentation.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
```

## Explicit local entry — loading passed, presentation pending

Manual test `playtest-festival-20261221-154704` is closed. Local metadata, all three
texture files, directory enumeration (eight files) and the graph resource loaded;
the original loader/validity path reported `load=1 valid=1`. Screenshot still shows
the normal daytime plaza: presentation did **not** activate. Final log ends with
window closed, no FATAL/CRASH,813 checkpointed native combinations. Independent
process checks confirm exit; original save unchanged, isolated save changed.
Result log SHA256: `b5ad649172976f08dea53348517702b89b7fcbb5466b27030c913c627a0be23d`.
No automatic retry. Next work is offline tracing of plaza-state application;
loading/validity alone does not establish that path or festival matches.

`NX_LOCAL_SPLATFEST=1` enables a separate offline path; absent/`0` retains original
behavior. It requires the existing guest-only epoch, explicit BCAT root, isolated
launcher-data configuration and no LAN peer. The launch procedure must copy and
verify a disposable save; environment variables alone do not prove isolation.
This is an in-process local backend, not a Nintendo server or authentication.

`patch_local_festival.py` changes only private, exact-body-guarded generated copies.
At observed connection callback `0142B3FC`, local mode checks constructed
manager/loader/festival/heap/news/reader pointers, saves CPU context and invokes
original `00324ABC`. On success it invokes original resource-validity `00326E60`,
phase update `0032704C` and validity predicate `0032420C`, restores context and
returns the parent scheduler to sleep. It does not enter online schedule/session
states or force resource/account eligibility. Exceptions restore context and clear
the reentrancy guard. Non-null pointers do not prove GPU/thread lifetime.

Private adapters `00327E00`/`00328028` use production BCAT file/directory handlers
instead of the network-gated mount path. Files are immutable process-lifetime
snapshots, limited to 32 MiB each/64 MiB total. Only `fesdata` is accepted; failures
do not fall through online. Directory insertion retains original cleanup/epilogue
and validates capacity/distinct free nodes before writes. Existing BCAT name/path
validation, sorted enumeration and junction containment are reused.

`test-local-festival.py` passes production BCAT reads/listing, immutable buffer
lifetime, register preservation, invalid paths/junctions, capacity/cycle rejection,
exact patch scope/idempotence and adapted-entry ordering. Resource-call stand-ins
cover load/validity/exception cases; disabled mode follows the original connection
branch. Actual GPU loading and live activation are not proven.

Candidate:
`v552/build/mods/local-delivery-20261221/candidate-local-festival-linked/sp2-v552-local-festival.exe`

SHA256: `05f3e1deb73b2ff53ee63aee9c597606014d2d0e5e561646fa59f3b7749cf587`.
Only private generated `code_055.cpp`/`code_418.cpp`, `svc_bcat.cpp` and
`local_festival.cpp` compiled. Existing LAN/renderer/cache objects, shared generated
sources and older candidates were preserved, with before/after manifest checks.
The v1.0.7 development baseline already contains LAN objects; switching binaries
alone did not resolve the startup gate. **Test closed; fresh approval required for another run.**
Festival presentation, bots and local festival matches remain pending.

```powershell
python v552/tools/tests/windows/test-local-festival.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
```

## Archive evidence

Source: [Splatoon-FesData](https://github.com/bangmcpe3321/Splatoon-FesData),
inspected at commit `874df6ee40a295c57d79034cd582cdbe4ebbaa70`.
Its README describes an archive of BOSS/BCAT festival data, not server software.
Use the retail `Splatoon 2 (Blitz)/US/` subtree for this target, not Splatoon 1,
Splatoon 3, the development-build subtree or another region.

The retail US inventory includes Chaos vs Order, Squid vs Octopus and other
events. Entries contain `Festival.byaml`, texture resources and, for some events,
`Fld_Deli_Octa*.szs` stage resources. The archive is not laid out as a RomFS mod.

Read-only inspection of `US/4058 - Chaos vs Order/Festival.byaml` found a
131,044-byte little-endian BYAML v2 file (`59 42 02 00`). Its strings include
`FestivalId`, `Teams`, `Color`, `SpecialStage`, `Start`, and original timestamps
`2019-07-18T12:00:00+00:00` and `2019-07-21T12:00:00+00:00`.
This establishes available metadata, not its complete schema or compatibility
with the current executable. Merely copying it does not activate an event.

## Implemented local delivery

`runtime/src/svc_bcat.cpp` registers `bcat:u` and provides read-only local storage,
file reads/sizes/digests, directory entries and an already-delivered progress
event. Set `NX_BCAT_ROOT` explicitly for delivery. Without it, service creation
succeeds with an empty cache; file opens and sync return not-found errors rather
than fabricated data or successful delivery. Unsupported commands return errors. No network
download, authentication emulation or delivery-cache writes are implemented.
Names, buffer sizes, read offsets and path containment are validated. Protocol
MD5 digests use Windows BCrypt; other platforms return a verification error.
Do not modify delivery files while the game is running.

Current v5.5.2 prepared-image/generated-code evidence (module-relative offsets):

- SDK `sdk_000CDD70` tries `bcat:u`, `bcat:s`, `bcat:m`, `bcat:a` in that order.
  The string pointers are RELA entries at `0x8d96f0` through `0x8d9708`, not
  literal pointers in the unrelocated image. Registering `bcat:u` is sufficient.
- SDK `sdk_000CE684`/`sdk_000CE71C` use creator commands 0/1; file proxies
  `sdk_000CF7EC`/`sdk_000CF80C` use Open/Read commands 0/1.
- SDK `sdk_000CE978` requests sync command 10100 with an 8-byte PID argument.
  `sdk_000CED68` requests the 0x200-byte progress structure; status/result at
  structure offsets 0/4 agree with `sdk_000CD498`/`sdk_000CD620`.
- Main `main_00324ABC` requests `fesdata/Festival.byaml`, then the three texture
  resources. `main_00327E00` uses the BCAT reader outside its debug-file branch.
  `main_00324E88` reads festival ID, teams and time fields.

Protocol references: [Switchbrew BCAT services](https://switchbrew.org/wiki/BCAT_services),
LibHac directory/file-name and directory-entry layouts, and Ryujinx Horizon BCAT
service definitions. Historical addresses in `D:\nintendo\re-work\inventory.txt`
were not used as current hook addresses. REA's configured Ghidra installation was
unavailable; the evidence above comes from current prepared images and generated
assembly comments, not newly completed native decompilation.

## Offline real-file parsing and constructor proof

Focused fixtures now pass without booting the game:

- `tools/tests/windows/test-festival-byaml.py` obtains the unchanged US4058 file
  through production `bcat:u` storage/file IPC handlers, in 997-byte reads. The
  resulting bytes must equal the pinned source (SHA256
  `cefa7d4b1ac1f141704e2536f14622881dd008cf21ceba85c5097995eef2a7ec`).
  It executes 34 unchanged game BYAML reader bodies plus unchanged version/settings
  bodies `0032860C`, `00326C58`, `00333C9C`: 44 top-level calls verify version20,
  ID4058, stage9999, four original timestamps, three teams, rule/rate/match settings,
  missing/wrong-type queries and preservation of absent optional settings/defaults.
  The only external reader import is the verified `strcmp` import. Input bytes and
  callee-saved registers/SP remain unchanged. Reader closure SHA256:
  `c7ea98e6feda4e696cb683430fc12410e5569f7fb399b917a45716094caeb7ec`.
  With `--main-image`, another 23 unchanged timestamp/string/calendar functions
  execute using the pinned prepared image as data and its exact relevant RELA
  relocations. No image instructions execute natively. The game's `00328808`
  converts all four real event timestamps to the expected Unix seconds, preserves
  output on missing keys/invalid readers, and the underlying ISO/calendar path
  passes epoch-zero, leap-day and positive/negative timezone checks. This extended
  mode passes 58 top-level calls. Indirect calls dispatch only to the original
  SafeString methods; verified `memcpy` and `tolower` imports use the host library.
  Date closure SHA256:
  `53be01c268861b7b227665094d65b8469cc75b09fc47eded5246556423c1ba13`.
  Prepared image SHA256:
  `69ee4ec44cc92698ffa5c3dc2a6e84aa7d62b59b5f298f050708afa82f0d8212`.
  The generic ISO parser returns timezone hours/minutes separately; `00328808`
  converts calendar fields without applying them. The pinned event uses UTC, so
   no behavior change or timestamp rewrite is needed for this event.
   With `--main-image ... --metadata-parser`, the unchanged top-level metadata
   parser `00324E88`, team reader `00326ADC` and localized lookup `00328914` also
   execute. Twelve cases vary news acceptance, stage lookup and three supplied
   random values; two more reject null/invalid input without changing the owner.
   This mode passes 73 top-level calls, including existing checks. Actual
   BYAML/date/settings bodies verify ID/version, RGB values, US-English team
   names, timestamp copies and start-delay arithmetic. Integer alpha entries are
   rejected by the float-only reader, preserving the synthetic caller's alpha.
   News parsing, language selection, text conversion, stage/enum lookup and random
   generation are explicit stand-ins. The optional special-news object is absent;
   allocation branches assert if reached. Resource/phase validity remains unset.
   Main parser SHA256:
   `f0c658fbdcb61bb2e375d77da2408407d5838ecbf7d2671e2afcb62c92be7964`.
   Base 44-call and date-only 58-call modes were rerun successfully. This is a
   parser control-flow contract, not full news/resource initialization or festival
    activation. No candidate rebuild or game launch accompanied it.
   Separate `--main-image ... --news-parser` mode executes twelve unchanged,
   SHA-pinned news/list/registry/reset/helper bodies. Production BCAT still supplies
   the unchanged event. All four US-English news lists parse with **108 `Speak`
   commands (44/2/34/28)**, checked in source order at factory calls and reverse
   order in the original prepend-linked lists. Named lookup, missing-name lookup,
   reset/free-list order and repeated reset pass. Missing language falls back to
   the literal `Commands` key, **not** US English; this archive lacks that key, so
   parsing correctly fails. Unknown-command, rejected-factory and invalid-reader
   paths also fail without fabricated success. This mode passes 300 top-level calls.
   Command factories return bounded opaque nodes; heap allocation/release and
   language selection are explicit stand-ins. This does not execute `Speak`
   semantics, dialogue/UI, real allocation/destruction or full initialization.
   Existing metadata mode remains separate with its documented boundaries.
- `tools/tests/windows/test-festival-constructor.py` executes unchanged
  `00323CE8` and reader constructor `00327D48`, with bounded allocation and external
  initialization stand-ins. The apparent constructor/loader offset mismatch was a
  tracing error: `x19` advances to owner+`0xc8`. Owner-relative slots are therefore
  reader+`0x2d98`, news+`0x2d90`, heap+`0x2d58`, matching `00324ABC`. Two independent
  synthetic owners verify allocation order/sizes, eight pool arguments, zeroed
  times, invalid initial phase, cleared validity flag, guard bytes and registers.
  Constructor body SHA256:
  `78ecb4076107c571b46f80d61a69c67f3dc90d81c555c2f263e8123a6ddad817`.
  The constructor writes through owner+`0x2de3`; a `0x2da0` synthetic buffer is too
   small. This is a write-bound observation, not a complete object-size declaration.
  The same fixture now executes unchanged cleanup `003248C4` across 5,832
  resource-presence/pool-size combinations, then repeats each cleanup. It checks
  release/destructor order, exact free-list links and owner changes, skipped pools
  when the corresponding resource is absent, the final heap callback and register
  preservation. Destructors and heap release are observation-only stand-ins, not
  actual resource destruction. Cleanup body SHA256:
  `5432b8b07fb2bb1342cf328caf2e1a09a191ae1065f01871fa80bf98e14451cc`.
  A further 256 cases execute unchanged `00326E60`, the resource-validity updater
  called by `003295F4` before phase update. Required resources must exist and their
  queried counts must match; `-1` requirements skip a group. Success sets the
  validity flag; failure leaves its previous value unchanged. Count queries remain
  stand-ins. Body SHA256:
  `2b37e614f9974bc8b2f9cc85a52eeeb5d0d7f192ce53e3bd8ec0539cbd42119d`.
  This flag is **not** set by settings reader `00326C58` or metadata parsing alone.
- `tools/tests/windows/test-festival-textures.py` removes the count-query stand-in
  for a separate real-file check. Sixteen unchanged main/SDK bodies validate and
  relocate private copies of the pinned Hap/Panel/Icon BFRES files, find their
  embedded `textures.bntx` through the game's dictionary lookup, relocate those
  BNTX subfiles lazily and return counts **2/1/2**. These match the current game's
  requirement table at `main+0x24be854`. Repeated relocation/lookup is idempotent;
  nested writes remain within the embedded resource, allocation guards and
  callee-saved registers/SP are preserved. Another 64 presence/count/initial-flag
  cases execute the actual validity setter with these real count queries. Only
  imported `memcmp` is implemented by the host standard library; SDK header and
  relocation functions run unchanged. File/function SHA256 pins are in the test.
  The same fixture now executes unchanged resource loader `003270E8`, texture
  selection `0175354C`/`01752F98`, binding `019EF9B4` and pending initialization
  `019EFA38`. Twelve combinations of resource group, existing pool entries and
  spare capacity pass exact owner/node/free-list/entry-array/event-order checks.
  Texture pointers come from the real relocated BNTX, not fabricated lookups;
  repeated initialization is inert and an invalid BFRES leaves the owner untouched.
  GPU initialization, node constructors and final device binding are explicit
  observation-only stand-ins. These tests assume sufficient nonempty pools; they
  do not prove exhaustion safety or actual GPU lifetime.

```powershell
python v552/tools/tests/windows/test-festival-byaml.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main' 'v552/build/mods/local-delivery-20261221/bcat-us-4058/fesdata/Festival.byaml'
# Add --main-image 'C:\path\prepared\analysis\main.bin' for the pinned timestamp path.
# Add --news-parser with --main-image for news orchestration, or --metadata-parser separately.
python v552/tools/tests/windows/test-festival-constructor.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
python v552/tools/tests/windows/test-festival-textures.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen' 'v552/build/mods/local-delivery-20261221/bcat-us-4058/fesdata'
```

These prove local file delivery, selected real parser behavior and the constructor's
resource-slot/cleanup contract and original resource-validity branches. They do
**not** execute the full festival parser, actual
allocator/GPU resource initialization/destruction, SDK IPC proxies, texture upload,
local activation, bots or matches. No production/shared renderer/cache/generated
source changed, candidate rebuilt or game launched for these checks. Next verify
resource ownership and full loading before adding a bounded local initialization
path; do not force account/network/session readiness.

## Prepare an event locally

Use an existing extracted **retail US** event from the archive. This tool does not
download assets or select their region automatically:

```powershell
python v552/tools/prepare-splatfest.py 'C:\path\Splatoon 2 (Blitz)\US\4058 - Chaos vs Order' 'C:\path\local-bcat-4058'
$env:NX_BCAT_ROOT = 'C:\path\local-bcat-4058'
```

The destination must not exist and its parent must exist. The tool copies unchanged
files into `fesdata/`, requires the BYAML v2 header and all three texture files,
accepts optional `Fld_Deli_Octa*.szs`, `Fld_Deli_Octa*.bprm` and
`Grf_Deli_Fes.Nin_NX_NVN.szs` resources, and rejects links, unsupported
entries, incomplete events and overwrites. It does not validate the complete BYAML
schema or resource compatibility. It never edits the source event, timestamps in
the metadata, system clock or saves. Set the environment only for a separately
built candidate; the current release does not acquire this service from source edits.

## Offline proof and remaining gates

```powershell
python v552/tools/tests/windows/test-bcat.py
python v552/tools/tests/windows/test-prepare-splatfest.py
python v552/tools/tests/windows/test-festival-time.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
python v552/tools/tests/windows/test-festival-delivery-gate.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
python v552/tools/tests/windows/test-festival-loader-start.py '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
```

All pass with synthetic data. The production-IPC fixture covers registration,
disabled configuration, directory/file enumeration, partial reads, known digest,
progress event/layout, malformed requests and junction escape rejection. The
preparation fixture checks unchanged copying, invalid/incomplete input, no overwrite,
failed-copy cleanup and junction rejection. Neither boots the game or loads archive
assets. An isolated full-runtime link succeeded:
`v552/build/mods/local-delivery-20261221/candidate/sp2-v552-mods-bcat.exe`,
SHA-256 `419bbc92bfcbfdf2af588e077cd4db9f3bd39e9ad740f7b0e1c86588b69b86f1`.
Six affected source units were compiled privately; original objects, shared
sources and the existing stutter-test candidate were unchanged. The first approved
mod smoke test detected GAMBIT and its isolated cache identity, then aborted in
SDK BCAT initialization (`sdk+cd838`) because the original creator incorrectly
required event data. It exited before gameplay. Service creation now permits an
empty cache; the regression fixture passes. The correction linked separately at
`v552/build/mods/local-delivery-20261221/candidate-startup-fix/sp2-v552-mods-bcat.exe`,
SHA-256 `d208898480e61b7931821c59bbe236c08291f22b93864073c805c0b87870b263`.
Only `svc_bcat.cpp` was recompiled; renderer objects, shared source and the first
binary are preserved. The approved corrected-candidate run subsequently reached
the Project Gamblitz title screen (user screenshot/report) and closed normally.
Its BCAT event configuration was empty; that is not festival activation proof.

Original Chaos vs Order times are in July 2019. Local delivery alone does not
activate that event today.

### Guest-only festival clock candidate

`runtime/src/svc_time.cpp` supports opt-in `NX_GUEST_UNIX_TIME` (Unix seconds,
0 through 4102444800). It advances with the existing steady clock and keeps
IPC/shared-memory clocks consistent. The host clock and steady clock are unchanged.
It requires nonempty `NX_BCAT_ROOT` and `RECOMPLAUNCHER_DATA`, and rejects
`NX_LAN_PEER`. These environment checks do **not** prove save isolation: launch
preparation must make and verify a separate save copy. Never use a normal save.

Current main `main_000A60B4` requires `nifm::IsNetworkAvailable` before the
network-clock task; `main_000A5F38` otherwise reports the clock unavailable.
Changing the guest date alone therefore cannot activate offline festival logic.
`patch_festival_clock.py` prepares a **private** generated `code_055.cpp` copy:
Only two exact-body-guarded timestamp functions (`main_00324388` and
`main_0032704C`) retain their original readiness calls, then accept the explicit
guest clock at those call sites. All other generated functions, including session
eligibility checks, remain unchanged. This is a local
mode adapter, not a claim of network connectivity or server authorization.
The network stub, clock-manager readiness state and event-data validation are
not changed. It is default-off and is not applied to shared generated sources
or the normal build script. Partial/modified patches are rejected.

The fixture executes patched current `main_00324388` (phase calculation) and
`main_0032704C` (validated-data/readiness update) with synthetic memory. Original
and enabled-offline paths pass all timestamp boundaries; invalid data remains
invalid. The regression fixture also executes unchanged `main_0032A500` and
`main_0032A5B8` with offline readiness and local time enabled: both return their
original unavailable results without reaching session-dependent callees. Current
parser `main_00324E88` copies validated times from `+0x238` through
`+0x250` to `+0x2d68` through `+0x2d80` and can adjust the start time. That entire
resource-validation/parser path has **not** been proven in a running festival.

The private two-unit build compiled `svc_time.cpp` and the adapted module, linked:

`v552/build/mods/local-delivery-20261221/candidate-festival-clock/sp2-v552-festival-clock.exe`

SHA-256 `e5aee30a3f1ff7ffdf1223716ad67e4f3ab7f931323296ce79f8693a5f8adbd5`.
Original objects, shared generated input, renderer/cache sources and previous
candidates were unchanged; BUILD.json records hashes and process/RAM gates.
The first approved attempt launched but exited before festival loading: Windows
error 487 prevented reserving the fixed guest heap `0x5000000000..0x5180000000`.
Stage `playtest-festival-20261221-034233/` records the fatal log and `RESULT.json`.
No game/driver remains; original and copied saves are unchanged. This is not an
activation result. A separately approved retry at
`playtest-festival-20261221-034526/` passed reservation but crashed during startup
with `c0000005`, guest LR `main+32a528`. The original adapter was too broad: it
overrode readiness in `main_0032A500`, allowing session-dependent code to execute
before the required object existed. That candidate is preserved for diagnosis
and must not be reused for festival tests.

The narrowed two-function correction passed the offline regression fixture and
linked separately:

`v552/build/mods/local-delivery-20261221/candidate-festival-phase-only/sp2-v552-festival-clock.exe`

SHA-256 `aebdab18b32b9414a3fad312121e08e9268a8491e6539c345047a45162b29f64`.
Only `svc_time.cpp` and a private generated-module copy were compiled. Original
objects, shared sources and older candidates remain unchanged. The approved run at
`playtest-festival-20261221-035451/` reached the title and normal daytime plaza,
confirmed by user screenshots, then closed normally. No FATAL/CRASH appears in
the final log; no game/driver remains. The original save is unchanged; only the
isolated test save changed. Startup/plaza regression passed, but festival activation
did not: logs confirm the guest clock and `bcat:u`, not successful event-file reads.
The final log hash and save checks are recorded in that run's `RESULT.json`.

Eight pinned Chaos vs Order archive files were downloaded to ignored private
`v552/build/mods/local-delivery-20261221/archive-us-4058/`, verified against Git blob
IDs and copied unchanged into sibling `bcat-us-4058/fesdata/`. `EVENT-4058.json`
records SHA-256 hashes. No event is installed into the normal game data or saves.

Next offline gate: trace delivery-cache readiness before another manual run.
Current `main_00006198` checks mode/account state through `main_000E23A0` and
`main_000E235C` before calling the BCAT mount thunk `main_01B06E10`; the delivery
enumeration/read helpers use this path. Their live state has not been captured.
Do not force broad readiness or session eligibility. Team selection, local session
creation and offline bots still need separate implementation/proof. No gameplay
approval remains active; no automatic launch, shutdown or relaunch is permitted.

### Read-only delivery diagnostic candidate

The new exact-body fixture executes unchanged `main_00006198` with 192 synthetic
mode/account/cache/result combinations plus its busy-storage retry. Mounting is
skipped for mode values 6/7 or above 10, or a signed state value below 1. Already
mounted state avoids repeated mounting; actual mount errors retain the original
failure fields. These are tested branch conditions, not captured live values or
proof of those fields' complete semantics.

`patch_festival_delivery_trace.py` instruments private generated copies only.
Exact-body-guarded probes observe the mount gate, delivery enumeration state entry
and festival-load result. `NX_FESTIVAL_DELIVERY_TRACE=1` enables logs; other values
disable them. Each diagnostic site logs at most 16 value changes, suppressing
consecutive duplicates. Site labels identify probes, not necessarily instruction
addresses. No guest memory is read by the logger, no CPU registers/readiness/results
are changed, and all existing checks/calls remain. The fixture passes with probes
off/on, verifies bounds and patch idempotence/rejection, and verifies composition
with the existing two-function phase adapter.

The isolated build compiled only private `code_000.cpp` and `code_055.cpp` copies:

`v552/build/mods/local-delivery-20261221/candidate-festival-delivery-trace/sp2-v552-festival-clock.exe`

SHA-256 `1370f1a7d8a0dd9c21e6edc4dbf8a87792ac35a76b7007053e4c4c909dc15409`.
Renderer/cache objects, shared generated input and older candidates are unchanged.
The approved diagnostic run at `playtest-festival-20261221-042846/` reached the
normal daytime plaza and closed normally, with no FATAL/CRASH. The original save
is unchanged; only the isolated test save changed. Final logs contain neither
delivery probe messages nor local BCAT file/directory opens. They do not establish
which gate failed: diagnostic dispatch/coverage and earlier initialization must
be verified offline first. The run's `RESULT.json` records the final log hash;
logs and caches are preserved. No game/driver remains and no launch approval is
active. Activation, local matches and offline bots remain unfinished.

### Earlier initialization diagnostic — closed, no activation

Offline inspection of `1370f1a7...` verified the executable's `nx_module_main`
table maps guest offsets `0x6198`, `0x328fc8` and `0x329314` to instrumented native
functions. Native disassembly confirms their probe calls. The absent logs are not
a missing-link explanation, but still do not identify a particular live rejection.

Original `main_00328AF0` constructs the loader callback table. Relocations at
`0x2d01b00`, `0x2d01b08` and `0x2d01b20` select first-check, download and festival
load. `main_00329FA0` starts at state 1. First-check `main_00328F88` calls
`main_00327D60`, then selects state 2 (`State::cDownload`) on true or state 3
(`State::cLoadVersus`) on false and updates its byte at `+0x80`. Original/traced
regressions execute both branches and preserve memory changes and registers.
This does not prove these paths ran during the plaza test.

Additional bounded read-only probes now observe constructor/start/first-check
entry, check result and selected state. No readiness, account, network or session
gate is forced. Six original/traced environment variants pass, including 192 mount
cases, busy retry and both first-check branches. Only private generated
`code_000.cpp`/`code_055.cpp` copies were compiled and linked:

`v552/build/mods/local-delivery-20261221/candidate-festival-initialization-trace/sp2-v552-festival-clock.exe`

SHA-256 `dfe457ae689ff5f57127db69dea300490415ae3bcd42a0bdc10c4d5967cb0704`.
Shared renderer/cache objects, shared generated inputs and older candidates are
unchanged. At link time no launch or save preparation had occurred. The build RAM
waiver does not waive the 7 GiB gameplay threshold. The subsequent approved run
`playtest-festival-20261221-044321/` reached the normal daytime plaza, then closed
normally without FATAL/CRASH. Two constructor probes were logged, but no loader
start, first-check, download/load or local event-file reads were observed. This
narrows coverage without proving a particular caller gate failed. Independent
process check confirms exit; original save unchanged, isolated save changed.
RESULT.json records log SHA-256
`93dcf6d9e15862cf8b16ff18d86c592190bf7ca08aec629f2787932a21dfe376`.
Logs/caches are preserved. No launch approval remains. Next: trace callers before
loader start offline. Activation, bots and local festival sessions remain unfinished.

### Offline loader-start and load-result regression

`test-festival-loader-start.py` executes ten unchanged, SHA-pinned current
`code_055.cpp` bodies against synthetic objects. Its 256 start cases cover input
copying, validity predicates, snapshot-before-reset ordering, all three reset
targets, the final state-1 request, exact owner/status memory changes and preserved
callee-saved registers/SP/LR. Three completion checks cover zero, nonzero and
unsigned-minus-one state values. The generated source is never patched.

Current `main_00329FA0` (SHA-256
`94649131091a757611d675d9b71742bb298c1d009f3aff139af07bdc20cebfcb`)
copies 13 input bytes into owner `+0x58`, snapshots available manager data, then
calls `main_00327C3C` before requesting state 1. The latter (SHA-256
`4b78499f08bb24150ff6fb41c22381bac92b25a73b9376826bc496a2d1ac805d`)
resets the manager targets at `+0x30`, `+0x38` and `+0x40` in that order. An
unavailable snapshot leaves its previous owner field unchanged, not zeroed.
This path requires initialized manager objects even when their data is invalid;
calling it directly is not a safe local activation shortcut.

Another 64 cases execute unchanged `main_00329314` (SHA-256
`45c1374a19c81f5c1821afae6e0278aa2e0f53cbaa73f7af12c7596c3fc7d14e`).
A successful load passes its resource arguments to `main_0032E1DC` then selects
state 6. A failed load with the version predicate set selects state 11. Other
failures set status 4 and owner result 2, call `main_0032A0D4`, then select state 0.
Special-stage 9999 handling and the phase-5/6 flag are checked without changing
the original branch conditions.

All checks PASS. Session eligibility, actual parsing, allocation and destructive
reset/resource callees are fixture stubs: these results do **not** prove real
resource lifetime, archive acceptance, local initialization or activation. No
production source, candidate, shared renderer/cache or generated input changed;
no game launched. Establish those real lifecycle/parser contracts before adding
a local initialization entry point or requesting another plaza test.

### Parent scheduler diagnostic — closed, no activation

Approved run `playtest-festival-20261221-151429` reached the normal daytime plaza.
Probes observed parent construction/start/update and state `3` followed by `0`;
the loader start was not observed. This identifies an earlier exit, not its precise
cause. User closed normally; independent process check confirms exit, final log
has no FATAL/CRASH and ends `window closed` (822 combinations checkpointed).
Original save is unchanged; isolated save changed. Log SHA-256:
`62b4e520c4614b4a21f18854e16e7dbd34c686219c165d6482e1d3fafc62c5c6`.
Approval consumed. Further gameplay needs fresh approval; investigate offline.

Offline follow-up executes the unchanged state-3 callback `main_0142B3FC`
(SHA-256 `a0427708eb534fa75bc2b50fb72431dd0634bcf0d7d0fc589a89c2e7c40fde51`).
Eight initial/pending/result combinations pass in all six original/traced fixture
variants. Initial entry calls `01948E00(player,0)`; later updates poll `0194962C`.
Pending requests stay in state 3. Completed requests check `019F286C`: false resets
the loader through `0032A0D0` and enters state 0; true enters state 4. Exact owner,
callback storage, saved registers/SP and boundary call counts are checked. These
connection operations are explicit fixture stand-ins; the live result/error was
not captured, so this does not establish its underlying cause or authentication
behavior. No production patch, candidate rebuild or gameplay followed closure.

The earlier plaza run observed two loader constructors but no loader start. The
new diagnostic observes their parent scheduler, without starting it or changing
account/network eligibility. SHA-pinned private `code_418.cpp` adds four bounded
sites: `0142B01C` construction, `0142B760` start, `0142B8BC` update and `0142B8C0`
current state. The last site logs the register loaded by the original predicate;
it adds no guest-memory read. Existing default-off `NX_FESTIVAL_DELIVERY_TRACE=1`
logging remains capped at sixteen value changes per site. No scene, readiness,
callback or session state is forced.

`test-festival-state-lifecycle.py` now executes ten pinned bodies, including the
original state predicate. Original/traced variants with settings `0`, `1`, `10`
pass the four callback cases, 48 parent start/update cases and seven state values.
Guest memory, registers, return values and diagnostic bounds are checked; modified
or partial instrumentation is rejected. Existing delivery/predecessor fixtures
also pass. Synthetic owners/callbacks still do not establish live initialization.

Private isolated build compiled only `code_418.cpp` and reused all previous
renderer/cache objects. Candidate:
`v552/build/mods/local-delivery-20261221/candidate-festival-parent-trace/sp2-v552-festival-clock.exe`
SHA-256 `e3e930f28c5457dfb7a3cecec3a055b73fc30057939041068577bc13778c3c36`.
Source/object guards passed; prior candidates remain unchanged. The closed run
distinguished parent construction, start, update and observed state.
This is a diagnostic, not Splatfest activation, bots
or local festival matches.

### Original scheduler lifecycle — offline contract

`test-festival-state-lifecycle.py` executes nine unchanged, SHA-pinned bodies:
`019F852C`, `019F8578`, `019F86C0`, the three `0142B8D0`/`0142B8FC`/`0142B928`
callback thunks and loader first-check `00328F88`. Four cases combine direct or
virtual member callbacks with both original first-check outcomes. They verify
entry/update/exit order, transitions initiated inside an update, stable-state age
increment, return to sleep, initial-state selection, exact owner writes and
unchanged callback storage/callee-saved registers/SP/LR. All pass.

The extension executes parent start `0142B760` (SHA256
`56bcd245c3eea673d15784860a6064c4b78ac02b2d82c938e126c275ae2c0fbf`)
and update wrapper `0142B8BC` (SHA256
`7a5780e7148c446f1bfcffd030d8b02f8ad73bc7b859deabe2d3bc941e5e9a14`).
Another 48 cases cover modes 0–11, both placement-check outcomes and two previous
states. Start copies three player snapshot fields, clears its own flag and selects
state 1 or 2 for modes 0–5/8–10, otherwise state 3. Mode 6 additionally calls the
player-update boundary. The real update wrapper then advances the original
scheduler once. Whole owner/player storage, callbacks, snapshot and saved registers
are checked. Player lookup/update, mode and placement checks are explicit stand-ins;
these numeric modes are not evidence of a live account or scene state.

Read-only current-image BL cross-references place the start calls at `014633DC` /
`014633F4`, and update calls at `01463FAC` / `01464120`, inside the large original
`0145B100` body (`code_421.cpp`). Its vtable reference is a relative relocation at
`02C6B7F0`. This identifies the owning dispatch path, not a safe local initialization
hook: no live object/thread/GPU preconditions have been established or bypassed.

The callback node contains distinct entry, update and exit member functions. The
scheduler invokes exit before changing state, invokes the new entry immediately,
and does not increment state age when an update changes state. A direct loader
call would not reproduce that lifecycle. Synthetic callback storage and callback
targets are explicit fixture boundaries; this is not a live scene/thread/GPU
lifetime proof or permission to skip account/network predecessors.

```powershell
python v552/tools/tests/windows/test-festival-state-lifecycle.py `
  '\\wsl.localhost\Ubuntu\home\hexa\sp2port-v552\gen\main'
```

Only this test and scoped documentation changed. No production/generated input,
shared renderer/cache, candidate or save changed; no game launched. A safe local
initialization point is still unproven, so another unchanged plaza test is not
requested.

### Offline predecessor regression — no new candidate or playtest

Current-version constructor `main_0142B01C` registers state callbacks for
`State::cProductPlacement`, `State::cAccountCheck`, `State::cConnectNetwork`,
`State::cSyncNetworkTime` and `State::cUpdateSchedule`. Relocation slots
`0x2d36878` through `0x2d368a0` select `main_0142B2A8`, `main_0142B2AC`,
`main_0142B354`, `main_0142B3FC`, `main_0142B494` and `main_0142B5AC`.
The last callback starts loader `main_00329FA0` only on its initial invocation.

The unchanged `main_0142B494` body (SHA-256
`864a8aaf1c9b5106dd0ce4dedf4532659cbf2479d6e80295495c90d2cb72d789`)
passes 512 synthetic cases. It selects update-schedule state 5 only after clock
start/poll completion, excluding modes 6/7, with clock readiness, nonzero account
state and either `main_000E249C` true or product-result field equal to 1.
Failed initial clock start selects sleep state 0. An unfinished poll does not
transition. Completed but ineligible paths reset the loader and select sleep.
These are observed branch conditions, not established meanings for every value.

The second loader-start caller `main_0148839C` is reached through another state
machine. Its unchanged clock predecessor `main_014882E4` (SHA-256
`7cade41cb03848a75474348aa0a067e0ddbb420caae5ccbb7b61ca56eed0d728`)
passes 16 synthetic cases: finished and ready selects state 4 (loader start);
unfinished poll waits; failed initial start or finished-but-unready selects
state 5. The latter resets festival/loader data; failed initial start does not.

Run `test-festival-delivery-gate.py` with the current generated-main directory as
documented above. All six original/traced environment variants pass the 192 mount
cases, busy retry, first-check branches and both new predecessor fixtures. They
assert exact owner-memory and callee-saved-register/stack preservation. Generated
bodies are hash-pinned and unmodified; only the existing synthetic test was edited.
No production-source edit, candidate rebuild or gameplay launch occurred.

The plaza log still does not reveal whether either predecessor was invoked or
which condition rejected it. Guest-only time does not satisfy network/account
eligibility, and the two-function phase adapter deliberately does not change these
checks. Do not repeat the same plaza playtest expecting activation. A safe local
initialization route, resource/lifetime checks and real event parsing still need
proof before another activation candidate. Bots and local festival sessions remain
unimplemented.
