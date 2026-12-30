# Finite Python bench scenarios

## Offline HIL replay

Use a console Python interpreter from the repository root.

```text
python test/hil_runner_test.py --replay-out build/ess20-example
```

This command creates a new directory with two simulated ESS selections.
Inspect each `selection.json`, `plan.json` and `run/campaign.json`. The
successful selection checks ten probes and one addressed fast stop with
fresh standstill reads on each member. The loss selection drops the first
stop terminal after acceptance and preserves the later steps as NOT RUN.
The demonstration exits zero when both expected outcomes match.

To prepare and execute a selection separately, use these modes.

```text
python scripts/hil.py --list
python scripts/hil.py --plan
python scripts/hil.py --prepare SELECTION.json --out PLAN.json
python scripts/hil.py --describe PLAN.json
python scripts/hil.py --rehearse PLAN.json --out NEW_DIRECTORY
```

Select one synthetic fixture (`sim-ess`, `sim-lc57bk` or `sim-tl57`) and
one framework (`arduino` or `idf`). Provide an image file and an ordered
list of case IDs with one JSON tape per case. The tape binds its fixture,
framework, image SHA-256 and case. Its exchanges record one expected TX
line and zero or more RX lines. The ordinary console parser and named
runner issue commands. A mismatch fails the step. The plan binds the
tape bytes, reviewed inputs and checked-out sources. Use a fresh plan
and output directory for each diagnostic run. Both `--describe` and
`--rehearse` rebuild the plan and reject any difference. Review the
ordered steps, per-member requirements, nested bounds, restoration
and omitted cases before running. A transcript supplies replies only.
It cannot add a command to the selected procedure.

For full owner transcripts, build the native targets and run the first
campaign below. Use the other commands for separate trial sets and K1.
Adjust the native build path and executable suffix for your platform.

```text
cmake -S . -B build/native -G Ninja -DBUILD_TESTING=ON
cmake --build build/native --target hil_arduino hil_idf
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --replay-out build/ess20-owners
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --controls --replay-out build/ess20-controls
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --trials --replay-out build/ess20-trials
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --limits --replay-out build/ess20-limits
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --comparisons --replay-out build/ess20-comparisons
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --trial ESS/wb12/H4/methods-24 --replay-out build/ess20-h4
python test/hil_campaign_test.py build/native/hil_arduino.exe build/native/hil_idf.exe --k1 --replay-out build/ess20-long
```

The harness first records the native fake UARTs. It calls the same
`hil.py` preparation and rehearsal modes for a lost D1 reply and a
separate diagnostic selection. Inspect `FRAMEWORK/failed.json` and
`FRAMEWORK/diagnostic.json`, the matching `*-plan.json` files and
`FRAMEWORK/{failed,diagnostic}/campaign.json`. K1 creates several GiB
of evidence per framework in both capture and replay. Use local storage.
Each selection uses its own exact executable hash. Never substitute a
board image for a native test executable.

For a single ESS trial use the exact synthetic route ID from `--list`.
`--trial` adds the initial checks and the W0b predecessor for W0c.
For `ESS/wb12/H9` supply one tape per `ESS/wb12/H9/choices-N` from
0 through 11. The helper records both offsets for each choice. Each
choice has its own trace budget, stop checks and verified restoration.
Selecting an individual choice earns only that choice's result.
Use the named sets for workloads and `--limits` for the separate L1 and
S4 mode 1 runs. If capture fails, keep the nested record under `capture`.
The helper cannot produce a positive transcript from an unsuccessful
trial. The two owners have separate image hashes and output trees.
The historical B08 staged case and B08v substitution remain excluded.
Wired 19 G1 and G2 do not supply those observations.
WB09 A11e also stays excluded. The reference console cannot correlate
switch time with position and following error. Keep both +100 failures.
WB05 F01 retains the three filter 100 IDs as preparation refusals.
The checked setter rejects 100. See [wired 05 N01](reports/2026-11-19_wired_bench_05_status_mapping_input_timing.md).

An ESS action selection starts with B01 on 1, 2 and 4, standstill on
each, WB19 D1, WB04 H06 and three addressed stop checks. Use `relations`
keyed by trial ID for the exact member, start word, configuration, layout
and labelled synthetic minimum and activation evidence. These test
inputs cannot establish an rpm limit or activation on the actual bench.
P4, P6 and P7 are synthetic controls only. Physical retrigger is refused.
The ordinary starting speed at 0x0020 has its own setter and inverse.
W0c requires W0b earlier in the selection. L1, PV6 and the active target
pair each run separately after the initial checks. S4 mode 1 runs alone
with `prior_l1` pointing to the closed L1 campaign directory for the same
source, fixture and image. The three prior trials are checked again.
Keep the original tapes, individual results and full L1 folder, including
the raw session and console transcript. A missing or changed file refuses
the follow-up. A new source revision needs a fresh rehearsal.
Use `--limits` to reproduce that admission and its failure controls.
The comparison selection covers H methods and choices, output timing,
input starts, L7, signed PT, velocity, tuning and an alarm trial.
WB16 G1 is refused because the host and firmware require incompatible
motion words for alarm clear. WB19 G1 remains a separate group trial.

Supply `relay_used` with integer totals for `relay1` and `relay2` at
least 120 and 500. The smoke adapter requires one velocity trial in
30 seconds. The fourteen individual `ESS/workload/control/NAME` cases
use a 120-second limit for one completion each. Neither earns duration
credit. Select `ESS/workload/K1` last after smoke. Provide one gzip
JSONL tape per expanded `ESS/wb20/NAME` in the plan. Each starts with
the four identity fields and contains timed TX/RX exchanges. All 14
segments need at least 2,100 active seconds each. PT runs last so its
relay use carries into the next selection's input totals. Preparation
reserves the maximum PT relay count allowed by the interval and duration.
Use the measured totals in the report for the next selection.

Select `ESS/workload/K2/standard` and `ESS/workload/K2/extended` after
smoke. K2 uses the stress client's typed request and reply stream with
a simulated clock, separate RAM and simulated reset events. The two
one-hour comparison mixes exclude home. The workload grader checks
health samples, stations, reset interlocks, completion and restoration.
Each reset case retains the input assignments and both stopped samples
for all three members in `reset_witness`. Check this separately from
`reset_profiles` and the selected member's profile. Inspect each segment's
`trace_overwritten` counter in the health result. The controller ring
can wrap during a long run. A complete host transcript cannot recover
missing controller observations or establish electrical timing.
Report the first failure even when a fresh diagnostic run succeeds.

Rehearsal exit 0 means the selected synthetic steps completed. Exit 1
means preparation or input verification failed. Exit 2 means execution,
grading or output retention failed. Argument syntax errors also use
exit 2. A started-step marker, trace and any completed step records stay
in the run directory if storage fails. An open marker means closure was
unconfirmed. Before each step the runner checks free space for the trace
and transcript plus 64 MiB for cleanup. The plan lists the threshold in
`evidence_headroom_bytes`. Concurrent disk use can still exhaust storage.
Use a new selection and verified initial state for a diagnostic run.
See the [case mapping and evidence](reports/2026-12-29_ess_20.md).

