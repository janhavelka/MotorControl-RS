# Public API and console coverage

This page maps the implemented library to the shared Arduino/native-IDF console.
Start with [1.2.0 scope and limits](releases/1.2.0.md) and
[getting started](getting_started.md). Complete ESS coverage is not claimed.

Both ESP32-S3 examples compile the same application and command inventory.
The installed core is independent of the console, runner and platform.
`examples/probe_cli/ProbeConsole.cpp` supplies command names, help, effects and
dispatch. Callback availability controls help and capability reporting.

The [stage 20 campaign map](reports/2026-12-29_ess_20.md) overlays the
stage 01 cases and companion records by image. Use `python scripts/hil.py
--plan` for the two historical joins and the separate rehearsal routes.
Synthetic results cover the host clients and graders only. They leave the
installed API, expected variant keys and historical evidence levels unchanged.
The staged B08 and verified-profile B08v rows retain separate refusals in
the rehearsal inventory. The wired 19 group controls have their own IDs.

## Installed API roles

The [homing review](reports/2026-12-21_ess_04.md) separates serial
completion, restore readback and input observation. The input-start
observer accepts function 11 samples. The owner refuses `arm home`
before traffic. No trigger or reference credit follows from that refusal.

[Cross-platform testing](archive/reports/ess_release_26_2026-10-05.md) qualifies the shared Arduino/native
IDF S3 paths for read/state/control, loaded capture, finite relative motion,
normal/fast stop and reversible lock-delay updates. Other entries retain their
individual unresolved/unsupported/unimplemented and fixture dispositions; S2
compile-only consumption does not create another qualified motor adapter.

The operation inventory classifies each installed free-function name within its
header separately from device obligations; same-name overloads share that role.
Run `python scripts/check_ess_operations.py --details`
to inspect all 221 source records, 135 named choices, producing operation routes,
classified helpers and named gaps. Member APIs are accounted below. Static checking reads production command
metadata and known leaf grammar; it cannot establish callback admission or
physical effects. Native console/application tests verify runtime parity.
Device rows use producing `cli_commands`; helper rows use local `cli_topics`
to identify related command families without claiming additional device access.
For the delivered parameter reads, single-field settings, active target pair,
interruption and homing operations, the checker also requires the exact owning API and lifecycle
symbols, with definitions in their reviewed source files. Getters, raw codecs,
declarations and commented-out bodies cannot replace those producers. This
bounded source check supplements the actual native/package link tests.

