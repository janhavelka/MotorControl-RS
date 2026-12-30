# Repeatable verification and core packages

Use the commands below to verify the current source and produce a core package.
The package version comes from `library.json`; generated headers and installed
CMake metadata must agree. Software checks do not establish motor or electrical
qualification. Older candidate and hardware records remain under
[reports](archive/reports/ess_release_30_2026-10-05.md) with their original versions,
commits and hashes.

Run from the repository root with Python 3.10+, CMake/CTest 3.26+, Ninja and
GCC or Clang with GNU/LLVM `nm` available to CMake. The verifier is qualified
on Windows MinGW GCC and hosted Linux GCC/Clang; MSVC verification remains
unqualified. Tests require unoptimized Python: do not set `PYTHONOPTIMIZE`.
Install the offline PDF checker dependencies once:

```sh
python -m pip install -r scripts/requirements-verification.txt
python scripts/verify.py --mode quick
python scripts/verify.py --mode full
```

The core build still supports CMake 3.16. The verifier uses CTest's
[fail-on-zero-tests option](https://cmake.org/cmake/help/latest/manual/ctest.1.html#cmdoption-ctest-no-tests),
which requires 3.26.

Quick runs all registered Release native/Python suites, generated register and
version checks, operation inventory, offline reference hashes and local Markdown
links. The contrast, LC57BK and TL57 bundles each run in a separate offline
step. Both Lichuan checkers compare the retained extracts page by page against
the original PDFs using the pinned PyMuPDF version. They also check the
register, vector and model ledgers. LC57BK also checks its named operations,
checks the generated access table and catalogue, compares all 21 published
frame literals with the vector ledger and exercises the compiled codecs. LC57BK
probe, owner and application suites cover the integration. A separate parity
suite feeds both firmware frontends' fake-port transcripts to the bench client. Quick then exports the reviewed core-only
package, checks every ZIP member and its bytes, extracts that archive, builds/installs it, and
builds/runs independent source and exact-version `find_package` consumers.
Every public header compiles alone in strict C++11 and C++17; C++17 consumers
disable RTTI. The codec-only source and installed consumers each link ESS,
LC57BK and TL57. Symbol checks exclude all three descriptive catalogues.
The static CMake target exports the configured install include path.
No examples, Python, vendor files or sibling repository are package dependencies.

Full additionally builds the four pinned Arduino environments and native IDF
S3 firmware, core-only S3/S2 consumers and the portable S2 application fixture.
Export the pinned ESP-IDF 5.5.5 SDK/tool environment first. `--idf-path PATH`
and `--idf-python PATH` select an existing SDK and its Python environment.
PlatformIO must already be installed; Windows falls back to the repository's
managed-Core wrapper. No SDK or tool is installed silently.

CI separates the same full checks with `--firmware arduino` and `--firmware idf`;
each explicitly selected run also executes quick checks. Hosted Ubuntu GCC and
Clang jobs cover compiler differences. Firmware jobs use the pinned PlatformIO
platform and IDF container. They compile firmware and do not access COM13,
flash hardware, run motion or assert hardware qualification. Local Windows GCC
verification is recorded separately from hosted CI execution.

Every run uses a new `build/verify/<timestamp>` directory, or a new directory
chosen with `--build-dir PATH`. Existing output is rejected. Logs and
`summary.json` retain exact commands, durations, failure status and package
SHA-256. The ZIP uses stable entry order, timestamps and permissions. A missing
tool/input, unregistered suite, empty/skipped test or failing command is a
failure. Registration checks require the actual interpreter, script, native
executable and check arguments; per-test Python optimization overrides fail.
CTest properties that turn a failing exit into PASS are also rejected.
Both summary and detailed logs must contain a completed CTest result; empty,
command-only, listing-only or incomplete summary logs fail verification.
Reference checks are offline; original vendor bytes remain separately
licensed. Local links are checked in maintained documents, active/archived
prompts and report/archive indexes. Dated report bodies and PDF extracts keep
their historical link-source exemption; links to those files must still resolve.
External URLs, anchors and explicitly named sibling reference repositories are
not availability claims.

For a clean check, use a fresh checkout or a staging copy of tracked source
plus the reviewed changes, with no `.pio` or build outputs. Tool download caches
may remain external. A verifier run never deletes existing builds, evidence or
flash backups.

The exported ZIP contains only `include`, `src`, root CMake and metadata,
license, README and changelog. It can be unpacked anywhere and consumed without
repository-private helpers:

```sh
cmake -S MotorControlRS -B core-build -G Ninja -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/absolute/core-install
cmake --build core-build
cmake --install core-build
cmake -S consumer -B consumer-build -G Ninja -DCMAKE_PREFIX_PATH=/absolute/core-install
cmake --build consumer-build
```

An independent consumer needs only its own CMake project/main and
`find_package(MotorControlRS 1.2.0 EXACT CONFIG REQUIRED)` followed by linking
`MotorControlRS::MotorControlRS`. The checked consumer fixture also supports
`MOTORCONTROLRS_SOURCE_DIR` and `MOTORCONTROLRS_HEADERS_DIR` for direct source
and individual-header checks. Hardware and endurance dispositions remain in
their owning reports; a green verifier is software/build evidence.

The consumer fixture includes ESS input-start window coverage, TL57 JOG
admission at the speed limit, native velocity/homing observations, both scalar
setters, stored position interruption intent and representative admitted homing
families. It executes against both the exported source and installed package,
under C++11 and C++17 (RTTI disabled for C++17). See the
[stage14 storage review](reports/2026-11-02_ess_portability.md) for compiler-specific
layout/stack deltas and their limits; these do not establish runtime MCU headroom.

## Test evidence

Derive expected frames and limits from reviewed sources, independently of the
code under test. Exercise real core, owner and console paths with scripted
transport/time. Cover failures at the owning boundary: stale replies, deadlines,
possible writes, cancellation, result capacity and stop priority. A simulated
successful outcome is not an operation test or physical evidence.

## API documentation

Install Doxygen separately, then run from the repository root:

```sh
doxygen docs/Doxyfile
```

Open `build/doxygen/html/index.html`. This includes the installed core headers
and the standalone application/console interfaces, including group, staging and
qualification types. The application headers remain example interfaces; they
are not part of the installed core package. Documentation errors fail the
command. Undocumented declarations are included; this is not a check that every
declaration has a comment.

Doxygen is a local check, separate from `verify.py` and CI. CI checks header
compilation and consumers but does not render API documentation.

## Driver prompt checks

Run `python scripts/check_promptset.py` for the active ESS sequence and
`python test/promptset_check_test.py` for validator regressions and both
the current and archived wired sets. The ESS list in `SEQUENCE.json`
determines run order. IDs remain stable across reordering. Prerequisites
must appear earlier in the list and the assignment index must match it.
The tests check the offline block (13–18), stage gates, exact
prerequisites and assignments of the four ledger gaps against
their historical owners and current stage links. For the
[AgentCore handoff](prompts/ess_driver/README.md#agentcore-handoff),
the checker resolves archived filenames under
[`docs/archive/prompts/ess_driver`](archive/prompts/ess_driver/README.md).
The in-place case specifications 05, 06 and 08–11 retain their cited
paths. All archived assignments require a dated report and a Complete
row, except 04, 05, 06, 08 and 11 may retain their Blocked outcomes.
Use `python scripts/hil.py --check` to validate the offline inventory
and compare both image-specific stage 01 joins with their saved matrices.
Use `python scripts/hil.py --plan` to inspect case coverage and refusals.
CTest registers `hil_runner` for transcripts, refusals and fail-stop behavior.
`hil_campaign` uses both native owners with fake UARTs. It checks nested
exits, records, the fourteen wired controls, both K2 mixes, PT and
input trials, switch choices, both S4 modes, tuning, and the separately
declared LC57BK and TL57 read fixtures. The test prepares every nested
selector. It also checks missing member stops, settling drift, damaged
inverse evidence and pending work in health samples. K1 checks the original
arm results, PT readbacks, layout and stopped pairs before and after
restoration. K2 checks command terminals and retains the three-station
interlock for each simulated reset. Keep controller trace losses visible.
Do not edit the checked inputs
between preparation and execution. Both modes recheck the plan. The long
K1 replay runs separately. See the [replay commands](bench_scenarios.md#offline-hil-replay).
The promptset tests enforce
the G0 queue 07, 19, 20, 21 before the separately selected physical
campaign in 12. An inventory check cannot grant execution or qualification.
Keep 15 independent of group
readiness and 18 independent of endurance cleanup. The lead verifies
the actual evidence, CI and synchronization separately. CTest runs both
checks.

## Fixture plan review

Freeze the host and both S3 images from the same checkout. Use a fresh
output directory for each command that creates evidence. The full command
also performs the quick checks.

```text
python scripts/verify.py --mode full --firmware all --candidate-inputs --build-dir BUILD --idf-path SDK --idf-python IDF_PYTHON
python scripts/hil.py --stage-candidate INPUTS.json --out SOFTWARE
python scripts/hil.py --check-candidate SOFTWARE/candidate.json
```

`INPUTS.json` contains one field, `verification`, the absolute path of
`BUILD/summary.json`. Keep the original ZIP, build outputs, logs and
local paths. Check the candidate file hash against the signed-off record
before use. Changing a procedure, case, dependency pin, runner, binary or
check log invalidates the record. The stage 21 and 12 progress rows
can change independently. Each selection still pins its own revision.
Rerun the affected checks and stage a new candidate after a change.
The [stage 21 report](reports/2026-12-30_ess_21.md) gives the build,
simulation and strict per-image checks. Keep the two empty companions
separate from historical and simulated observations.

Use the [case register](prompts/ess_driver/README.md#assignments),
[common gates](prompts/ess_driver/COMMON.md#gates-and-live-work) and
`hil.py --plan`. Read both `cases` and `fixture_holds`. An offline route
may remain closed on a fixture. The simulation inputs in
[offline replay](bench_scenarios.md#offline-hil-replay) cannot authorize
a physical selection. Prepare a request only for a separately admitted
fixture and image. Use local absolute file paths. Keep declarations,
private evidence and plans out of Git.

| JSON object | Required fields and checks |
| --- | --- |
| Request | `candidate` points to the verified candidate file, `declaration` to the operator's JSON file. `selection` is the object below. |
| Selection | `framework` is `arduino` or `idf`. Set `fixture` to `ess`, `lc57bk` or `tl57`. Supply `cases` in order. Include the applicable `relations`, `relay_used` and `prior_l1` below. No tapes or arbitrary console commands. |
| Declaration | Repeat `framework`, `fixture` and exact `cases`. Supply the local `date` as YYYY-MM-DD, `gate`, `authorization`, `candidate_sha256`, `installed_image_sha256` in uppercase and an `installed_image_record` path. Record how the actual installation was identified. A local binary or version response alone cannot establish that fact. |
| Procedure | In the declaration describe `known_state`, `wiring`, `bounds`, `independent_stop`, `restore` and `abort`. Include the measured prerequisites and exact stop and return commands. Review each against the generated steps. Use G2 for stop checks and actions. G1 is limited to eligible reads. |
| ESS | Use the candidate's `fixture.board`, `members` of `[1,2,4]`, `serial` of `115200 8N1` and actual cumulative `relay_used` for both relays in the declaration. Match those totals in workload selections. Check remaining capacity for the entire trial and cleanup. |
| Other fixtures | Supply the separately authorized `board` object with `port`, `usb` as uppercase VID:PID and `serial` as USB serial number. Declare `members` of `[2]` and `serial` of `38400 8N1` at declaration level. Use the actual matching profile, address and serial setup. The ESS board is refused. |

For ESS actions start with `ESS/B01/1,2,4`, `ESS/standstill/1,2,4`,
`ESS/wb19/D1`, `ESS/wb04/H06`, `ESS/stop-check/1,2,4`. Expand each
comma list into three separate IDs with the same prefix. Then select
one action. Keep W0b before W0c and smoke before segmented K1.
Use the exact case IDs for `relations`, including expanded K1 segments.
Each value is the [member array](bench_scenarios.md#group-position-evidence).
Use paths to independent records for `evidence` and, where required,
`activation_evidence`. Verify their contents, identity, configuration,
layout and measured minimum before approving the plan. File presence
and a matching hash do not establish the measurement. Mode 1 S4 also
requires `prior_l1` pointing to the separate closed fixture campaign
with all three verified trials. The K2 comparisons remain excluded on
the current bench because the stress client cannot reinstall the
drive 4 qualification. Keep each Lichuan read branch separate.

Check the sum of the step `relay_reserve` values against the remaining
10,000 operations per relay. The runner reserves H01's two relay outputs,
the limit pulses, M01's three mapping phases, F04 delay trials and the
wired PT workload separately.
It caps a PT or velocity selector step at 64 ON attempts per relay and
switch emulation at 64 per planned trial per relay. Review the expanded
choices and offsets. These caps include renewals. A request over the cap
fails before transmission. OFF and stop remain available. Carry the
recorded `relay_attempts` forward, including uncertain requests. After
an interruption retain the full reservation until reconciled.

```text
python scripts/hil.py --prepare-fixture REQUEST.json --out PLAN.json
```

Inspect the entire plan, including omitted cases and per-step headroom.
The operator reviews the printed `plan_sha256` with that plan.
Only a separate stage 12 session with the four reviewed software stages
Complete and 12 Partial may use the following **live** entry point.
It requires the reviewed clean revision. Never run this during G0.

```text
python scripts/hil.py --run-fixture PLAN.json --reviewed-sha256 APPROVED_DIGEST --out build/bench/YYYY-MM-DD_wb12_slug
```

The runner rechecks the inputs, creates the exclusive live-open record,
checks the board before opening and uses one port owner at a time.
The same case handlers and graders serve both transports. Exit 1 means
refusal or an input or storage error. Exit 2 means campaign failure or
invalid command syntax. Exit 0 still requires review of actual effects.
On failure check the open record before any further work. Preserve it
until actual state and port closure are reconciled. Never resume a
pending write. A completed run retains the open record and closed plan
in its folder. Use the [report template](reports/2026-12-30_ess_21.md#stage-12-report-template)
and repeat the strict join for that image. No mode grants physical
credit automatically.

## First release tag

The existing annotated `v1.0.0` tag points to
`4125a092d91b4b6423d1664ee51fff209110006f` (local and remote verified on
11 October). Earlier `0.x` numbers were development snapshots, not published
releases. Do not recreate the tag or change versions recorded in old evidence.
The [1.1.0 scope](releases/1.1.0.md) records that release's commit, tag and
checks; [standalone 19](archive/prompts/standalone/19_release.md) is its procedure.

For future releases, create an annotated tag only after the release commit is
pushed and all four CI jobs pass. Push the tag, then check its new CI run. A tag
does not publish a GitHub Release; publication is a separate GitHub action.
The active remote was verified on 11 October as `janhavelka/MotorControl-RS`;
the [repository rename](archive/reports/2026-10-11_repository_rename.md) has completed for this checkout.

GitHub's automatically generated source archives contain the repository,
including separately licensed vendor references. The verifier's
`MotorControl-RS-<version>.zip` (`MotorControl-RS-1.2.0.zip` for 1.2.0) is the
smaller core-only distribution; attach that ZIP when a consumer needs only the
library. Its SHA-256 is recorded in the verifier's `summary.json`.

Earlier measurements are preserved in [early verification history](archive/reports/early_verification_history.md).