Check the [current fixture state](hardware_bench.md#latest-recorded-image-and-settings).
Drive 4 still needs [independent start-speed evidence](#selected-position-evidence)
before positioning.
Use [offline PT plans](#pt-segments-wired-bench-13) until stage 06.
Keep PV6 and USB saturation offline in the host queue. The
[PV6 cleanup checks](reports/2026-12-28_ess_07.md) feed the frozen campaign.
Never use deferred profile restoration or a controller reset to recover
move eligibility.

Follow the [current ESS gates](prompts/ess_driver/COMMON.md#gates-and-live-work)
before a live run. Defer hands-on work, including cable pulls and power
cycles. The `--owner-present` checks below belong to specific runners.

The [cross-platform qualification matrix](archive/reports/ess_release_29_2026-10-05.md) records
bounded combined load, owner-delay, result-pressure and finite feature campaigns
using these helpers. Its evidence archive includes exact plans and orchestration.
After a long phase or explicit recovery, refresh the prerequisites of the next
operation: settings require fresh identity for the current target generation.
A rejected admission is not permission to relax that check or replay a write.

`scripts/bench_scenarios.py` selects one finite experiment on the ordinary
firmware. Its default `quick` performs ten one-attempt probes, typed
identity/configuration/state reads and passive diagnostics. It sends no motor
write. Existing `bench_probe.py` feature checks remain usable; `bench_motion.py`
uses the same session/evidence owner. All use the existing strict `Console`
parser and public firmware commands. No second serial protocol engine exists.

```powershell
python scripts/bench_scenarios.py --list
python scripts/bench_scenarios.py --out build/bench/quick-new
python scripts/bench_scenarios.py --scenario position --phase forward --debug decoded --out build/bench/move-new --plan-only
```

`--list` and `--plan-only` open no port. Remove `--plan-only` to execute the
selected scenario. Every run reserves new `.json` and `.jsonl` files before
opening COM13; existing files are never overwritten. The wired-bench scenarios
use a run folder instead ([below](#wired-bench-scenarios-and-run-folders)). Use a different prefix for
a deliberate rerun and retain failures. Optional `--firmware FILE` records the
supplied image's hash; console version does not attest the flashed image.

| Scenario | Exact selection / limits | Cleanup and qualification |
| --- | --- | --- |
| `quick` | Default; `--count 1..100`, `--interval 0..1` seconds | Motor reads only; requires unloaded host |
| `observations` | Same bounded count/interval | Explicit state/health refresh and passive age checks |
| `load` | Explicit `--load WORK_US OWNER_DELAY_US CONSOLE_BYTES`; existing fixture bounds, count/interval | Require measured work/lines/service delay; retain measured window before restoring original host load |
| `configuration` | One typed configuration and I/O read | No settings write |
| `native-read` | `--native driver\|io\|control\|segment\|tuning`; `--native-args` use existing typed grammar | Reject setter arguments; inspect and release correlated result |
| `settings` | `--setting input-filter\|lock-delay --value N`; exactly one native-unit difference | Save raw group, refresh existing prerequisites, change once, read back, rebuild invalidated evidence, restore once and compare the complete raw group |
| `position` | `--phase forward\|absolute\|return`; selected `--address`, 100 native increments at 60 rpm, configured ramps | Same-session stop, fresh standstill and original profile restoration; absolute/return require the existing raw fixture window |
| `actions` | One explicit initially-enabled stationary release/enable cycle | Ends enabled; initial released state refuses before an action write |
| `stop` | `--stop-policy normal\|direct`; one finite 250-increment move | Require new RUNNING report, interrupted move result, stop and standstill, then restore original profile |
| `angle` | Explicit `--arguments` matching public wrapped-angle grammar; optional stop policy | Existing coordinate/firmware gates; one stop and profile restoration only after qualified standstill |
| `velocity` | Explicit public `--arguments`, finite duration and stop policy; timeout must include duration | Existing sign/ramp/stop gates; hardware execution remains unqualified. Typed raw parameter reads are available separately; these do not qualify velocity execution |
| `homing-prerequisites` | One caps/wiring/I/O check | No homing execution; method-specific admission still required. Existing explicit finite `bench_probe.py home` campaign remains available behind its gates |
| `discovery` | `--discovery` with existing bounded candidate/budget grammar; default selected ESS/current tuple | Require COMPLETE, retained findings and actual original host tuple/selection after restoration; incomplete scan fails without implicit recovery |
| `persistence-plan` | Explicit `--persistence-kind save\|factory-restore` | Local plan; no nonvolatile write or durability claim |
| `persistence` | Same explicit kind; existing backup/recommissioning gates | One deliberate action and verification; no replay, automatic restart or inferred durability |

Single-attempt scenarios report count 1 and reject `--count`/`--interval`.
Scenario-specific arguments cannot silently enter another scenario. No stress
mode sweeps setters, persistence or motion. `--address` is 1..247. The
`settings`, `position`, `actions` and `stop` scenarios first select that drive
with `useaddr`, as writes and moves apply only to the selected drive. They refuse
to change drives while another drive's profile snapshot still needs restoring.
`useaddr` resets the host's wiring declarations to the board table for a
listed drive, otherwise to unknown; declare the terminals of an unlisted drive
again before moving it. The tuning and control setters require a fresh
checked identity read of the selected drive reporting model `0x4EEA` and
firmware `0x0029`, the owner-confirmed ESS23-RS20 identity of drives 1, 2 and
4 (`ProbeApp.cpp` `exactModelQualified`, [13 November](reports/2026-11-13_multi_drive_settings_and_soak.md)).
Another identity is refused before TX. Corrected 18 November 2026: this
paragraph used to say the setters were qualified for node 1 only. The tuning
input-filter experiment also needs an input policy: fresh passive, unconnected
inputs, or four `configure` records. On the wired bench (X0-X3 connected since
18 November) pass `--input-facts configure`: before each write (the change and
the restoration, because the change clears the records) it calls
`bench_probe.install_input_facts`, which reads `read config` and `read state`,
installs one `configure` record per input with that read's function and
polarity and adds no fact. Without it, `--setting input-filter` refuses to start
on a drive whose terminals the board declares connected (or with an invalid
table), before any write. `lock-delay` has no input condition and takes no
`--input-facts`; the option cannot be combined with `--declare-unconnected`
([wired bench 03](reports/2026-11-18_wired_bench_03_connected_setters.md)).
Never pass `--declare-unconnected` on that bench. That option declares all six
terminals of the selected drive unconnected, after `useaddr` when the drive
changes. It is refused,
before any declaration or drive read (for another drive, after the local
`useaddr` and a `wiring` query), when the board table marks a terminal of that
drive connected, whatever its current source, so an earlier host override
cannot unlock it. It is also refused when the table is invalid or the `wiring`
reply lacks the board keys (an image older than
[wired bench 02](archive/prompts/ess_wired_bench/02_fixture_wiring_declarations.md)).
It is admitted with an absent table or an unlisted address. On the wired bench
images drives 1, 2 and 4 are listed with connected inputs, so it is refused
there. `angle` still runs on node 1 only. `--timeout` is a
finite command bound up to 60 seconds; existing operation/request deadlines are
unchanged. The reusable motion phases use their fixed five-second command bounds.

Examples of explicit qualified inputs used in the [scenario evidence](archive/reports/ess_release_24_2026-10-05.md):

```powershell
python scripts/bench_scenarios.py --scenario observations --count 2 --out build/bench/state-new
python scripts/bench_scenarios.py --scenario native-read --native segment --native-args position 15 read --out build/bench/record-new
python scripts/bench_scenarios.py --scenario load --load 1000 0 64 --count 10 --out build/bench/load-new
python scripts/bench_scenarios.py --scenario settings --setting input-filter --value 3 --out build/bench/filter-new
python scripts/bench_scenarios.py --scenario position --phase forward --debug decoded --out build/bench/position-new
python scripts/bench_scenarios.py --scenario stop --stop-policy normal --debug decoded --out build/bench/stop-new
python scripts/bench_scenarios.py --scenario discovery --discovery addresses 1 1 tuple 115200 8N1 requests 2 results 2 --out build/bench/scan-new
```

These are separate experiments, not a command chain to execute blindly.
The filter example applies only when the checked original value is 2 and the
existing passive/unconnected-terminal policy permits 2/3. Unknown wiring is not
overridden. Settings refreshes must observe the changed native group before
rebuilding dependent I/O/configuration evidence; otherwise cache invalidation
correctly refuses restoration. Lock-delay experiments obey the existing exact
model and stopped-state policy. A failed or uncertain update keeps its backup
and exact progress; the tool does not automatically restore an unknown update.

One session owns connection, debug selection and artifacts until cleanup ends.
Before/after snapshots contain fixed local diagnostics plus three explicit typed
read kinds (discovery uses passive snapshots). Local console configuration and
drive configuration occupy separate keys. CPU availability/percentages, resource
watermarks, capture/owner gaps, protocol/parser evidence, operation IDs and
latencies retain their original meanings. Missing workload evidence fails.
Successful probes also require the recorded request/reply bytes to agree with
the CRC, address, model window, decoded model and reported parser disposition.
Ordinary read/configuration/motion scenarios compare before/after configuration;
a deliberate factory restore instead preserves its changed readback.

The JSONL stream flushes each record and defaults to 20,000 records/16 MiB, with
a 1 MiB per-record bound. CLI maxima are 200,000 records/64 MiB. Capacity exhaustion,
short file writes and disk/flush errors interlock subsequent evidence/traffic.
The independent summary retains fixed snapshots, cumulative failure counts,
the last 16 campaign records and last 32 motion-command records; no unbounded raw
history is held in memory. Raw lines and traffic events stream incrementally.
Asynchronous debug display drops remain separate from protocol failures.

On failure, no new experiment work or success-only motor reads are issued.
Only passive diagnostics are collected while framing remains intact. An accepted
finite move may receive one preplanned stop; a stop already attempted is never
replayed. Standstill requires fresh non-running, alarm-clear and zero raw-speed
reports, using at most ten reads under one observation deadline. Stop/restoration
failure remains failed even if another cleanup step succeeds. Broken framing,
disconnect/restart, stale IDs or evidence failure leave cleanup unknown and
prevent reuse of that connection. Host recovery is a separate explicit operation.
An interrupted startup read also blocks further traffic. Failure while closing
the owned port makes the session fail; simultaneous work/startup and closure
errors retain the primary `error` and separate `owner_error`.

The [scenario audit](archive/reports/ess_release_24_audit_2026-10-05.md) records
these failure regressions and the repeated COM13 finite functional checks.

Uncertain movement is never retried. A volatile profile backup is preserved by
same-session restoration, but cannot survive a board restart. Historical archive
imports, missing native setters, switch-dependent methods, unsupported
pair writes and restart/persistence fixtures remain the named owning gaps in
[the coverage matrix](ess_api_cli_coverage.md). Functional reports do not become
independent physical shaft or electrical measurements.

The explicit read-only velocity-parameter campaign uses the same normal owner:

```sh
python scripts/bench_probe.py --port COM13 --log build/bench/velocity-read-new.jsonl typed-read --kind velocity_parameters
```

Confirm the actual bench device first. This reads the three JOG words, inspects
and releases the result, with no staging, start, save or automatic qualification.

For the six homing parameter records, use the same explicit read-only campaign:

```sh
python scripts/bench_probe.py --port COM13 --log build/bench/home-read-new.jsonl typed-read --kind homing_parameters
```

This reads seven words and inspects/releases their checked result. It does not
qualify or start homing; both offset words remain uninterpreted raw evidence.

## Wired-bench scenarios and run folders

Prompt 04 of the [wired bench set](archive/prompts/ess_wired_bench/04_bench_harness.md)
added five scenarios that each own one run folder. They replace the
18 November scratch scripts `io_map.py` and `y0_toggle.py`.

| Scenario | Work | Verdicts |
| --- | --- | --- |
| `input-map` | Outputs off and declaration check, then per output (`--outputs`, default all four): interlocked `bench on NAME --hold-ms` (default 2000), `read state` of drives 1, 2, 4, `bench off NAME`, `read state` again. No drive write unless `--change`. Aborts on an alarm or RUNNING flag | `declaration_agreement` (board table against `FIXTURE`, local) and `measured_map` (status bits against `FIXTURE`, drive-reported and controller-timestamped) are separate cases. `--expect-refusal OUTPUT` asserts an interlock refusal instead |
| `y0-map` | Drive 4: `io read`, `read state`, Y0 = 9 with the stated ASSIGN facts (`indicator either`), `--cycles` (default 5) custom on/off with `--phase-s` (default 3 s), Y0 back to 0 by the restoration plan; `debug raw` on | One `aux1` edge per custom write in the inverted sense, none for the Y0 writes (controller-timestamped); output status follows (drive-reported); edge timing reported, not judged |
| `baseline-compare` | Every baseline read of each `--drives` drive (61 per drive, drive selected first) | Each field equal, differs or unknown; differences listed per field |
| `baseline-capture` | Refuses with an output on, a drive running, alarmed or unreadable, or recovery required; then a fresh capture in the baseline schema | Values and dispositions against the committed file; `rebaselined.json` stays in the folder |
| `restore` | Optional case write `--change`; every baseline read; the restoration plan writes each differing planned field through its ordinary setter with stated facts, each read back; every read again | Acknowledged and read back |

**Interlock.** `bench_records.bench_on` is the only harness function that
sends `bench on` (also behind `bench_probe.py bench on`). Before the ON it
reads `io read` then `read state` of every drive the board table declares
connected on the switched terminal (the state last, so the motion and alarm
sample is the newest) and takes one `bench` view (the controller time `now_us`
and the outputs). The decision uses the nine I/O words (polarity in word 0,
X0-X3 functions in words 1-4) and the state. Declaration agreement and the
session's input agreement (`check_input_agreement`: `io read` against
`read config` on each drive, once per session, outside the age window) must
pass, and no output may be on. Each drive is decided by the first matching row:

| Row | Participant | Decision |
| --- | --- | --- |
| L1 | Missing, silent, unreadable, a read older than `max_age_ms`, unknown input/output/motion bits, or the interlock reads not the last bus traffic before the ON | Refuse |
| L2 | Alarm code or alarm flag | Refuse |
| L3 | Named running member whose fresh reads and pending operation match its address, operation ID, line, terminal function and polarity and intended effect | Admit |
| L4 | Running in any other case; on the whole line, any accepted operation still pending on the console other than the named running member's | Refuse |
| L5 | Switched terminal holds 7-13 | Refuse |
| L6 | Switched terminal holds 14-17 and the drive holds 12 or 13 | Refuse |
| L7 | Switched terminal holds 14-17 otherwise, or 0-6 | Admit |

Polarity relaxes no row. Freshness follows
[decision D14](archive/prompts/ess_wired_bench/README.md#decisions): ordering is the
primary guard. Between the first interlock read and the ON the console may send
only the interlock's reads (with their releases), one local `drv` and one
`bench` view; the reads must have consecutive controller operation IDs, `drv`
must report the last of them as the latest admitted operation, and with no
named member the owner has no request pending. Otherwise row L1 refuses. An
output already on, or any other pending operation (row L4), refuses too; since
wired bench 13 held selector outputs of a stated PIN layout are the one
exception, and a named selection member is row P
([PT segments](#pt-segments-wired-bench-13)). The
read age is a 1000 ms backstop: it runs from each read's request start
(`started_us`) to the bench view plus the host time after it, and after the ON
the reply's `on_us` gives the actual age; an age above the bound switches all
outputs off and fails. Prompt 08's firmware trigger applies the same rule and
bound to its own read times. Measured on 19 November: each `io read` takes
26-27 ms and each `read state` 24 ms on the controller, the console adds
38-52 ms between reads and about 51 ms to the view, so the oldest read is
about 420-470 ms old at the ON on three drives; the earlier 300 ms default was
not reachable. The cases LI01-LI15 in `test/line_isolation_cases.json` are the
shared truth table data for prompt 08.

**Run folder.** `--run-dir build/bench/YYYY-MM-DD_wbNN_slug` is created
exclusively before the port opens. It holds `scenario.json` (schema
`motorcontrol-rs/wired-bench-scenario/1`: image path and SHA-256, commit,
drives, terminals, commands, cases with `required`, `assertion` and
`required_levels`, named running members, write list, bounds, prepared stop,
restoration plan, planned left-changed fields, expected evidence, abort
conditions, cleanup, `max_age_ms`, stated facts), `session.jsonl` and
`summary.json` (from `run_recorded`), `console.log`, `baseline_before.json`,
`ending_reads.json`, `result.json` and scenario files (`input_map.json`,
`y0_map.json`, `traffic.json`, `restore.json`, `baseline_diff.json`,
`baseline_capture.json`, `rebaselined.json`). `--firmware IMAGE` is required;
the console still does not attest the flashed image.

**Result.** `result.json` (schema `motorcontrol-rs/wired-bench-result/1`)
names the prompt, slug, date, commit and image, each case with its verdict per
evidence level (PASS, FAIL, NOT RUN, BLOCKED, indeterminate; the last three
need a reason) and evidence paths, the restoration (`outputs_off`, written
fields with baseline, ending, `restored`, `uncertain`, storage and reason,
drives stopped/alarm/enabled, `port_closed`) and deviations.

**Checker.** `python scripts/bench_records.py check FOLDER` returns two
results and never edits the folder. Integrity: the folder is complete, both
schemas are valid, the image SHA-256 and commit agree in `scenario.json`,
`result.json` and the image file (recomputed when it exists), at least one
case, known verdicts with reasons, evidence paths exist. Session success:
every required case is PASS at each required level (an expected refusal passes
its no-ON assertion), every scenario drive is in the ending reads, stopped,
alarm-free and enabled as required, no uncertain write, every written field is
restored and read back or was planned as left changed before the first write,
outputs off, port closed. Exit 0 both pass, 1 integrity failure, 2 session
failure. Each scenario runs the checker on its own folder and passes only when
both results pass.

**Restoration.** `bench_records.restoration_plan` turns a write list into
ordered steps from the committed baseline: the field's ordinary route (its
`requires` not later than `--image-level`) with facts the scenario states,
I/O ordered so every FC06 intermediate passes the core custom-output
dependency, trigger functions (7-13) first, a start-speed word before its
relation. A null route is admitted only by an experimental record bound to the
image SHA-256, prompt, case, drive, FC10 window and a checked source read of
the run (prompt 10). `restore` writes only fields that differ from the captured
value and whose current value is known, reads each back, and stops at an
uncertain write without replay.

**Re-baselining.** The committed
[baseline](reports/wired_bench_baseline.json) changes only through
`baseline-capture --reason TEXT --prompt NN`. It reads every field fresh,
keeps each field's disposition (a null route is replaced only when the image
now admits one; a route's command takes the new value) and moves the old
header with every per-field change into `history`. Admissible reasons are an
intended persistent change (a save or factory restore in 17), a newly
delivered route, or an owner change to the fixture or drives; an unexplained
difference is a deviation, never a re-baseline. The new file is committed with
the report of the prompt that intended it. `compare` and `restore` always use
the committed file and refuse one whose latest history entry has no reason.

**Correlation.** `bench_records.correlate` reports COMMON Timing intervals on
the controller clock. For an output edge at GPIO time g, a drive's input
transition lies after the request start of the last `read state` sample with
the old bit and before the reply closure of the first with the new bit:
`[earliest - g, latest - g]`. Each `aux1` edge is reported against the request
start (TX record) and reply end (RX `end_us` with its uncertainty) of the
nearest FC06 to `0x004B`-`0x004F` on drive 4. A debug-record sequence gap or
an `aux1` overwrite inside a pairing window makes it indeterminate; an edge
before the reply end is a measured relationship, not a fault.

### Status mapping and input timing (wired bench 05)

[Prompt 05](archive/prompts/ess_wired_bench/05_status_mapping_and_input_timing.md)
added two folder scenarios. Both need `--image-level 05`.

| Scenario | Work | Verdicts |
| --- | --- | --- |
| `status-mapping` | Per terminal (`--terminals`, default X0-X3) on drives 1, 2, 4: function 0 where the power-up function is not 0; status off, interlocked `bench on` 2000 ms, on, off again at polarity 0; polarity bit 1 at function 0 (mapping `unknown`), the same reads, the inverse write; PIN function 14+t, polarity 1 with the measured class stated, the reads, the inverse write; the power-up function. Before every write: `useaddr`, `io read`, `read config`, `read state`, a `bench` view and the prompt's preconditions (outputs off, no function 7-13 on any drive, other inputs 0, terminal t at its predicted bit). An uncertain or ambiguous write stops all stimulus and writes, reads once more and reports the field uncertain. `--mapping-cases record` runs M05 and N01 against the built-in record instead | M01 status follows the output at polarity 0; M02/M03 one class (`after`, `before`) on every terminal and drive at function 0 and PIN; M04 I/O words equal the baseline. `status_mapping.json` keeps every raw status word |
| `input-timing` | One `--filter-value` (prompt 05 candidates) on `--address` (default 1): the filter written through the CONFIGURE path and read back; `--delay-trials` (default 20) interlocked `mosfet2` 200 ms pulses; `--width-trials` (default 10) per `--widths` (default 1-50 ms); `--compare-relay` adds `relay2` (X1) against `mosfet1` (X0) at filter 2. Each trial reads the observed drive last in the interlock, then polls `read state` back to back (`--poll-depth`, default 2; 05 used 1) until 300 ms after the expected OFF (at most 1300 ms when the pulse is not back at 0), with one random pause of 0-80 ms after the first sample (`--phase-seed`). `--traffic off` turns `debug raw` off. The filter is restored from the baseline | F01 filter read back; F02 on/off intervals of every trial (indeterminate when one is missing); F03 per width observed, missed (instant gaps below the pulse width over the pulse and the measured off delay) or indeterminate; F04 relay against MOSFET. `input_timing.json` keeps every sample |

The input-status sample of a `read state` is its `0x0008` step: request start
(`attempted_us`) and reply closure (`latest_us`) from the operation reply, on
the controller clock. These are the same times the traffic records carry, and
every poll's reply is complete, so a dropped `debug raw` display record does
not remove a sample. `bench_records.timing_trial` gives the intervals, the
poll spacing and the width class.

### Outputs (wired bench 06)

[Prompt 06](archive/prompts/ess_wired_bench/06_outputs.md) added the `outputs`
scenario (`scripts/bench_outputs.py`). Use `--image-level 06` or later and
select one case per folder with `--case` (O1 through O9 or O7h).
`--repetitions` overrides the default count. The current runner refuses
retired experiment cases O10 and O11 before opening the port.

| Case | Stimulus on drive 4 | Verdicts |
| --- | --- | --- |
| O1, O2 | Y0 = 9 (and polarity 1 for O2); custom bit 0 on/off per cycle | One `aux1` edge per write in the stated direction; `0x0009` bit 0 class (`after`, `before`) |
| O3 | Y0 = 0; reads at polarity 0 and 1 | Level recorded |
| O4, O5 | Y0 = 2 (O5 polarity 1); ±1000/±3000-step moves at 60 rpm, O4 adds a `stop fast` 0.8 s into a +3000 move | ON at start, OFF at completion or stop; no missing or extra edge |
| O6 | Y0 = 4; moves, a `stop fast` short of target, `position-clear` | Set/clear events against `0x0007` bit 0 |
| O7 | `home auxiliary 7`, Y0 = 3; `home 35` only when HOMED is clear, then repetitions of a ±200 move and `home 33` | Set/clear events against bit 1; the homing words are restored by `home restore` from the pre-run read |
| O7h | Y0 = 3, auxiliary 7. After a ±200-step move, verify stationary and HOMED away from zero, then request `home 35` | Measure one Y0 off/on pulse through `aux1`. Independently check HOMED, zero position, standstill and no alarm. The pulse alone cannot prove renewal of the HOMED bit. |
| O8 | Y0 = 5; one setup release/enable cycle, then `motor-release`/`enable` with 1 s waits | Numbered cycles each require a matching edge and bit 4 transition. Keep the setup pairs and unmatched transitions in `events.setup`. See [stage 03](reports/2026-12-21_ess_03.md). |
| O9 | Threshold 1 by the CONFIGURE route, Y0 = 1; 2000-step move (alarm 5), 2 s wait, `recover` when required, `stop fast`, `alarm-clear` | Edge inside the no-reply interval; OFF edge at `alarm-clear`; never resends the move |

Every run reads I/O and state and writes Y0 through the ordinary route with the
stated facts (`indicator either`). It keeps `debug decoded` on and records
setup and restoration writes as their own rows, so their edges are not counted
against a stimulus row. Each edge is reported against three times: the
matching write's TX request start, its reply end (both from the debug copy,
which drops records), and the closure bound from the operation's own evidence.
The drive's transition bracket is [request start of the last sample with the
old value, reply end of the first sample with the new value] relative to the
edge, and overlap is reported as a relationship. `outputs.json` keeps the
edges, writes, samples, rows and analysis. Restoration begins with the
prepared `stop fast`. The plan covers the profile for motion cases and
`home restore` for O7 and O7h. A lost read, changed binding or
different original ends the attempt. Keep the saved snapshot and the
selection. A confirmed stop and standstill must precede the one inverse.
The remaining plan can only verify profile words. O7, O7h and O9 cannot
use a replacement snapshot to continue after recovery.
Check the per-level verdicts in `result.json`. Older summaries could mark
the workload verified even when a required level was indeterminate.

For outputs, stop inputs and alarm trials, require a checked stop and two
consecutive alarm-free, non-running reads at zero speed with both feedback
words unchanged before restoration. With unknown word order, `raw_position`
is a placeholder zero. Compare `position_words` directly. After a planned
enable, wait for the guard and verify the enabled state and stable feedback
again. Keep any position change visible. An unconfirmed stop blocks
restoration. Never repeat an uncertain enable or clear in cleanup.

### Stop inputs (wired bench 07)

[Prompt 07](archive/prompts/ess_wired_bench/07_stop_release_inputs.md) added the
`stop-inputs` scenario (`scripts/bench_stop_inputs.py`). It needs
`--image-level 07` and runs one case and one X3 function per folder:
`--case S1`..`S9`, `R1`, `R1s`, `R2a`, `R2b`, `R2d`, `R3`, `G1`, `G2` with `--function 4|5|6`
(the case table lists the admitted ones) and `--repetitions`. S8 adds
`--deceleration 100|1000` and `--stimulus input|stop normal|stop fast`; S7
`--sub a|b|c|abc`. S9 takes `--widths`. Older group runs used
`--leave-profile` between cases. Live use now refuses before opening a
port. For group G1/G2 supply [member evidence](#group-position-evidence)
for the planned X3 function and keep each original profile through cleanup.

| Kind | Cases | Per trial |
| --- | --- | --- |
| move | S1, S2 (absolute), S8, S9 (widths), R2a, R2b, R2d | profile read, `io read`/`read config`/`read state`, the move, `read state` until RUNNING, interlocked `mosfet2` pulse (or the S8 serial stop at the same time), samples through the hold and 2 s, terminal, prepared `stop fast` |
| velocity | S3 | snapshot `velocity read`, `velocity qualification install rpm ramp inputs`, 30 rpm 1000 ms, pulse as above |
| home | S4 | snapshot `home read`, `home auxiliary 7`, `home 33`/`34` at 30 rpm search, pulse during the search |
| held | S5 | group set, CONFIGURE records, pulse 3000 ms, then move, velocity, `home 35`, profile stage, staged and sequential group moves, each refused with its reason and the debug traffic counter unchanged |
| race | S6 | the interlock's own reads (input inactive), pulse 3000 ms, a move on that read |
| release, enable | R1, R1s, R3 | Stationary drive. R1 and R1s use Y0 = 5 with one setup release/enable cycle. |
| serial | S7 | deceleration 1000 ms: (a) `stop normal` then the pulse, (b) pulse then `stop fast`, (c) `stop fast` while held |
| group | G1 (staged), G2 (sequential) | X3 on 1, 2 and 4; every member named; `group stop fast` if motion continues |

The interlock names the running member with its `io read` from just before its
operation, because the firmware refuses that read during the operation
(`axis_conflict`; row L3, `bench_records.named_io_problem`). Each trial is
classified by `bench_stop_inputs.classify` (Implement 3): motion seen after the
start and before the ON, the input bit or a Y0 edge, the first stopped sample
bracket, stopped short, no further start, no completion, fault or earlier
safety stop; otherwise `indeterminate` with the missing witness named.
`stop_inputs.json` keeps every trial, sample, edge, refusal and restoration.
A homing snapshot is the first checked read after the drive is selected: the
firmware pins that read, later reads rotate through seven slots, and a later
`useaddr` makes every snapshot stale.

### Input-started and interrupted moves (wired bench 09)

[Prompt 09](archive/prompts/ess_wired_bench/09_input_and_serial_starts.md) added three
folder scenarios on `scripts/bench_input_starts.py`, each taking `--cases` in
order and `--image-level 08` or later: `input-start-single` (A1-A11, drive 4),
`input-start-shared` (B1-B3, drives 1, 2, 4 as one group) and
`position-interrupt` (I1–I4 and controls I3K, I3N and I1R). Interrupt
trials check the three drive identities and pin the drive 4 profile.
Copy both terminals before release. Check the independent fast stop,
repeated stationary feedback and exact profile restoration before the
next trial. Failed cleanup holds drive selection. Use separate folders
with 64 MiB and 200000 records.

Score the endpoint from two separate, stationary ARRIVED samples after
the marker. A retrigger needs a full checked FC06 acknowledgement. It
does not establish completion. I3N needs a transmitted request. For I4
score both forms and the inverted Y0 arrival edge on aux1 separately.
The retained `interrupt_tx_us` is the controller clock sample before
requesting the interrupt. A refusal also has this marker. For the sent
count, bracket the window with consecutive traffic records and require
at least one record inside it. Each TX inside must be complete, with
matching length, valid hex, CRC and ESS request shape. Tagged TX records
must identify both the ESS profile and raw mode. Compact controls without
either tag still need the same wire and coverage checks. Count FC06
writes to the selected drive's `0x0027` with bit 0 set. Lost records
or an undecodable TX leave a lower bound. An observed excess still
fails. A refusal needs complete coverage to establish zero starts.
Keep this verdict separate from acknowledgement and motion. See
[stage 02](reports/2026-12-20_ess_02.md) for run commands and limits.
`--repetitions` overrides the case runs (pilots). Live input-start series reject
`--leave-profile`. The flag is for historical plan comparisons only.
Limits and interrupt plans still reject it. For shared starts use one
[qualified layout](#group-position-evidence) per run. Pass `--evidence-mib 64`: three-member
session views are about 5 kB each. Each armed trial or unarmed pulse starts only with 3 MiB
and 5000 records of evidence left; long series also need `--evidence-records 200000`.

Every case starts from a named state (`STATES`): NA-abs, NA-rel, NA-X3, NB,
NB-X3, NC and NC-Y4. Entry writes only the differing fields through the planned
ordinary routes with the stated facts (function 7 removed first, then X3, Y0,
`0x0050`, function 7 last), reads each back, takes the session-level io/config
agreement while no drive is reserved, and runs the shared line check (fresh `io
read` of 1, 2, 4 against the state; no drive outside the state's members with
7-13 on X0 or X3). An armed trial then runs the documented reference sequence
(`bench_input_starts.reference_reads`: the profile session stays open), arms,
checks the non-members again, sends `arm trigger`, compares the firmware's
isolation rows with the state, and polls `arm inspect` and `bench` until the
session is done; continued motion gets `stop fast` (`group stop fast` for NB).

Unarmed pulses go through `bench_records.bench_on` with a named member: a
*start member* (`effect position-start`, row M, stationary with function 7) for
the deliberate D13 starts of A3 and A10, a running member (`fixed-length`, its
pre-start `io read`) for A11, and *session members* (the firmware trigger's
`0x0040/5` words, the session phase `observing`) for the X3 stops of A7 and B3,
because an armed drive refuses its own `io read`. `input_starts.json` keeps
every trial, the session views, edges, samples and the restoration.

Case `E1S` of `input-start-single` is wired bench 19 E1 (HW-15); `E1` stays
wired bench 09's serial-endpoint diagnostic. It needs a measurement image built
with `MOTORCONTROLRS_ENABLE_WAIT_MS` (see the
[enable wait](ess_actions.md#standalone-enable-wait)): before any write it reads
`version` and refuses when `enable_wait_ms` is missing or longer than the
smallest requested delay, and it records that value. Drive 2 runs in state
NA2-rel (function 7 on drive 2 X0 alone), then drive 4 in NA-rel. For each drive,
variant (`released`: release first; `enabled`: an enable to an enabled drive)
and delay 0.2-1.0 s in 0.1 s steps it takes the fresh reads, sends `enable`,
reads state, arms a relative +/-500 move once the image's wait has passed and
sends `arm trigger mosfet1 50` at the delay after the enable ACK on the host
clock. Each trial records the measured delay as [ON - ACK latest, ON - ACK
earliest] and the class `moved` (attributed), `ignored` (no start; reconciled by
`stop fast`) or `other`. The table per drive and variant gives the bracket
(latest ignored, earliest moved]. It is report-only: a second start,
unattributed motion, a drive fault or continued motion fails; a refused or
untimed trial, an unclassified outcome or overlapping brackets leave it
indeterminate. The arm stages `0x0021/5` again after the enable, so the start
follows that staging as well as the enable.

### Paired values (wired bench 10)

[Prompt 10](archive/prompts/ess_wired_bench/10_paired_value_encodings.md) added the
`paired-values` scenario (`scripts/bench_pairs.py`, also
`bench_scenarios.py --scenario paired-values`). It runs one `--case` per run
folder, which must be a `wb10` folder (`build/bench/YYYY-MM-DD_wb10_slug`), and
takes `--firmware IMAGE` and `--commit TEXT` instead of `--image-level`.
`--home-snapshot ID` names the binding's pinned home read for E2R.

| Case | Image | Work |
| --- | --- | --- |
| P1 | Experimental | Drive 4 at `0x0019` = 0: positive limit `0x00010002`, negative -500, read back, restored |
| P2 | Experimental | Drive 4: the sixteen PT pairs [n, `0x1000`+n] and segment 1 -500, read back, restored |
| P3, P3D | Experimental | Drive 4 at `0x0019` = 1: position words, P1's positive limit and P2's segment 1 (storage); P3D three spaced state reads and a profile read per order |
| P4 | Experimental | Drives 1 and 2 at order 0: P1 limits and P2 segment 1 |
| E1 | Experimental | Drive 4, method 35 with auxiliary 6: offsets +500 and -500 at order 0, +500 at order 1 |
| E2 | Experimental | Drive 4, method 35 with auxiliary 3, only after an unambiguous E1 |
| E3P, E3N | Experimental | Drive 4: home 35/auxiliary 7 to 0, limits +300/-300, `0x0018` = 1, 30 rpm velocity for 1000 ms in each direction |
| RB, E3X, E2R | Experimental | Restorations: PT and limit pairs back to the 01 baseline words; the soft-limit flag exit of an interrupted E3 trial; the interrupted E2 run |
| R10 | Production | Drive 4: `driver set positive-limit`/`negative-limit` +300/-300 and back to [0,0], decoded reads, home 35 with auxiliary 6 and offsets +500 and -500 from a HOMED-low start, `driver experiment` refused before TX |

Experiment writes went through the experimental image's named admission
(`driver experiment`, decision D4). This is historical: wired bench 13 removed
the experiment builder and its admission, so every image built since refuses
`driver experiment` and the experimental cases run only on the recorded wired
bench 10 images. Restoration uses the exact words of a
checked read of the same drive taken before the first write (D7) or the
ordinary routes; from image level 10 the restoration planner also uses
`driver set positive-limit|negative-limit VALUE` for the limit fields. An
uncertain write ends the case and nothing is replayed. `pairs.json` keeps the
case data; `result.json` and both run checks follow as for the other folder
scenarios.

## Wired soak and stress results

The [ESS qualification assignment](prompts/ess_driver/12_qualification.md)
compares two different workloads. K1 uses `scripts/bench_soak_wired.py`.
K2 uses the standard and extended mixes in `scripts/bench_stress.py`.
The wired tool rejects `--case-id K2`. Older versions used that label for
the K1 case list.

Select cases explicitly. The default list spans incompatible position
layouts and fails the plan check. The `smoke` label alone retains
the default 3600 seconds. For an eligible smoke check specify `--case-id smoke --cases 1`, one
case with `--only`, a short explicit `--duration` and the cumulative
relay totals. Apply the [qualification gates](prompts/ess_driver/12_qualification.md#bench-procedure)
and verify the actual case count and cleanup.

Both runners require a finite positive `--duration` in seconds. Without
`--cases`, at least one case and the requested active time must complete.
With `--cases N`, reaching the time bound before N completions fails the run.
Check `ended`, `active_s`, `duration_met` and actual counts. A successful
count-limited segment can be shorter than the requested duration. Keep
smoke runs and diagnostic repeats separate from campaign totals.

K1 records the segment in `soak.json`. Evidence headroom or relay budget
exhaustion ends the segment unsuccessfully. After an interrupted group
plan, the return requires an accepted plan, cancellation of every member's
move, a checked stop for each member and two stationary samples per drive.
An exit code of zero also requires both integrity and session PASS
from `bench_records.py check`.

### K1 segments and case evidence

Cover all 14 cases in separate segments. Select one compatible set
with `--only`. A position segment uses one X0–X3 layout per drive.
All runs need the current relay totals and enough evidence space for
the next case, its stops and cleanup.

| Case names | Required proof |
| --- | --- |
| `start_absolute` A1, `start_relative` A2, `start_group` B1, `group_stop_armed` B2 | Functions `[7,2,3,0]` on each participating drive. Verify staging before the edge and restore each original profile before leaving that layout. For both B2 policies, each stop ID must follow the group operation ID and match that member’s final observation. |
| `stop_input` A7 | Drive 4 uses `[7,2,3,5]`. Require the X3 observation between pulse onset and completion, even for short travel. |
| `interrupt` I1, `group_relative_staged`, `group_relative_sequential`, `group_absolute_staged`, `group_absolute_sequential`, `group_stop_normal`, `group_stop_fast` | Baseline `[1,2,3,0]`. Keep the original through the interrupt or both plans. Require renewed readiness before a return. |
| `velocity` | Drive 2 or 4. Check the three-word snapshot, timed stop and independent readback. |
| `pt_trigger` G1 | Use the [PT procedure](#pt-segments-wired-bench-13), including the exact return, 16 records, profile, mode, PIN layout and relay2 budget. |

For A1, A2 and B1, match the completed session and each member's
stage ID, words and expected travel to the arm. Require a known
position and finite stop. A member without an established stage may
only be checked against its original profile. For serial groups,
check fresh settling reads on the same binding and serial generation
after each plan or stop. Cleanup stops must follow the return's last
settling read. An interrupted addressed stop still leaves the other
members eligible for their first stop while the console is synchronized.

Velocity and PT can also accompany a compatible position segment.
Use [group position evidence](#group-position-evidence) for positioning.
For repeated PT cases supply `--pt-relations PATH` separately, in the
same JSON array format for all three possible drives with X0–X3
`[12,14,15,16]`. A single case still needs any evidence required by
the current drive. Missing measurements exclude the affected cases.
Never reset to clear a readiness refusal. The legacy `--recover`
selector requires a clean baseline and a single smoke case.

Check `cases.jsonl` for `credited`, errors, case-specific sources and
receipts (`start_case`, `profiles`, `group_trials`, `group_stops`,
`velocity_case` or `pt_case`), final `layout`, `standstill` and
`outputs_off`. Keep `plan_check.json`, `health.jsonl`, incident files,
the session traffic and `soak.json` together. In `result.json` check
`restoration.fields` for the latest profile and velocity changes.
An earlier case's readback cannot clear a later uncertain change.
The final comparison verifies the baseline. Unresolved work holds the
selection and fails the segment. Reconcile from retained evidence
before a new session.

The [multi-drive follow-up](reports/2026-12-27_offline_followup.md#multiple-drives)
also covers wired 19 G1–G4 and the separate R1 run. Bind each reference
to that member's latest motion and feedback read. For R1 check the full
six words after the one-member +500 move before moving the selected drive.
Verify that snapshot and the original profile separately before selecting
another drive. A verified profile does not renew revoked start-speed evidence.
Use the [stage 11 controls](reports/2026-12-28_ess_11.md#offline-controls-and-changes)
for the separate move and stop terminals. Match the requested stop policy,
binding and operation IDs. Retain the first and last samples for each
drive. Require two consecutive, distinct reads after the operation on
the same binding, RUNNING clear, zero speed and at most one count of
settling. For shared B1/B1p check each settled endpoint against its own
baseline plus the requested change. Standalone trials require an exact
match. K1 keeps its two-count tolerance. End the case on a failed stop,
failed settling, endpoint mismatch or unexpected refusal.
The [recorded spreads](reports/2026-12-28_ess_11.md#retained-physical-results)
apply to three bench drives. The application stores up to 15 members.

## Group position evidence

Drive 4 lacks a measured minimum and activation evidence for word 30.
Exclude its position trials under
[11](prompts/ess_driver/11_bus.md) and [12](prompts/ess_driver/12_qualification.md)
until that input and a compatible firmware image are available. The
older 1.2.0 image cannot install member evidence. This procedure
describes the [offline implementation](reports/2026-12-27_ess_14.md).

`--group-relations PATH` takes one JSON array of one to three independent
[selected-position records](#selected-position-evidence), at most one
per fixture address. Match the configuration and the planned input
layout on that drive. Retain the source of each measured minimum.
A request below any one minimum excludes the case. Never reuse a
measurement because two raw words match.

| Caller | Required checks |
| --- | --- |
| `bench_multi.py --group MOTION`, wired 19 G1–G4 | Pin the six original words for each member. Finish coordinate setup, qualify the actual declaration and inspect it again before each plan, including returns. G2 keeps the invalid-member control. |
| Separate `--cases R1` | Check all addresses without installing during preflight. Qualify each one-member group. After clear, check the selected binding separately. Restore the post-group snapshot and the original on that drive. |
| `input-start-shared` B1/B1p/B2 and B3 | Use X0–X3 functions `[7,2,3,0]` for NB or `[7,2,3,5]` for NB-X3. Pin originals and reject missing requirements before layout writes. Recheck the declaration after preparation and before each arm. Shared R and mixed layouts stay plan-only. |
| `stop-inputs` G1/G2 | Use `[1,2,3,F]` with the exact planned X3 function F. Verify every changed profile on its own drive. |
| `bench_soak_wired.py` K1 | A temporary set/show/clear checks the requirement without installing. For repeated segments supply `--group-relations` for each potentially staged address, including 4 for selected-only cases and all three for group cases. Keep [incompatible layouts](#k1-segments-and-case-evidence) separate. |

The host retains receipts per address and declaration. A fresh
`group set` requires new checks. A failed refresh or expired qualification
ends the attempt. Compare each stop result and stationary observation
before using the planned inverse. A partial group stop permits an
addressed fallback only for an explicitly unsent member. A lost cleanup
reply blocks restoration. Keep the other drives' independent results
while the console remains synchronized. A changed profile requires a same-drive
readback of all six words. Never retry an uncertain stop or restore.
For G1/G2 stop-input reconciliation, inspect `reconcile_stops` in the
snapshots. While synchronized, the runner sends each drive its own
prepared stop once, even if a different stop was unconfirmed. Verify
all stops and fresh stationary observations before restoration.
For input starts, inspect `refused_session` for the failed staging or
trigger result and `isolation.address` for the refusing participant.
A verified inverse can leave a requirement on the next declaration.
[PT returns](#pt-segments-wired-bench-13) check the stored record and
displacement before any serial return. Rebuild the declaration on every
new group trial.

To inspect the B1 write list without opening a port, use a local build
and keep `--plan-only`. The plan cannot prove current readiness.

```text
python scripts/bench_scenarios.py --scenario input-start-shared --address 4 --image-level 20 --cases B1 --firmware .pio/build/bench_s3_load_timer/firmware.bin --plan-only
```

## Stress tool

`scripts/bench_stress.py` runs randomized finite cases on the recorded ESS bench.
It is separate from the named scenarios above and has its own console parser.
It requires Python 3.10+ and `pyserial`. `--help` opens no port.

The tool checks USB identity. The default duration is one active hour.
The wired 20 comparison uses `--addresses 1,2,4 --wiring declared
--cross-reads --skip home` with `--mix standard` (five case types)
or `--mix extended` (twelve). Keep home, subdivision and wired 18 USB
saturation controls separate from those totals.

Home-enabled selection only reads. Retain the first checked home operation
on each binding and serial generation. A home case checks the full source
again before changing auxiliary to 7, when needed. This route requires zero
offset, default polarity and inactive inputs assigned functions 0–3.
Restore changed words at `0x0031/6` through `home restore ID`, then the
original auxiliary through `home auxiliary VALUE`. Each needs its own
checked result and fresh seven-word read. For interrupted observations
require known setup and start, a checked stop and stable standstill.
A verified reset needs a new source even if the numeric generation repeats.

The extended mix includes `mcu_reset` and `simple_boot`. Before any reset,
including recovery, inspect `reset_profiles` for every participating drive.
A required start-speed relation blocks the reset. A reset would erase the
qualification or revocation. K2 cannot reinstall that evidence.
Drive 4 word 30 blocks both startup and reset on this path, even if the
firmware currently reports no qualification requirement. The final
interlock checks drives 1, 2 and 4 for stable position, RUNNING clear, zero
speed, no alarm and no input function 7–17 assigned. The reset case compares
the 32-bit position before and after the reset with a 20-count tolerance
in either direction. The boot case requires drive 1. When it is absent,
the plan records the exclusion and omits the case from the draw. An empty
mix is refused before opening the port.

`--addresses 1,2,4` selects drives at random, except that `simple_boot`
uses drive 1. A successful position case checks the original six profile
words. Before a move, check that the original can be restored at word
order 0 within the setter's ramp, speed and target limits. Changes at
`0x0021/5` must match the acknowledged stage. Require the same settled
position before and after the inverse and a separate matching read.
Also check for drift across release and enable.
A changed start-speed word, lost binding, uncertain restore or mismatch
holds the snapshot. Before releasing a snapshot for `useaddr` or reset,
the tool requires a fresh match. The summary retains the current pin,
pending status and `latest_profile_checks` per drive. Each new preparation
records `pin`, `source_id`, `configuration_id` and `verified=false`.
Check `standstill`, `readback` and, for an inverse, `write`, `echo`
and `after_restore` before accepting `verified=true`.
The tool reselects after an MCU reset. `--declare-unconnected`
states that no terminal of any drive is wired and declares this again after
each `useaddr`. Use it only when that matches the fixture. The tool reads
`wiring` first and refuses the declaration with `SELECT` if the table shows
a connected terminal, the table is invalid or the image omits the board
declaration. Use `--wiring declared` for the wired fixture.

Before the workload and after each case, the harness requires RUNNING
clear, no alarm and a zero speed word. A residual speed word can delay
the sample. With `--cross-reads`, the reported position must also hold
for 2 s at zero speed. Both modes allow up to 8 s to settle. Firmware
`0x0029` can change its reported position by one increment for about
1.5 s after a stop ([three-drive tests](reports/2026-11-12_multi_drive_write_motion_stress.md)).

`--cross-reads` also samples another drive during motion polls. An idle
peer reporting RUNNING, speed, an alarm, a different position or
incomplete evidence ends the run with `OTHER_DRIVE`.
For a subdivision trial use one drive and exclude both reset cases.
`--restore` optionally asserts the checked original (400–51200).
A mismatch refuses the trial before the setter. The tool installs fresh
CONFIGURE facts on wired inputs for each direction, uses the verified
RAM setter and checks another configuration read and the position
speed ceiling. Wait for the setter terminal before releasing its result.
The tool restores the actual original before each case counts.
The same route covers a confirmed change before the first case.
Select a speed range valid at the trial subdivision. This operation
changes the host scale and session zero. No save is issued.

`--usb slow-reader` pauses host reads for 0.5-5 s in 30 % of the result waits
(each wait is extended by its pause) while output flows; `--usb saturate
--count N` writes N numbered `version` lines at the maximum rate, idle and then
during a +20000 move with one `stop fast` replacing a numbered line.
Saturation uses one drive without case selectors. Before preparing the move
require valid discard counters and exact idle accounting. Inspect
`summary.json` under `saturation.idle` and `saturation.move` for sent
host lines, unanswered and invalid IDs, counter deltas and uncounted loss.
Those host counts do not measure RS485 transactions. Keep the two
`saturation_*_ring.jsonl` files, admissions, stop ID, terminals, settling
and profile readback. A lost stop reply, a missing terminal or unresolved
cleanup fails the run. The same stop is never sent twice.

The stress tool refreshes the profile
without inferring minimum rpm from the stored word.
A possible change to the start-speed word can lock moves on that drive.
See the [start-speed rules](ess_position.md) for when the relation must be
renewed. After a failed or interrupted run the harness attempts a prepared
stop on each eligible drive. A moving peer found by the reset interlock
gets priority even outside the selected mix. Only an addressed
`unavailable` refusal with the matching request ID, operation ID zero
and no uncertainty permits a fresh attempt. Inspect
the recorded stop outcomes and verify standstill independently.

Use a new `--out` directory. It holds case results, health samples, a summary
and compressed incident traffic. The active clock starts after preflight
and excludes scheduled rests, recorded as `rest_s`. Match `cases.csv`
against `cases.jsonl` by completion number. The latter records drive,
position, read IDs, operations, stop and applicable profile, home and
subdivision evidence before credit. In `summary.json` check `final`,
`completed`, `per_drive`, `ended`, `plan`, `anomalies`, `usb_stalls`,
`stops`, `cleanup_errors`, pending operations and retained originals.
The profile and home maps hold the latest evidence per address.
Movement endpoints and a requested position clear are case effects.
Restoring settings does not undo travel or a position clear.

An anomaly ends the workload. For a position discrepancy `--recover`
allows a separate bounded verification attempt only with clean evidence
and the reset interlock.
It cannot erase a failed case. A USB stall triggers a bounded check
and reconnect. Possible motion needs the available independent stop
before that wait. Keep unanswered attempts across the reconnect and
verify every affected member. A stall always fails the run.

Offline tests cover this USB-stop decision. They do not qualify the full
campaign, physical stop behavior or USB driver timing. See the
[November investigation](reports/2026-11-02_standalone_promptset_audit.md) and
[rate-ceiling report](reports/2026-11-04_stop_normal_rate_ceiling.md) for actual runs.

## Selected position evidence

Drive 4 L1 requires an independent minimum for its ordinary start word.
Use `--position-relation PATH` for one selected position case in `limits`
or `stop-inputs`, a single-drive [PT return](#pt-segments-wired-bench-13),
or a tuning motion case.
Use firmware with the [binding-checked install](cli_contract.md#qualification-routes).
The file is one JSON object. The following **synthetic fixture is for planning
and tests only**. Save it as `build/synthetic-l1.json` for this offline check.

```json
{
  "address": 4,
  "raw_word": 30,
  "minimum_rpm": 47,
  "evidence": "SYNTHETIC ONLY - no calibration",
  "activation_evidence": "SYNTHETIC ONLY - no activation observation",
  "measured_at": "synthetic",
  "config": {
    "direction": 0, "subdivision": 1000, "custom_node": 0,
    "baud": 0, "format": 0, "over_limit_stop": 0,
    "soft_limit_enable": 0, "word_order": 0, "input_polarity": 0,
    "algorithm": 3, "encoder_resolution": 4000
  },
  "input_functions": [1, 2, 3, 0]
}
```

With the timer firmware built locally, inspect the plan without a port.

```text
python scripts/bench_scenarios.py --scenario limits --address 4 --image-level 20 --cases L1 --over-limit 0 --position-relation build/synthetic-l1.json --firmware .pio/build/bench_s3_load_timer/firmware.bin --plan-only
```

Inspect `bounds.position_hold`, `restoration_plan.admissible` and
`refused` even on a successful plan-only exit. A known inverse alone
cannot authorize a position move. The hold blocks opening the port.
Omit the relation for a negative control. A real record
must identify the independent source in `evidence`. The caller verifies
it and supplies the exact post-setup raw configuration, X0–X3 functions,
address, raw word (0..3000) and minimum rpm (1..3000). For drive 4
word 30 also identify the activation observation in `activation_evidence`.
The optional `measured_at` records source time as text. Never supply controller
timestamps in this file. No conversion from word 30 has been established.
A minimum above 60 refuses the planned request. Never increase the request.

The runner checks known missing evidence before setup. A changed
deceleration candidate also requires evidence. Other untouched drives
retain startup policy. A revoked drive needs an independent relation.
Before changing the layout, pin the selected original six words against
the restore plan and verify the baseline. A planned configuration change
can release the unchanged firmware session. The host keeps that original
and checks its replacement. A failed refresh never triggers a forget and
retry. Later move targets may differ from the original.

After setup, check fresh model, version, node, DIP, selected binding,
configuration and serial generations, I/O, enabled standstill with stable
feedback, and all six profile words. Allow at most 1000 ms from the first
read through the checked install and final pre-start reads. Keep state
last. Each later trial checks the same installation. A changed binding,
missing receipt, stale evidence or failed admission ends the trial without
a replay. Keep the stop and verified restoration, including any earlier
staging or pulse. Inspect `snapshots.action_profile`, `position_preflight`,
`position_relation` (source, checks, attempt and receipt), and
`action_readback` in `limits.json` or `stop_inputs.json`. Profile IDs
identify completed snapshot replies. The firmware applies its separate
observation deadline through dispatch. Zero disables only timed expiry
of that application evidence.

This option does not install group, input-start, output or stress
evidence. The single-drive PT option covers its serial return only.
The shared record START words have separate rules. Direct motion phases
cannot install the drive 4 evidence and refuse word 30. V1 retains its
separate `--v1-restore-relation` and exact original-word restoration.
See the [stage 13 caller inventory](reports/2026-12-27_ess_13.md#callers).

## Limit inputs and soft limits (wired bench 11)

`--scenario limits --cases ID... --image-level 11 --address 4`
(`scripts/bench_limits.py`). The position soft-limit flow runs first,
then S4, then physical cases in the order requested.
The [27 December regression](reports/2026-12-27_offline_followup.md#bench-regression)
passed S4 mode 0. [Drive 4 L1 remains blocked](reports/2026-12-28_ess_05_review.md#resume-conditions).
Require [independent minimum rpm and activation evidence](#selected-position-evidence)
for word 30 on that drive and configuration even if the RAM guard is clear.

Use `--cases L1 --over-limit 0 --position-relation PATH` alone. Keep the
default three trials. Require both evidence levels on every trial and
verified restoration. Only a separate `--cases S4 --over-limit 1 --polls-only`
run can use `--l1-run FOLDER` pointing to the completed run on the same
image. Recheck S4 mode 0 on a changed image. Review the external source,
baseline, actual firmware and all live gates before use.

The planner checks the prior folder before port access. Setup repeats
the check before any change. The [mixed selection](reports/2026-12-27_ess_prompt_review.md#trigger-and-limit-checks)
would run S4 first. Neither argument order, a single PASS nor polls
alone qualifies drive 4 for mode 1.
L1-L4, L6 and L7 assert `relay2` (X1) or `relay1`
(X2) during a move or velocity run. D14 checks the named running member
with effect `limit`. Only its reserved pre-start I/O words may be up to
10000 ms old. Keep final state and idle peer checks within 1000 ms.
Input start trigger reads retain their own 1000 ms bound. L10 holds
each relay on stopped drives. L5a requires the matching terminal refusal,
operation ID zero and the same decoded traffic count before and after
each sign of move and velocity. On unexpected admission send the fast
stop before collecting the start result. End the trial.
L6 delays the limit pulse for one second after acceptance. After release,
watch each 1000-step follow-up from acceptance. Each direction requires
both the toward and away moves, a RUNNING sample, a confirmed endpoint
and continuous position evidence on the same drive.
L9 is plan-only. The plan reports a refusal and live execution stops
before port access. Require readiness and verified restoration of each
member's original six words, including on abort.
Limits refuse `--leave-profile`.

Check the full hold, matching OFF, input clearance, motion bits 3–6,
alarm, speed and position through release. Reject contradictory samples,
reassertion and renewed motion after standstill. Check standstill before
the independent stop. `--polls-only` skips the Y0 = 2 write and is
required on drives 1 and 2, which allow only L1, L3 and S4. Omit the
controller verdict for polls alone. For L1 on wired drive 4, require
serial Y0 active before relay ON and inactive at the end, both inverted
aux1 edges and no lost window for controller credit.
`--over-limit 0|1` selects `0x0017` for S4, L1–L4, L5a, L6 and L7.
S1, S2, S3, S6, S7 share one flow with ±500 pairs, home 35, enable,
moves, endpoint refusal, position clear, recovery and disable.
Require an observed endpoint before the next move and an observed
clear with stationary zero before the S6 refusal check. For S3 and
S6 check the specific refusal, operation ID zero and unchanged
decoded traffic count. An unexpected admission requires a fast stop.

S4 runs ±60 rpm into the bound limits at the selected `0x0017`.
Check signed travel, the matching flag and two consecutive stationary
readings at the same position before the flag exit. Pin the first
home and applicable velocity reads on that binding before auxiliary
preflight. Later home reads can evict a second snapshot. Restore
`0x0018` first, then the pairs and
auxiliary. Check the first IDs, original words, target binding and host
serial generation before restoring. Require the exact receipt and a new
independent read. Verify outputs off, idle inputs, repeated standstill,
position and restored I/O on all three before reselection. Hold selection
on failure. Never retry an uncertain write. A failed cleanup fails the run.
Each trial and soft flow starts only with 4 MiB and 6000 records of evidence
left. A full L1, L3 and S4 series uses about 20000 records, so run it with
`--evidence-mib 64 --evidence-records 200000`.

## Switch homing with host-driven switches (wired bench 12)

`--scenario switch --cases ID... --image-level 12 --address A --search H
--return-speed L --budget-gap-ms G --budget-decision-ms D` (`scripts/bench_switch.py`;
optional `--methods`, `--branches`, `--auxiliary` (default 9), `--choices`,
`--repetitions`). Use `--evidence-mib 64 --evidence-records 200000` for long
series: a trial needs 4 MiB and 6000 records of evidence left or the run stops
before the next home. Each trial reads the start, lays out the origin window
(X0, `mosfet1`) and the method's limit (X1 `relay2` or X2 `relay1`) relative to
it, refuses a layout over the budget before the trigger, then runs `home M H L
100 zero|OFFSET` while a `read state` loop switches the outputs: `bench off` for
a deassertion, the D14 interlock with the drive as a named member (effect
`origin` or `limit`) for an assertion. Every emulated edge records its bound
`dx`; a gap over G, a decision over D, a speed over 1.25 x H, a window crossed
unseen, the travel guard (12,000 increments) or a drive still moving after the
home's terminal (its 30 s observation deadline ends observation only) takes `stop fast`. H0 measures
the budget; H1-H5 run every branch of methods 1-14 and 17-30 (18 since
standalone 05); H6 has no
origin (guard); H7 stops mid-search; H8/H9 run method 20 with auxiliary 0-11
and offsets; L8 asserts an unused limit during a search; H12 (drive 4) times Y0
= 3 against HOMED; H13 (drive 4) binds the soft limits after a switch home. The
run's plan restores the auxiliary, the homing words (`home restore` of the
first read) and the case writes.

Before setup, compare I/O and configuration on all three drives. Pin the
selected drive's first home read only if all six words and the auxiliary
match the baseline. Check the requested auxiliary after setting it and
again before qualification. Confirm each OFF command with a fresh view.
An unconfirmed trial stop blocks cleanup writes, including H13. If an
auxiliary write to the baseline value is unconfirmed, check that field
by readback only. End the run if the H0 pilot fails or takes a stop path.

Put H13 last. Pin drive 4's profile and check both limit pairs and
disabled state against the baseline before setup. Check the ±500 pair
values before enable and host bounds before the +400 and −400 moves.
Require a stopped, alarm-free endpoint after each move. The run owner
restores once after checked stops. Confirm disabled limits before
restoring either pair and compare the final profile with the pinned read.

H7 requires a checked RUNNING poll interrupted by the normal stop,
revoked qualification, both stop results, outputs off and stopped feedback.
Stop the run on incomplete evidence. H8/H9 require one valid X0 rising
edge held through the home for each requested choice at each offset.
Match the controller's ON time to that edge and require a requested OFF
at or after the home terminal. A timer expiry fails the hold check.
Keep the observed end coordinate for 3–5 and 9–11. The other choices
require an exact match to the [end rule](ess_homing.md#auxiliary-choices-and-offsets-with-moving-methods).

## PT segments (wired bench 13)

[Stage 16](reports/2026-12-27_ess_16.md) and its [15 and 16 audit](reports/2026-12-27_ess_15_16_audit.md)
are offline only. Use this plan with a local image and the desired cases.

```text
python scripts/bench_scenarios.py --scenario pt-segments --plan-only --cases P1 P3 --address 1 --image-level 21 --firmware .pio/build/bench_s3_load_timer/firmware.bin --evidence-mib 64 --evidence-records 200000
```

Plan P1 P3 first. Then plan P11 P3s on drive 1 and P9s P3s on all
members in separate sessions. A sentinel check uses the complete source
earlier in that same run. P2r alone has no settings or motion. W0a
(level 12) and P2 are historical. The parser also rejects live P9,
P10, P9s and any drive list other than the selected address. Keep the
[stage 06 exclusions](reports/2026-12-26_ess_06.md#return-and-cleanup-gates).
W0b and W0c require the signed setter at level 21 for any future live run.

Cases run in order. The default layout uses X0 = 12 (`mosfet1`, the
trigger), X1 = 14 (`relay2`), X2 = 15 (`relay1`), X3 = 16 (`mosfet2`) through
`io set` with ASSIGN facts and read-back, and its records through the promoted
`segment position N set target` and the segment speed setter; records 9-16 hold
+100 at 15 rpm as a discriminator.

| Case | Work |
| --- | --- |
| W0a | Word-order witness: record 1 = [`0x0001`,`0x0000`] at 300 rpm, selectors off. Needs the recorded experimental image (`driver experiment`), which later images refuse |
| W0b / W0c | Signed witnesses on slot 1 at −200 and 60 rpm, then −70000 and 300 rpm. Hold the dead-man throughout. A guard stop fails the trial. |
| P1 | Relative slots 1–8 on one drive. Address 1 uses +400·N at 60 rpm, 2 uses +200·N at 90 and 4 uses +300·N at 120. A separate serial move returns to the start. |
| P2 | The same with `0x0050` = 1 and a repeated record (ran on image C; `absolute` is now refused) |
| P2r | `arm segment x0 absolute 1` refused `pt_absolute_unresolved`, no operation, no pulse |
| P3 | Follow P1 in the same session. Check all eight runs against the planned table and +100 sentinel. Historical P2 stays separate. |
| P11 | Level 21 or later, drive 1, −400·N at 60 rpm. Slots 9–16 hold −1500 at 15 rpm. |
| P9s | Level 21 or later, addresses 1, 2 and 4 together at +400·N, −400·N and +300·N respectively. Sentinels −1500, +1500 and −1500. Plan only. |
| P3s | Follow P11 or P9s in the same session. Require complete source trials and no sentinel displacement on any member. |
| P5 | Record 2 with a 2000 ms trigger. Keep the observed start, repeat indication and ambiguity separate. Incomplete evidence blocks the return. |
| P8 | `stop normal` and `stop fast` during record 8 (stop hook at 1.2 s) |
| P9 | Drives 1, 2, 4 as one group, records 1-8, one selector state and one edge per record |
| P10 | `group stop fast` during record 8 of the group (stop hook at 0.6 s) |
| P12 | Record 1 at 2500 rpm: the arm refuses `record_rate_ceiling` with no operation and no pulse |
| B1 | Wired bench 21: `pt2-deadman` on each drive (X0 = 12, X1 = 14, X2 = 15, X3 = 5 with polarity 1 held by `mosfet2`, set up and restored through `bench_velocity`'s dead-man route), record 1 = +4000 at 60 rpm, one 50 ms trigger, the dead-man renewed until 0.5 s and then let lapse. PASS: `stop_input_observed` after the ON, `finite_stopped`, a change short of the target, no further start, standstill. The layout is restored (the stop released) before the return move |

Each case reserves space for the table, trials and cleanup. Read and
compare identity, configuration, drive and control settings, I/O, mode,
all 16 PT and shared START records and all six serial profile words.
Keep the first source for each address and record its selection and
serial generations. Any open profile or incomplete inverse blocks setup.

After the evidence-headroom check the PIN helper `select_record` sets
the selector levels (record minus one, bit 0 on
`relay2`, bit 1 on `relay1`, bit 2 on `mosfet2`, each through the interlocked
`bench_records.bench_on` with the drives as named selection members, a 60 ms
settle after the last change, then a `read state` that must show the levels or
no trigger is sent). Before arm, compare all five selected words with
the verified table and check all sixteen endpoints against ±0x0FFFFFFF
and the case bounds (ordinary relative tables ±4000, historical absolute
targets ±8000, separate W0 bounds). Check any narrower axis and soft
limits for every possible selection. The owner checks the intended slot.
Fresh reads and FINITE_MOVE records precede `arm segment`. Before
`arm trigger ID mosfet1 50`, match each member, relative mode, selector
layout, record read ID, five words, measured start and endpoint to the
armed session. This includes the G1 short hold. P2r and P12 instead
require refusal with unchanged operation and all four output ON counts.
For P12 check all five slot 1 words again at 2500 rpm before the arm.
Check the pre-edge reads in order, with all stored records before the
idle peers and then the participating drives.
The PINs normally stay on until every armed
drive has stopped. A stop request drops the outputs. In W0a
the path guard compares each sample's `position_change` with the band
min(D, v·t) + 400 above and min(D, v·(t - 0.4 s)) - 400 below, at the sample's
`last_request_us`/`last_reply_us` bracket, and sends the prepared stop when it
leaves the band. If a trial loop raises, the prepared `stop fast` (`group stop
fast` for a group) is sent; every stop turns all bench outputs off first.

Before a serial return require a valid trial on **every** member,
two matching stationary reads and the exact bounded reference. P8 and
P10 also require the expected interruption and a matching confirmed
stop ID per drive. The request must precede first standstill. Check
that the selected PINs dropped with `motor_stop` and both the first
and settled displacements fell short of the completion band. Check
increasing read and stop IDs, the current binding and serial generation,
and the group declaration where applicable. Require idle inputs and
enabled, unreleased peers before the return.
On a guarded drive supply independent
[session evidence](#selected-position-evidence) before setup. Match the
return layout, [12, 14, 15, 16] for the ordinary table or the original
[1, 2, 3, 0] after the dead-man layout is released. The minimum must
allow 300 rpm. For K1 use [`--pt-relations`](#k1-segments-and-case-evidence)
for the G1 layout and all eligible drives. Missing required qualification
refuses the case before setup.

Keep the measured displacement, requested start, return terminal, first
feedback and two later stationary reads. A one-count return difference
ends the sequence. Never correct it with another move. Verify the entire
profile on the selected drive before releasing it. Only five words can
be restored. Require the exact FC10 echo for `0x0021/5` including the
address and CRC. Any change at `0x0020` blocks the inverse.

The case owns cleanup through interruptions. Stop each outstanding drive
once. A group terminal can identify untransmitted members for independent
stops. Uncertain stops or settings hold selection and forbid inverses.
On confirmed rest, release X0 first. Restore inverted X3 under the held
dead-man, with polarity last. Check each inverse by acknowledgement,
built-in readback and separate read, then compare the complete original.
The soak records these receipts in `cases.jsonl` or `pt_interrupted.json`.

`bench_records` adds the named *selection member* (row P): a stationary drive
whose PIN selector (14-16) the case switches while its trigger terminal holds
12 and the trigger output is off. An ON with outputs already on is admitted
only for the stated PIN layout (`held_selection_problem`): never the trigger
output, only the layout's selector outputs, and no participant with a start
function 7-13 on a terminal a held output drives. From image level 13 the
restoration planner restores PT targets through `segment position N set
target`. `pt.json` keeps the trials, samples and interlock entries;
`result.json` and both run checks follow as for the other folder scenarios.
Results: [wired bench 13](reports/2026-11-19_wired_bench_13_pt_segments.md).

Case G1 (`--image-level 14`) checks prompt 13's post-audit image: record 2
runs once, then a trigger asking 3000 ms whose PIN0 hold was renewed to end
2 s later must refuse before the ON.

## Velocity, JOG and PV (wired bench 14)

Use `--plan-only` at G0. The selector
`--scenario velocity-jog-pv --cases ID... --address A --image-level 14`
uses `scripts/bench_velocity.py`. Phase C requires `--address 2`.
Phase C needs `--evidence-records 200000 --evidence-mib 64`. Resume distinct
C1 rows with `--c1-rows RAMP:SIGN` using 100 or 500 and 1 or -1. If C1 ran
in an earlier folder, give C4 its highest passing positive ramp-100 speed
with `--c4-rpm` and retain that folder's evidence. The option checks
membership in the speed list. Stage 20 must check the cited C1 result.
One folder runs the named cases in order on drive A.

V1 requires a native baseline word of 30 and `--v1-restore-relation PATH`.
The JSON object must name the integer `address`, baseline `raw_word`,
independently established `minimum_rpm` (1 to 3000), the full `config`
object from `drives[<address>].reads.config.raw`, the `input_functions`
array in X0 to X3 order from `drives[<address>].reads.io.raw[1:5]`
and a nonblank `evidence` string identifying the source. Drive 4 also
needs `activation_evidence` for word 30.
Check that the source applies to this drive and firmware. The tool
checks the record against the baseline and fresh reads, including
identity. It cannot certify the source. Keep V1 blocked if the
[qualification](reports/2026-12-27_offline_followup.md#start-speed)
is missing. V1 installs no position relation for the temporary zero.

| Case | Work |
| --- | --- |
| R1 | `velocity 61 rpm` and `1001 ms` refuse `outside_velocity_limits`, no operation |
| R2 | One cell `velocity limits qualify 120 100 100 1000 2000 normal`, its run sampled, then the same request and 121 rpm refused |
| R3 | `velocity jog set 60 100 100` read back; 120 refused |
| R4, R5, R6 | Dead-man checks in their own layouts: serial 30 rpm with the lapse at 0.3 s; JOG+ width 3000 with the lapse at 1.0 s; edge PV record 2 with the lapse at 0.5 s and the prepared stop at 2 s |
| V1 | +-60 rpm, 1000 ms, ramps 100/300/500 through the JOG setter, `0x0020` 0 and 30: slope and ramp fit |
| J0, J0b, J0c, J1, J2, J3, J3n | JOG+, JOG- and the speed input with `0x001D` +60 and -60, 1000 ms trigger, with and without the dead-man (J0-J0c are the R5 diagnostics) |
| PV1, PV3, PV4 | `pin3` records 1-8 (12..54 rpm, level mode); `pv2-deadman` edge mode with a prepared stop; record 2 at -30 then +30 rpm in `pv2-deadman` level mode |
| C1-C4 | Drive 2 cells: 120-3000 rpm x ramps 100/500 x signs (3 trials, 2 s); 300 rpm 10 s; subdivision 6000 creep runs; deceleration 2000 |
| C5 | Drive 2 ramp words (1000, 1000), (2000, 2000), (100, 1000), (1000, 100) at 60, 300, 1000 rpm, subdivision 1000, the acceleration word plus 1000 ms; each run's slope within 10 %. For a camera run |
| PV6 | Runs alone (`--cases PV6`) because it changes selection across drives 1, 2 and 4. Check each original mode and record 2, then use `pin3`, `0x0051` = 0 and 20/30/40 rpm. Verify the armed member snapshots before one 2000 ms trigger. Grade each member's own slope within 5 %. Cleanup gets one addressed `stop fast` attempt per drive on a fault. Any unknown stop, missing stable standstill or unresolved session withholds the inverse. The restoration plan verifies the layout, mode and record on each drive before continuing. |
| J4, PV2, PV5 | NOT RUN. The fixture lacks interlock ownership for the competing JOG and limit inputs, the live selector change and the mixed PT/PV trigger respectively. PV5 refuses in both modes. |
| G2 | Wired bench 15 regression of the post-audit image (`--image-level 15`): `pin3` edge arm refused, `raise` and JOG 61 refused, then R6 |

Every case's terminal purposes pass the plan checker (`plan_problem`: one
purpose per terminal) before any output turns on. A dead-man layout is set as
input polarity 1 at X3 = 0, `mosfet2` on through the interlock (60 s setup
hold), then X3 = 5 with the recorded mapping; during a run each trial-loop pass
renews it to 1 s (`bench_renew`), and a lapse hook ends the renewals at a set
time. Serial runs sample `read state` continuously (phase C every ~0.15 s);
speed is the least-squares slope of the feedback position over the feedback
read midpoints. A missing steady interval cannot pass C2. C3 needs at
least two late position samples to exclude creep. Check the effective
signed speed and both ramp words, the stop write and its observation.
Keep an unknown stop latched through cleanup. Never repeat that attempt
or restore settings while it is unresolved. The independent fast stop
remains available. An alarm is cleared with `alarm-clear` on drives 2 and 4 only, after one
explicit `recover` if the drive was silent. The interlock's selection row P
also admits a PV trigger (13). `velocity.json` keeps the cases, events,
samples, restoration results and selection hold. Single-drive cleanup
restores the layout, then verifies each planned inverse on the original
binding. The first velocity read supplies the restore ID. Each JOG setter
needs its own prior read. PV6 follows the separate group procedure above.
See [wired bench 14](reports/2026-11-19_wired_bench_14_velocity_jog_pv.md).

## Control and tuning (wired bench 15)

Keep unqualified returns and starts offline.
See the [stage 08 review](reports/2026-12-27_ess_08.md) for exclusions.
`--scenario control-tuning --cases ID... --address A --image-level 15`
uses `scripts/bench_tuning.py`. T3 and T9 require `--address 2` or `4`.
`--fields` selects T5/T6 gain fields. A gain case without a matching
field or away from drive 4 records NOT RUN and plans no changes. Use
`--evidence-records 200000 --evidence-mib 64`. The run reads every control and
tuning group of drive A first. The session pins may be older than those
reads. Each candidate requires
`tuning candidates check` of the baseline word after the setter's fresh reads
and facts (the restore proof, no frame), the setter, reference move M five
times (+2000 steps at 120 rpm, or 600 rpm for T9, configured ramps, then the
return), the setter back to the baseline word with readback, M twice.
Y0 intervals come from drive 4's `aux1` edges. Time the brake watch from
the controller view after the move through the read lock delay plus
1.5 s. Lost edges leave timing indeterminate.

M requires acknowledged setup and start, an observed finish and an
exact +2000 displacement confirmed again before the −2000 return at
120 rpm. Check the original position after return. Only a planned Err5
in T3 or T9 allows a partial return. Require an observed fast stop and
two fresh, stopped Err5 reads at one position before clearing. Check
the clear, stop again and verify standstill before enabling if released.
After a confirmed start and reconciliation, retrace at most the measured
0–2000 steps. Never issue a return on reversed or excess travel.

The harness checks the fresh prior before the setter, the changed word
before restoring and the terminal source against the admission check.
Recheck the D7 source ID, word and rule before dispatching the inverse.
A lost or changed source blocks further setters. Only a confirmed setting
can advance the expected configuration generation.
Final settings checks are read-only. A mismatch needs separate resolution.
An unconfirmed stop or write blocks replay and further restoration writes.
Motion cases pin the original six-word profile and check the same binding
and current words before each leg. At drive 4 word 30, supply
`--position-relation PATH` with independent minimum rpm and activation
evidence for the exact configuration and inputs. The record's
`activation_evidence` field identifies the separate activation observation.
The minimum must cover the 120 rpm return. A five-word inverse requires
the owner's echo and a fresh six-word readback before selection changes.
Two later reads must agree at the original position after each return.
Check the position again before the next move and during cleanup. After a
lost move result, retain the attempt and issue the prepared stop once
while the console remains synchronized.
Preserve partial trials and inspect the JSONL on an abort. The separate
`0x0020` setter has its own procedure.

| Case | Work |
| --- | --- |
| B | M x10 with Y0 = 2 and x10 with Y0 = 4. With Y0 = 5, prime by release/enable, measure a second pair and watch two stops |
| T1, T2, T4 | Arrival window 1/50/256, arrival time 0/50/200, pulse low-pass 1/1024 and pulse mean 1/256 with Y0 = 4 or 2 |
| T3 | Deviation-threshold bisection (12 steps) at 120 and 600 rpm, the threshold back before each return; 8000 and 65535 after the D6 call; refusals without it |
| T5, T6 | Each current-loop and LA word at 75 % then 125 % of the pinned word |
| T7, T8 | Lock time 1000/3000 and lock current 50 % with Y0 = 5 on after one release/enable cycle |
| T9 | Closed-loop maximum 50/25/10 % at 600 rpm, restore proven before each |
| T11, T13 | Algorithm 1/2 refused with no frame; collision 200/50 and the exact restore of 0/0 |
| T12 | Without `--owner-present`, the case records NOT RUN. With the flag, admission still refuses the encoder write (`encoder_change_refused`) after the 5 December failure. |
| T10, T14 | NOT RUN with their reasons; T14 ran outside this scenario through the console `experiment-read` route |

Results: [wired bench 15](reports/2026-11-19_wired_bench_15_control_tuning.md);
T12 in [owner session 2](reports/2026-12-05_owner_session_2.md), T14 in
[ESS core gaps](reports/2026-12-04_ess_core_gaps.md).

## Alarms and failed stops (wired bench 16)

`--scenario alarms-failures --cases ID... --address A --image-level 16`
uses `scripts/bench_alarms.py`. Alarm cases default to drive 2 or 4.
Drive 1 also supports A2 with `--owner-present`.
`--repetitions` sets the A1/A2 trials, 1..5. `--delays` sets the A3 starts
after the clear's acknowledgement, at most six within 0..2 s. Use
`--evidence-mib 48` or more: the run records raw traffic (`debug raw`) for the
stop-frame count and the vendor bundle. The planner routes the deviation
threshold, Y0, output polarity, subdivision, the profile window (one `motion-
profile stage`) and, for A5, the JOG words; the host limits are dropped with
`position limits default` before restoration. `alarms.json` keeps every trial.

| Case | Work |
| --- | --- |
| G1 | Threshold 8, +2000 at 120 rpm: the narrowed `alarm-clear` rule (refused after one fresh read, admitted after two), enable and tuning refused until a checked `stop fast` |
| A1, A2, A4 | Threshold 1, +2000 at 60 rpm: the silence reads at 1.4, 1.7 and 2.0 s after the start acknowledgement (each failed read followed by one recovery, at most three), `classify_silence`, Y0 = 1 edges on drive 4 (A4 with output polarity 1); `stop fast`, two reads, `alarm-clear`, a +200 check move |
| A3 | Inside A1: `alarm-clear`, then a start at each delay; threshold 1 re-latches alarm 5 only when the drive acts on the start |
| A5 | Velocity at the baseline JOG speed (a D6 cell above 60 rpm) under threshold 1; its end stop counted in the raw traffic |
| F1, F2 | Subdivision 4000, ramps 500, `position limits set 2000 133334 100 case hw14`, +40000 at 2000 rpm, `stop normal` at a random delay targeting 0.362-0.392 s after the start frame, at most 30 tries; a failed stop gets two fresh reads and step 5; eligible and moving runs F2 (release after stop, refused enable and alarm clear, `stop fast`, enable, +200) |
| R2 | Subdivision 51200, ramps 100, `position limits set 2000 1706667 100 case q05`: +12800 at 900 rpm x3 with Y0 = 2 and x3 with Y0 = 4, 2000 rpm x3; read state every 50 ms for 3 s, `stop fast` on persistent RUNNING |
| R1, R3 | Only with `--owner-present` on drive 4, else NOT RUN: R1 the HW-01 interrupted move (+3000 at 60 rpm, `position interrupt` at about 1.75 s, `stop normal`), at most 20 tries; R3 the Q04 move (+20000 at 2700 rpm, Y0 = 9 with custom bit 0 as a RAM canary), at most 3 tries and the 500/500 control. Each stops at the first reproduction |
| F3 | On drive 4, X3 function 6. After an eligible moving F1 failure, require interlock row S before a 200 ms mosfet2 pulse. Observe for 0.6 s and send the separate fast stop within 2 s of the failed stop terminal. |
| F4, N1 | The harness records NOT RUN. F4 shares L1's deferred single-drive cable pull. |

For a planned Err5 clear, check two reads of the same drive with Err5,
ALARM set, RUNNING clear, zero speed and matching feedback words. G1's
first request tests a refusal. Require proof it sent no frame before
the second request. The historical G1 trial continued after a stop hit
its observation limit with motion word 28. The current stop rule ends
that trial there. Never clear an unexpected alarm during cleanup.

A frozen position with RUNNING set leaves the stop unresolved. With
RUNNING clear, check two consecutive zero speeds at one position.
On an unconfirmed fast stop end live work, retain its evidence and
withhold further writes. Score F1 reproduction separately from its
acknowledgement. F2 requires an exact +200 check. R2 compares the six
900 rpm trials and three controls. Score the independent stops and
stationary feedback separately from the Y0 observations.

Results: [wired bench 16](reports/2026-11-19_wired_bench_16_alarms_and_failures.md);
A2 on drive 1 in [owner session](reports/2026-12-04_owner_session.md), R1 and
R3 (not reproduced) in [owner session 2](reports/2026-12-05_owner_session_2.md).
F3 was unrun in November. See the [15 December rerun](reports/2026-12-15_existing_bench_leftovers.md).

## Communication changes and persistence (wired bench 17)

`--scenario comm-persistence --cases ID... --image-level 17 [--drives 1 2 4]`
uses `scripts/bench_persistence.py`. Only S0 runs. It reads the live baseline
and produces a field table, SHA-256, `backup TOKEN` (first 32 bits),
uncovered readable words and differences from the committed baseline for
each drive (for example, `s0_drive4.json`). Stored values require a
separate post-restart snapshot. Keep each table with its original
token. The hash includes the restoration instructions, which changed
in the [stage 09 review](reports/2026-12-27_ess_09.md#findings-and-corrections).

With S0, additional requested cases record NOT RUN. Without S0, the runner
rejects the request before board access. Use `--plan-only` to see the
deferred cases. Helpers for separate console procedures include
`differences` (live minus stored), `save_gate` (RAM must equal the stored image plus only the named changes),
`factory_gate` (missing routes), `address_problem` (0, 3, 6, 16, 131,
134, 144 and addresses in use refused), `witness_plan`/`witness_verdict` (the
host-side restart witness through prompt 14's JOG setter after `persistence
finish`) and `factory_guard` (a second factory command in one run log is refused).
Both table gates require each baseline field once for a single drive.
The host cannot infer a missing word or qualify factory restore from
the route inventory.

The [standalone SAVE witness](ess_persistence.md#standalone-save-witness)
is an explicit owner procedure on compatible builds. Use
`bench_persistence.witness_step` for one action at a time and preserve
the [correlated replies](cli_contract.md#persistence-witness) and
external observations.
The [stage 09 controls](reports/2026-12-27_ess_09.md#verification)
are simulated. Actual restart work stays deferred under G3.

Earlier sessions used the console `persistence` and `communication` routes
with the save gate and a host-side restart witness. Keep the results
separate from the [original wired 17 run](reports/2026-11-19_wired_bench_17_communication_and_persistence.md).

- [4 December](reports/2026-12-04_owner_session.md) covered S1, S2, P2 and P3.
  [5 December](reports/2026-12-05_owner_session_2.md) covered C1 and P2–P5.
  C2 failed with only drive 2 at 38400 and the session restored the bus.
- [7 December](reports/2026-12-07_bus_faults.md) covered all three drives
  at 38400 8N1 with the D17 reply gap and ten-minute soaks at 115200,
  38400, 19200 and 9600 8N1.
- [9 December](reports/2026-12-09_owner_session_3.md) covered P0 and C2 at
  115200 8E1. Image S failed. Image T passed after the D20 fix.
- [10 December](reports/2026-12-10_owner_session_4.md) covered C2 at 115200
  8O1, 8N2 and back to 8N1 after restart. D1 and D2 took drive 2 to address
  20 and back. S3 passed on the active tuple. Foreign tuples remain
  incomplete. Factory restore F1/F2 remains untested.

## Link loss, controller reset and USB faults (wired bench 18)

`python scripts/bench_link.py --case ID --run-dir build/bench/DATE_wb18_SLUG
--firmware IMAGE --commit TEXT [--windows S...] [--flash-dir DIR]` runs one
case on drive 4 per run folder (drives 1 and 2 are read before and after).
A case may need several console sessions: the fault happens between them with
the port closed. An RTS reset opens a new handle with DTR low and RTS high for
150 ms, as `bench_stress.py` does; a reflash runs the prepared esptool command
of the running image from `--flash-dir` (bootloader, partitions, boot_app0 and
the image); H2 starts the velocity run in a child process and kills it. The
later sessions open with no motor traffic until the case's first request.
Every reset or reflash follows `before_flash_check` in the same session; the
drive under test then starts its motion, the deliberate D11 deviation. Cases:
R0 (image regression), RV (`recover` during velocity), H1, H2, W1, W2, W3, G1,
G2, PR (a separate baseline comparison and profile restoration for 1, 2, 4).
PR cannot replace the original snapshot of a stress case. Link cases R0,
H1, W2, G1, G2, L3, L4 and U1 require drive 4 position evidence. The
+200 check move in link L1 has the same requirement. This L1 is separate
from the limits trial. L4 checks
the [original profile on each member](reports/2026-12-27_offline_followup.md#multiple-drives)
before switching, with no second cleanup if a stop or inverse fails.
L1–L4 and U1 require hands-on cable pulls and are deferred. The harness
requires `--owner-present` for these cases. L2, L4 and U1 ran on 7 December 2026
([bus faults](reports/2026-12-07_bus_faults.md)). L1 and L3 need an RS485
break at one drive, which this fixture lacks: each drive's power and RS485
share one plug.
W1 binds soft limits at +-150000 after `home 35 120 60 100` (only `0x0031`
differs from the baseline) and restores the homing words at the end with
`home 24 120 60 100`, whose staging writes the baseline words; its search is
stopped at once. Each folder holds `link.json` (detail, timeline, events,
samples) beside the session files (`session`, `after`, `start_N`, `end_N`,
`restore`, `child`). Results:
[wired bench 18](reports/2026-11-20_wired_bench_18_link_loss_and_host_faults.md).