The inventory separates twelve implemented read-only status/alarm decoders from
setting and action choices. Routine reads give no activation credit.
The [image matrices](reports/2026-12-20_ess_01.md#release-evidence)
record only directly observed transitions for specific flags. The operation
ledger keeps the decoder checks separate. Raw DIP interpretation remains
unresolved. Reading a writable setting still creates no setter credit. The documented auxiliary INVALID value
is explicitly no-operation metadata, not a missing command to implement.

The checked inventory retains 221 records/242 words, 135 choices, 59 operation
rows (57 implemented, `home_zero_offset` in progress, `io_custom2_unresolved`
unsupported) and four named gaps. It accounts for 201 implemented reads and
zero missing readable-record implementations; 190 implemented writes, zero missing writes, three partial
write registers and no guarded pair write (wired bench 10 promoted the two soft-limit pairs and
wired bench 13 W0a the sixteen stored PT targets, signed by wired bench 21). Sixteen reserved records and two
unspecified-access records remain visible. Choice totals are 122 implemented
(including twelve decoders), 11 unimplemented/unresolved, one unsupported and
one no-operation value. These counts are implementation accounting, not full
device or physical qualification.

Seventeen checked host-only routes cover home, velocity, position-clear,
communication and persistence install/revoke, I/O install/inspect/revoke,
selected start-speed evidence, group inspection and installation, and
position limits. They create no register coverage.
Input functions 0-17 and output functions 0-5/9-10 use exact terminal facts,
intermediate-write validation and the ordinary `io set` route. DRIVE fields
consume separately installed configuration facts. The legacy passive subdivision
route remains. See [I/O](ess_io.md) and [driver settings](ess_driver_settings.md).

| Public role | Existing callable surface | Console relationship |
| --- | --- | --- |
| Typed device operations | ESS read/action/move/velocity/home/settings/communication/persistence preparations; common wrappers reuse ESS preparations | Producing common/profile routes call these functions through one application owner |
| Typed position profile | `buildReadPositionProfile`, `parsePositionProfile`, `buildWritePositionProfile`; application `submitProfileCandidate` / `copyProfileCandidate` / `releaseProfileCandidate` | `motion-profile read/inspect/restore/forget`, `stage ACC DEC RPM TARGET_W0 TARGET_W1 ORDER ADDRESS [model firmware]` and `start-speed NATIVE`; candidate/restore write only `0x0021/5`, start speed is separate; forget is local snapshot release |
| Sequencers | `next*`, `advance*`, `serviceVelocity`, settings write deadline and persistence verification | Cooperatively executed by the owner; inspecting a context is not a second device operation |
| Group members | Application `submitGroupMoves`, plan begin/add/submit, `configureGroupAxis`, `installGroupReference`, `inspectGroup`, `installGroupStartSpeedRelation`, `copyGroupResult` | `group plan` keeps assembly inert until submit. Each relative/absolute intent uses the same core producer with its member's units and evidence. `group start-speed inspect` and `group start-speed install` check one member on the motion declaration. Group axis/reference commands change host facts only. Wrapped group moves remain unsupported. |
| Observations | Checked `getIdentity/getConfig/getStateBlock/getVelocityParameters/getHomingParameters`, settings observations, `checkProbe`, `getHomeReference` | Terminal/result/status formatting uses retained evidence; reads and cached inspection remain separate |
| Host configuration | `validateAxisConfig/configureAxis/setAxisOrigin/invalidateAxisReference`; explicitly assumed bench units | Axis commands change host interpretation, with idle/reference/generation rules; no implicit device write |
| Conversion | Exact position/velocity preparation, numeric parsing and unit conversions | `prepare`, axis configuration and motion unit arguments; helpers need no separate device command |
| Metadata | Source catalogue, bounded indexed lookups, method descriptors, read/discovery capability queries, tuning parameter metadata, status labels | `caps`, `profile list`, `home methods` and help are local inspection |
| Raw codecs | Checked FC03/06/10 builders/parsers, CRC, access/length checks, paired scalar encode/decode | Used beneath typed paths; raw wire helpers do not count as semantic device coverage |
| Native remembered position intent | `PositionCommand::prepareRelative/prepareAbsolute`, raw `buildStartPosition` | `position interrupt ORIGINAL_ID` exposes the qualified exact stored-profile subset through `submitPositionInterrupt`; other native/raw routes remain API-only. Native success is ACKNOWLEDGED, completion NOT_OBSERVED. Ordinary CLI moves retain observation-aware preparation. |
| Diagnostics | `TrafficCapture`, traffic labels and checked ESS traffic decoder | `debug off/raw/decoded` observes copied owner traffic; display loss does not consume protocol bytes or retained outcomes |

`TrafficCapture` also exposes bounded member operations for caller-owned
diagnostic storage, copied TX/RX/event records, passive lookup and counters.
`Status` exposes pure result inspection. These member APIs have no independent
device-command obligation. Contexts and output buffers remain caller-owned;
the installed core performs no UART, clock, retry, queue, heap or logging work.

## Callable routes

| Surface | Console | Shared implementation |
| --- | --- | --- |
| Presence and inventory | `profile list`, `probe`, `discover` | Common `Discovery.h` inventory; ESS `Discovery.h` request/evidence and native probe functions, common forwarding routes; application `DiscoveryScan` |
| Identity/configuration/state | `read identity|config|state` | ESS `Reads.h` preparations, decoders and supplied-event sequence |
| Consolidated motor settings | `settings` | Typed configuration and position-profile reads, separate from remembered move preferences |
| Passive observations | `status`, `health`, `config`, `drv`, `memory`, `stats` | Cached application snapshots; no motor reads |
| Axis configuration and preview | `axis config`, `axis config set ...`, `axis origin`, `prepare` | `Axis.h`/`Units.h`; exact-number parsing and one conversion path |
| Explicit actions | `enable`, `motor-release`, `alarm-clear`, `position-clear`, `stop normal|fast` | Common action preparation and ESS `Actions.h` |
| Finite positioning | `moveby`, `moveto`, `move relative|absolute|angle` | Shared target preparation and ESS position sequence; simple commands refresh prerequisites |
| Stored position interruption | `position interrupt ORIGINAL_ID` | `submitPositionInterrupt`, independently retained original witness, existing owner settlement and `copyMoveResult` relation; no changed target, active staging or observed completion |
| Remembered intent and subdivision | `speed`, `accel`, `decel`, `subdivision [INTEGER|options]` | Speed/ramps are host intent until a move; subdivision uses the typed driver setter/readback |
| Velocity parameters | `velocity read [address]` | ESS `Reads.h` producing single-window read, copied raw observation and ordinary application submit/copy/release API |
| Velocity | `velocity` | Common target preparation and ESS velocity sequence; configured ramp words or the ACCELERATION ramp (`ramp-time` fact) |
| No-start parameter writes | `velocity jog set SPEED ACCEL DECEL`, `velocity restore SNAPSHOT_ID`, `home restore SNAPSHOT_ID` | Example setJogParameters, restoreVelocityParameters and restoreHomingParameters use installed FC10/FC03 codecs. Pin the source read and verify the same words. Neither triggered sequence substitutes for this session. |
| Homing auxiliary | `home auxiliary CHOICE` | One-field checked prior/FC06/readback API, all twelve stored choices; active-policy qualification remains independent |
| Homing parameters | `home read [address]` | ESS `Reads.h` single seven-word read, raw result, explicit interpretation/support and ordinary application submit/copy/release |
| Qualification routes | `home qualification install`/`revoke`, `velocity qualification install`/`revoke`, `position-clear qualification [install clear-semantics|revoke]`, `motion-profile start-speed relation`, `io qualification install`/`inspect`/`revoke`, `position limits set`, `communication qualification install`/`revoke`, `persistence qualification install`/`revoke` | Named facts to `installHomeQualification`/`revokeHomeQualification`, `installVelocityQualification`/`revokeVelocityQualification`, `installPositionClearQualification`/`inspectPositionClearQualification`/`revokePositionClearQualification`, `installPositionStartSpeedRelation`, `installIoQualification`/`copyIoQualification`/`revokeIoQualification`, `installPositionLimits`, `installCommunicationFacts`/`revokeCommunicationFacts` and `installPersistenceFacts`/`revokePersistenceFacts`; local, no register effect |
| Homing | `home methods`, `home qualification`, `home ...` | `installHomeQualification`/`inspectHomeQualification`/`revokeHomeQualification`, `submitHome`/`copyHomeResult` and ESS bounded sequence; only 1-14/17-30/33-35 implemented; qualification inspection performs no device operation |
| Driver and optional I/O | `driver read|set`, `io read|set` | ESS whole-candidate driver preparation and checked readback |
| Stored records | `segment position|speed|start INDEX read|set` | One indexed helper per real layout; no serial record trigger |
| Input-started motion | `arm position|segment|velocity|pv ...`, `arm trigger`, `arm inspect`, `disarm` | `prepareInputStart` and the application's arm, trigger and inspect calls; PT layouts `pin3` and `pt2-deadman` (X3 a dead-man stop, records 1-4), PV layouts `pin3` and `pv2-deadman`. The parser accepts `pv-pt-mix` but arming refuses both level and edge modes; `stop_input_observed` reports a stop input seen after the ON |
| Control and tuning | `control read|set`, `tuning GROUP read|set` | ESS typed parameter validation and common settings sequence |
| Commissioning/persistence | `communication ...`, `persistence ...` | Explicit public preparations and exclusive application sessions |
| Drive group | `group set|show|status|clear|wiring`, `group read state`, `group move relative ... [start staged|sequential] on-failure ...`, `group stop normal|fast` | `declareGroup`, `clearGroup`, `declareGroupWiring`, `inspectGroup`, `submitGroupStateRead`, `submitGroupMove`, `submitGroupStop`, `copyGroupResult`, `releaseOperation`; up to 15 members; per-member typed reads, the shared move-readiness rules, staging without a start and the ESS position sequence, and urgent stops; physical claims beyond the bench's three drives NOT RUN |
| Prepared-move staging | application API only | `stagePositionMove`, `copyPositionStage`: shared move preparation, one FC10 0x0021/5 write and one checked FC03 readback; the remembered words let `submitMove(..., MoveSetup::USE_STORED)` send only the start |
| Profile candidates | `motion-profile stage ACC DEC RPM TARGET_W0 TARGET_W1 ORDER ADDRESS [model firmware]` | `submitProfileCandidate`, `copyProfileCandidate`, `releaseProfileCandidate`: fresh prior read, shared staging owner and retained result; no start or prepared-move witness |
| [Active target pair](ess_pair_writes.md#active-target-without-a-start) | `target-pair update ADDRESS EXPECTED TARGET triggers-inhibited`, `target-pair restore ADDRESS SOURCE_ID triggers-inhibited`, `target-pair settle ADDRESS SOURCE_ID triggers-inhibited` | `submitTargetPair`, `copyTargetPair`, `releaseTargetPair` use the shared owner. Only order 0. No start, save or prepared-move witness. |
| Host session and wiring | `useaddr ADDRESS`, `host ...`, `wiring [x0..x3|y0..y1 unknown|unconnected|connected]` | Idle local target selection, explicit wiring declarations and settled UART tuple callback; no drive setting change |
| Local lifecycle | `result [ID]`, `release ID`, `cancel [ID]`, `monitor ...`, `stats reset`, `recover` | Non-consuming retained inspection, explicit release/cancel, finite polling, host recovery |
| Diagnostics/profile snapshot | `debug off|raw|decoded`, `motion-profile read|inspect|restore|forget`, `load ...`, `capture-read`, `experiment-read` | Installed traffic capture/decoder, typed position-profile codecs, D8 `buildExperimentRead`, bounded application adapters |
| Exception examples | `read exception 3|5|6 [address]` | `buildExceptionRead`, `parseExceptionRead`, `submitExceptionRead`, `copyExceptionReadResult`, `releaseOperation`; the three FC03 frames of function p11, one each; bench on `0x0029`: code 05 for `0x0020/32`, normal replies for `0x001C/1` and `0x0027/1` ([report](reports/2026-12-10_standalone_09_exception_examples.md)) |

`help COMMAND` describes exact syntax. Equivalent common, profile and simple routes reuse public preparations and the same application callbacks. Relative previews require an
explicit basis. Integers/rational values are checked before admission; a
generic bare-address setter is not provided. This inventory covers ESS. Discovery
also supports explicit LC57BK and TL57 selection. `flush` remains unavailable; recovery is the
explicit settled host discard path.

## Context and retained outcomes

All callbacks run in the cooperative owner task. Inputs are copied by admission;
borrowed result views last through synchronous formatting. Commands have host
correlation IDs, separate from operation IDs. Nine ordinary correlations and
four reserved ordinary-stop correlations and two group-stop correlations are
separate from retained operation storage. Two stop records are primary and two
reserve same-address fast escalation. Protocol 3 still advertises capacity 10.
Result/status inspection is non-consuming. Successful human-console results are
recycled before the next bus command only after both bounded output queues have
drained. Failed/uncertain results and explicit correlated/JSON/API results remain
retained; `release ID` frees their terminal storage after review. Storage ownership
is separate from motor ownership: a confirmed stop can settle interrupted motion
without erasing its uncertain historical result. Eight ordinary terminal slots
and reserved stop capacity keep storage bounded.
Counter reset and recovery preserve unread results, raw traffic, original tuple
and generations, and uncertain execution. They never replay a motor write.

`monitor` inspection and `monitor off` remain local during host faults or
configuration ownership. Off cancels the continuation and settles any active
physical TX. `recover` can interrupt work, but it settles TX/DE before discarding
RX and never resumes old queued work. Cancellation is not a physical stop.

`useaddr` requires idle work, disabled monitoring and no exclusive session. A
changed address advances checked binding/configuration generations, clears
dependent scales/origins/observations and marks the new endpoint's wiring
unknown. Unit preferences and historical results survive. Same-address
selection is a no-op. Delayed old-generation delivery cannot restore confidence.
The bounded identity cache holds the last successful typed identity, with its
explicit target. Reading another address may replace it; a selected settings
update then needs fresh matching identity evidence. Public preparations reject
the other target, and retained historical results remain unchanged.
An old saved motion profile cannot restore into a new binding. Explicit idle
`motion-profile forget` releases that snapshot without clearing uncertain
operations, transport faults or physical reservations; archive/restore originals
before discarding a snapshot that is still needed. Both bare and explicit ESS
routes use the same checked snapshot/restoration callback. The public builder
encodes valid caller-supplied profiles. The separate candidate route accepts
validated archives with fresh live reads, one immutable deadline and one retained
result slot. It never replaces the original snapshot with imported data. See
[candidate staging](ess_position.md#candidate-profile-staging).

An accepted five-word profile restore reserves the axis until matching readback settles it.
`restore_unsettled` remains visible after failed/uncertain transport and blocks
forget, rebinding and replay. After explicit transport repair, fresh configuration
and stationary reads, `motion-profile read` performs read-only reconciliation.
An uncertain write needs stationary evidence later than its delivery. Its raw
frame, UNKNOWN outcome, original deadline and configuration/tuple/binding
generations remain immutable while the new read has its own deadline/context.
Successful stored reconciliation does not manufacture an acknowledgement.

The active target pair has a separate retained source. Supply the expected
prior and target in signed decimal native pulses. Confirm external trigger
inhibition on every request. The update pins both checked prior words under
its operation ID. A change uses one FC10 at `0x0024/2` and an exact FC03
readback. An equal target needs no write. Use the update ID for a separate
restore after checking the candidate. Keep the write and readback results
when copying each outcome. Releasing a result cannot clear a pending return.
`target-pair settle` checks the pair by read only. It cannot prove a lost
acknowledgement or start a restore.

The five-word snapshot and active pair source reside in volatile application
storage. A controller restart loses them while the motor can retain its staged
parameters. The
[console integration report](archive/reports/ess_release_23_2026-10-05.md) records such
a bench case. Host files preserve exported words separately; importing a
[candidate](ess_position.md#candidate-profile-staging) still requires fresh
session evidence. File bytes never replace the drive-read original snapshot.

The local `wiring` command queries declarations or explicitly changes one
terminal's declaration while idle. It supplies operation prerequisites without
assigning drive functions or observing a voltage. Its changes have no device
read/write credit in the operation inventory. Input reports distinguish declared wiring (`unknown`, `unconnected`,
`connected`), assignment (`unresolved`, `disabled`, `assigned`) and observed
levels. Typed `io set x0 none`/`y0 none` use the same checked function setter
with documented value 0. Neither polarity nor unconnected wiring disables an
assignment, and disabled outputs do not promise an electrical level.

## Coverage and explicit gaps

[Finite scenarios](bench_scenarios.md) exercise these same typed routes
and retain strict result/parser evidence. Same-session restoration and candidate
staging are implemented. Their tests do not close the remaining native gaps
below or grant missing physical qualification.

[The complete inventory](reference/ess_rs_operations.json) retains every ledger
record and named choice. It separately classifies installed public helpers,
operation sequences, metadata, diagnostics and CLI routes. Helpers/builders are
not independent device actions. The checker rejects missing installed function
classifications and invented routes; native parity tests check actual requests.

The remaining gaps are tracked by feature, independently of hardware evidence:

| Area | Open obligation | Actual boundary |
| --- | --- | --- |
| Position | Native ignore-versus-interrupt position command | PARTIAL: typed bit-3 core and ordinary owner/app/CLI admit only qualified exact native stored retrigger, ACK-only, with independent retained results and stop priority. Broader staging/completion attribution remains evidence-gated. |
| Homing | Unresolved homing methods | 31 implemented, zero unimplemented, four unresolved (-4..-1); physical switch/index qualification remains separate from software support |
| Homing | Nonzero homing offset and additional paired-write forms | [Order 0 staging](ess_pair_writes.md) in `0x0031/6` supports qualified nonzero offsets. Order 1 and a standalone offset pair stay refused. |
| Tuning | Earlier collision entries `0x003B/0x003C` | Unspecified access; the D8 `experiment-read` reads `0x003B/2` as access evidence only. No ordinary read, write, meaning or alias to the later collision pair |

Unsupported torque/current motion and serial segment start remain distinct from
those gaps. Settings access does not establish those motion capabilities.
Physical qualification is separate from implementation. The original cross-platform
matrix covers positive relative moves and normal/fast stops on both S3 frameworks.
Later Arduino studies add absolute/simple-command checks and longer finite-motion
runs. [The four-hour study](reports/2026-10-07_rate_boundary.md) records 4,580 cases
in a restricted envelope, with broader high-speed failures retained separately.
[The default-boundary matrix](reports/2026-10-07_position_limits.md) adds 408 cases
and 68 above-limit rejections. These do not qualify every trajectory, negative
encoding, external fixtures, linear travel, continuous velocity or persistence.
The newest boundary matrix was not repeated physically on native IDF.
Independent shaft accuracy, electrical timing and thermal behavior remain
unmeasured. Historical I/O/segment write uncertainty and the shared-start
readback failure remain open; passing later reads do not resolve them.

## Strict coverage matrix

The [19 G0 crosswalk](reports/2026-12-28_ess_19.md#case-crosswalk) links
the selected-drive return, tuning inverse and PT one-edge checks to the
same owner on both frontends. The 23 revised exclusions per image cover
tuning, the ordinary start word, PT controls, group members, K2 and link
cases. The original observations and image-specific companions remain
unchanged. A verified inverse gives no activation or persistence credit.

[Stage 16](reports/2026-12-27_ess_16.md) updates 22 existing PT keys per
image. P3 checks this session's P1 and P3s checks P11. Slot and sentinel
checks now include return and restoration. P2r still tests refusal only.
P9, P10 and P9s remain plan-only. No hardware verdict changed.

[Stage 15](reports/2026-12-27_ess_15.md) brings both plans to 1,720 keys.
The two stage 02 pair checks now have a software route. Five new keys cover
the field and commands for update, restore and read-only settlement. All
seven remain NOT_RUN on both release images. Stage 12 owns the G2 check.

[Stage 11](reports/2026-12-28_ess_11.md) rechecked shared-bus failure and
restoration paths in host fixtures. Its camera and polling comparisons
use earlier images. Wired 19 motion, shared B1/B1p and member-failure
rows retain their per-image dispositions. The blocked G2 run needs the
member readiness evidence and compatible firmware before claiming motion
coverage.

[Stage 14](reports/2026-12-27_ess_14.md) had 1,715 keys per image.
Three retained Arduino member observations establish only the local
guard flags. The two new host routes, queued expiry, shared ON expiry,
R1 return and K1 preflight have simulation coverage. They remain
unexecuted on the release images.

[Stage 13](reports/2026-12-27_ess_13.md) brings both plans to 1,706 keys.
The historical Arduino drive 4 L1 refusal establishes only that local
decision. The binding-checked move, qualification deadline, two function 7
word checks and ON deadline have simulated coverage. Those five steps
remain unexecuted on the release images.

[Stage 05](reports/2026-12-26_ess_05.md) brings both plans to 1,700 keys.
The five additions separate X1 and X2 away travel, held-limit refusals
and each soft-limit flag. Arduino drive 4 has separate records for the
two flags, failed S4 session and failed home restore. The [05 review](reports/2026-12-28_ess_05_review.md)
adds the 27 December mode 0 flag observations and verified home restore
to the existing keys. The L1 refusal gives no limit-response credit.
Only the host refusals were tested for function 7 L5b and S5. No new IDF trial.

[Stage 04](reports/2026-12-26_ess_04.md) brings both plans to 1,695 keys.
Drive 4 method 33 and six-word restore have separate Arduino records.
Keep the interrupted search. The fresh switch regression remains blocked.

[Stage 03](reports/2026-12-21_ess_03.md) brings both plans to 1,693 keys.
The new drive 4 clear records separate wire acknowledgement, counter
readback and qualification expiry. Alarm-free clear, home and velocity
after Err5 have separate entries. Only Arduino has new bench evidence.

[Stage 02](reports/2026-12-20_ess_02.md) updated the same inputs to
1,685 keys per image. It separates signed endpoints, dynamic stops,
interrupt frame counts, arrival edges and pair-only restoration.
Only Arduino has new trials. Keep the original stage 01 counts as history.

The [stage 01 report](reports/2026-12-20_ess_01.md) links both release
plans, maps, companions, source extracts, results and exact commands. The
[reviewed crosswalk](reports/2026-12-20_ess_01/crosswalk.csv) in the
operation ledger fixes the complete ESS key set independently of the
image plan. Add or retire variants there with a reason and reconcile the
plans before assigning observations. A suffix names a distinct check.
Keep a single disposition per observation and list repeated trials under
the same key. Suffixes `#d2` and `-d2` denote address 2 and likewise for
other addresses. They cannot duplicate a disposition for the same variant,
image, address and level. Host facts, refusals and synthetic decoding use
local checks.

Run the [offline checker](../scripts/coverage_matrix.py) once per target
image. Freeze the expected variants before assigning results. Use the
[test fixture](../test/coverage_matrix_test.py) for a small synthetic example.

```sh
python scripts/coverage_matrix.py --strict --expected expected.json --cases cases.json --companion companion.json --json matrix.json --markdown matrix.md
```

The three JSON files have distinct roles.

1. **Expected** contains `image`, `fixture` and a `variants` object. Use
   the image SHA-256 and one `ID:KEY` entry for every operation record,
   choice and CLI command in the [inventory](reference/ess_rs_operations.json).
   Use the literal key, as in `read_state:AlarmCode.OVERVOLTAGE`. Append
   `#name` for additional variants, drives or levels. Each entry gives
   `gate` (G0–G3), `drive` (one address), `firmware`, `level` and either
   `case` and `step` or a precise `exclusion` reason.
2. **Cases** contains the same `image` and `variants` keys. Each entry
   repeats the planned `exclusion` or the `case`. A case without `trials`
   stays NOT_RUN. For an executed case, `trials` maps each trial ID to
   its `date` (YYYY-MM-DD) and `record` (repository-relative path to an
   existing record). For the ESS ledger use `path/to/records.json#TRIAL_ID`.
   Each cited JSON entry contains `source` (original report or log locator),
   `observed` (the measured facts or checked refusal) and `result` (the exact
   companion entry without its `record` field). Copy the reviewed facts from
   the source before assigning credit. Keep raw logs and images intact.
   With ESS observations, include `record_files` at the top level of the
   case map. Map each repository-relative extract path (forward slashes,
   without the fragment) to the lowercase SHA-256 of its UTF-8 text with
   LF newlines. Use `coverage_matrix.record_digest(path)` on the reviewed
   file. Every trial in each extract must be cited. An omitted failure or
   a changed extract fails validation.
3. **Companion** maps each trial ID to the observed `case`, `step`,
   `drive`, `firmware`, `image`, `level`, `date`, `record`, `verdict`
   and `keys`. List exactly the variant keys this observation supports.
   Give separate trials for different steps, levels or outcomes. Include
   a `reason` for FAIL, BLOCKED, INDETERMINATE or REFUSED. REFUSED uses
   the local level. Use an empty object when nothing ran.

Levels follow [bench records](../scripts/bench_records.py) and include
`local`, `sent`, `acknowledged`, `read back`, `drive-reported`,
`controller-timestamped` and `independently observed`. A local check,
transmission or ACK can pass its own trial without earning an operation
PASS. Readback proves the stored value only. The checker matches the key list,
plan, map, companion and cited result, including drive, image, level and
verdict. It cannot establish physical meaning or authenticate the original
log. Review each extract. For a new image retain the required keys, update
the SHA-256, fixture, cases and exclusions, remove all `trials` and
`record_files` entries and begin with an empty companion. Run strict validation before
and after the campaign.
Historical inventory states stay visible outside image roll-ups.

The [stage 06 review](reports/2026-12-26_ess_06.md) separates historical
PT displacement results from trigger rereads on later images. Count
P2r only as an absolute refusal. P3s requires its own P11 or P9s source
trials in the same session. No historical trial fills a release-image gap.

Omit `--strict`, `--expected` and `--companion` to display the
[November map](reports/2026-11-26_wired_bench_20_case_map.json). Its
operation defaults can show PASS for choices the run never observed.

## Position defaults and completion

`PositionLimits` is shared by native `PositionCommand` and observation-aware
`prepareMoveRelative/Absolute/Angle`. Supply the active drive subdivision in
command increments per revolution. The defaults are:

- At most 2,000 rpm.
- At most 50,000 command increments/s: maximum integer rpm is
  `min(2000, floor(3000000 / subdivision))`. The reason is a `stop normal` defect
  of firmware `0x0029` ([report](reports/2026-11-04_stop_normal_rate_ceiling.md)).
- Each acceleration/deceleration word is 100..2,000 native ms.

A failed check publishes no work and does not clamp the request. These are
conservative defaults tested on the ESS23-RS20 with raw firmware `0x0029`, not
universal vendor ratings. An explicit caller policy requires its own validation.
Raw codecs/profile/start builders validate their wire contracts only; they do
not enforce readiness or this operating policy. `USE_STORED` requires supplied
settings to match the drive; it performs no hidden read.

Native remembered commands report acknowledgement, not completion. Observed
moves require a new running-to-arrived/stopped transition. When the caller has
qualified feedback coordinates and a stationary baseline, two consecutive exact
endpoint/zero-speed/arrived reports can confirm a short move whose RUNNING phase
was missed. A position change alone, a start echo or an old arrival flag is not
completion. Unresolved completion requires a separate stop; it is never replayed.

FieldCore RS485 CLI/owner/backend remain read-only integration references.
Passive snapshots, explicit request correlation and bounded owner progression
are useful conventions. This console intentionally retains non-consuming
result inspection, explicit release and motor-write uncertainty independently
of FieldCore's sensor result/trace consumption and recovery policies. No
FieldCore types or sensor replay policy enter the reusable core.

After a possible start-speed change, ordinary moves additionally require the
callable application `installPositionStartSpeedRelation` and a fresh matching
full profile. Independent minimum-speed qualification is distinct from raw
stored observation and does not add a producing register route or coverage
credit. [Position relation contract](ess_position.md#native-position-start-speed-setting).
