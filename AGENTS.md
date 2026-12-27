# MotorControl-RS engineering guidance

## Writing

Use short, plain engineering language in code comments, documentation, commit
messages and reports. State the behavior, evidence and remaining limits directly.
Keep current instructions separate from dated test records.

## CI and local verification

- Work with CI in mind from the start: inspect the relevant workflows and checks
  before implementation, reuse their commands, and keep changes compatible with
  their platforms, pinned dependencies, generated files and test registration.
- Run focused local checks for each change. Reserve remote CI dispatch and waiting
  for major changes: substantial behavior/API changes, cross-module integration,
  persistence/security changes, build/toolchain/dependency/workflow changes, and
  release or major integration milestones. Judge impact, not just diff size.
- Small documentation, comment, formatting and low-risk isolated edits need
  appropriate local verification, not a CI run after every commit or push. Batch
  related work before requesting CI; do not repeatedly dispatch unchanged suites.
- For major changes, use existing CI and verify the exact final commit through
  terminal results; dispatch it if needed. Fix confirmed failures without weakening
  checks. Report checks not run, blocked or failed honestly; never claim an older
  green run verifies a new commit. Honor required merge/release checks and existing
  hooks; do not change workflow triggers or bypass checks to avoid CI.
- Before tagging a release, check CI for every commit pushed for the release
  and for the exact commit to tag. Fix each failure at its cause without
  weakening checks, push the fix and tag only a commit whose complete CI run
  passed. After pushing the tag, confirm its own CI run passes. If a run fails
  before the release is published, fix it and move the unpublished tag to the
  fixed commit. Report each failed run with its cause and fixing commit.

## Git workflow

For an [ESS AgentCore run](docs/prompts/ess_driver/COMMON.md#agentcore-work-and-review),
the lead starts with a clean, exclusive checkout on `main` and the old
scheduled runner stopped. AgentCore stages all changes even after a
cancellation. Keep unrelated work out of this checkout. AgentCore owns
synchronization, commits and pushes. Work and review sessions use read-only
Git, run the checks themselves and leave edits unstaged. The lead verifies
the push and any required CI on the exact revision.

### Outside AgentCore

- Before editing, fetch and inspect the current branch and upstream; fast-forward
  only when safe.
- Keep the whole promptset on its existing branch. Do not create a branch or
  worktree per prompt or agent unless the user asks.
- Assume concurrent agents. Preserve unrelated changes; never stash, discard,
  overwrite, or commit them. A dirty worktree alone is not a blocker.
- After relevant checks pass, stage only your own files or hunks, then commit
  and push each meaningful completed chunk, including multiple times within
  one prompt and before finishing. No further permission is needed.
- When using subagents, the lead owns Git mutations for their shared work.
- Confirm upstream synchronization. Follow the CI and local verification policy
  above; report conflicts or sync failures and never force-push to resolve them.

## Current scope

The current version is 1.2.0 (first release 1.0.0, scope kept in
`docs/releases/1.0.0.md`). Implemented code includes exact units/targets,
checked ESS codecs, typed reads/settings and bounded motion/action/discovery
sequences, plus the LC57BK and TL57 Lichuan profiles in software only. Arduino
and native ESP-IDF share the standalone owner and console. Scope and
qualification are in `docs/releases/1.2.0.md`; four named native-family
gaps remain. Stored PT targets are signed at word order 0 within
+-0x0FFFFFFF (wired bench 21) and PV record speeds signed within +-3000;
`absolute` PT stays refused. Do not infer full native coverage
or physical qualification from the register catalogue or a successful build.
The [ESS driver assignments](docs/prompts/ess_driver/README.md) define
the remaining base work. Qualify actual drive procedures through the ordinary
API and reference firmware. Close supported defects and add the smallest
tested operation needed for a specific missing driver procedure. Identify
the caller and acceptance test. A documented unsupported operation or
unresolved vendor question can be a valid outcome. Keep product workflows,
coordination and recovery decisions in the consuming firmware. Outside this
set, expand behavior only for a concrete consumer need. Follow the
[roadmap](docs/roadmap.md). Archived prompts preserve evidence only.

Keep the core framework-independent and ESS-first. Firmware owns its adapter,
bus, machine policy and product qualification. Preserve the reference examples
and original downloaded references. Leadshine is a design reference.
CANopen lives in MotorControl-CAN. Keep one documented motion vocabulary and behavioral
contract across the libraries, with independent protocol implementations and
application bus owners. Extract shared units/types only after the second
implementation demonstrates concrete reuse; do not add a universal transport
engine or a speculative common framework here. The accepted package name is
`MotorControl-RS`; C++ namespace, include directory and CMake identity are
`MotorControlRS`. Keep firmware backups and bench evidence separate from
disposable build caches.

## Delivery workflow

Treat FieldCore-node as a read-only reference. Develop and test the transport
in this repository. Changes to FieldCore require separate authorization.

Follow the CI and local verification policy above. Include relevant local checks
and any major-change CI requirements in delegated tasks; the lead owns shared
Git changes and required CI verification.

For every implementation or audit prompt, inspect the actual source and affected
callers/tests in this repository and the relevant current FieldCore source
read-only. Check conventions and integration boundaries against code, not only
historical reports. Record deliberate differences; matching FieldCore does not
mean importing its framework types or replacing its other device protocols.

## Backlog and available bench

Maintain [the implementation backlog](docs/backlog.md) as features, open
questions and verification work are resolved. Mark implementation and
hardware evidence independently; a documented contract is not completed code.
Keep [the release roadmap](docs/roadmap.md) current as implementation and
qualification sharpen its milestones. Run a short hardware regression on the
authorized bench when new behavior reaches the board, plus focused feature
checks. Record unperformed hardware checks explicitly; quick regressions do
not replace the later soak and electrical qualification gates.

When hardware tests expose a bug or unexpected behavior, rerun the failing
scenario deliberately and add the diagnostics needed to establish its root
cause. Retain the firmware/settings, raw traffic, timing, task/service gaps,
errors and resource measurements relevant to distinguishing competing causes.
Use bounded diagnostics and account for their effect on timing. Do not treat
a later passing run, guessed cause, relaxed timeout or hidden retry as a fix.
Once the cause is established, apply the simplest proper fix or refactor the
affected code rather than adding a workaround that only hides the symptom.
Rerun the original failing hardware scenario and a short regression of existing
functionality; add a native regression where the failure can be represented.
Record the cause, evidence, fix and verification in the relevant report/backlog.
If evidence is insufficient, keep the issue explicitly unresolved and state
which measurement is missing. Deliberate test reruns must still respect the
existing prohibition on automatically replaying an uncertain motor write.

### Current bench authorization

The owner authorizes unattended tests on the existing three clamped,
free-shaft ESS23-RS20 drives at addresses 1, 2 and 4. Routine tests on
this fixture need no further permission. See the [bench guide](docs/hardware_bench.md)
and [wired I/O](docs/bench_io.md). Follow the [ESS execution contract](docs/prompts/ess_driver/COMMON.md#gates-and-live-work)
for test gates, interlocks and restoration. Archived instructions and the
expired absence rules do not govern current runs.

- Verify COM13, USB identity, firmware, drive settings and actual I/O
  assignments before use. Preserve framing, encoding and freshness checks.
  A write echo alone cannot confirm execution.
- The owner permits velocity, JOG, input starts, wired I/O, homing, limits,
  stored segments, long runs, link loss, communication changes, saves,
  factory restore and faults that require a restart. Respect each case's
  bounds. Prepare stops and the route back first. Record before-values,
  retain evidence and never automatically replay an uncertain write.
- Leave every drive at its baseline address, serial setting and values.
  Document any uncertainty, deviation or required owner action.
- Under the 11 December direction, defer hands-on steps, including power
  cycles, plug pulls, DIP changes, rewiring and new equipment. No remote
  power control exists. Keep the wiring as found. Record any later change
  in owner direction here and in the bench guide.
- The owner separately authorized the [27 December recovery and gated
  regression](docs/reports/2026-12-27_offline_followup.md#bench-recovery).
  Recovery is complete. Keep the L1 start-speed gate and hands-on deferrals.

### Production and diagnostic paths

Supported motor behavior belongs in the regular library API and ordinary
firmware. Runtime debug mode observes and exercises that same production
path. Do not introduce separate motor semantics or an analyzer admission
flag. The user owns correct wiring and electrical installation. Firmware
owns documented commands, sequencing, framing, timing and evidence handling.
HIL-specific diagnostics may measure software timing. Passive raw/decoded RS485
observation must copy owner traffic without consuming bytes from normal protocol
processing or blocking transactions under observer/console pressure.

## Read before implementing

1. `README.md` and `docs/README.md`.
2. `docs/architecture.md`, `docs/axis_contract.md`,
   `docs/profile_contract.md`, `docs/cli_contract.md`, and
   `docs/reference/02_ecosystem_review.md` for the inspected sibling contracts
   and intentional ESS choices.
   Read `docs/discovery_contract.md` for non-changing probes/discovery,
   `docs/backlog.md` for remaining work, and `docs/hardware_bench.md` before
   live tests.
3. `docs/reference/00_document_inventory.md` and `sources.json`.
4. `docs/reference/01_implementation_reference.md`,
   `docs/reference/05_ess_register_catalog.md`, and
   `docs/reference/06_encoder_units.md`. Read
   `docs/reference/09_timing_and_gap_audit.md` for framing and unresolved
   response, configuration and motion timing before transport/workflow work.
   Read `docs/runner.md`, `docs/esp32_probe.md`, `docs/reports/README.md` and
   `docs/reference/10_runner_platform_review.md`
   before runner, ESP32 adapter or automated bench work.
   Read
   `docs/reference/04_esp32_bench.md` before board/example work.
   Read `docs/reference/08_serial_protocol_review.md` before extending codecs
   to another manufacturer; contrasting manuals are preserved under
   `docs/vendor/contrasts/` with their own source/hash manifest.
5. The original vendor function and hardware manuals in `docs/vendor/`.

The original PDFs are authoritative for documented motor behavior. Searchable
extracts may scramble tables, omit figures, or lose notation. Check the actual
PDF page before turning an ambiguous table into constants or code. The
function manual covers multiple product families: use the ESS-RS material,
not unrelated DM-PR registers. Record unresolved documentation/firmware
differences instead of guessing. Qualification is specific to each recorded
image, operation and fixture; do not generalize finite bench results to full
native coverage, all motion modes or electrical timing qualification.

## Intended structure and architecture

- This library targets RS485-controlled motors through independent drive
  profiles. FieldCore-node's RodTester already has a motor module and native
  application integration. Its selected board/backend and physical qualification
  remain consumer-owned work; inspect it read-only as a current reference.
  Do not import E2 sensor-bus, CO2control product, cloud, settings service or
  product composition requirements. Historical bench labels are not APIs.
- Keep MCU-specific adapters and load fixtures outside the reusable core.
  The ESP32-S3 adapter takes explicit TX/RX/DE pins and direction polarity;
  the standalone application supplies its bench wiring. Neither an MCU nor
  PSRAM is a prerequisite for consuming the core or portable runner.
- External drive I/O may be unused. Distinguish unconnected wiring from a
  disabled function assignment; use the profile's documented no-function
  value rather than polarity tricks. ESS input/output function 0 means no
  function. Require physical inputs only for operations that need them, and
  never silently disable inputs, limits or stops during serial motion setup.
- Common public headers: `include/MotorControlRS/`, namespace
  `MotorControlRS`; ESS headers: `include/MotorControlRS/profiles/ess_rs/`, namespace
  `MotorControlRS::ESS_RS`; implementation: `src/`.
- Follow the current stateless codec boundary in `../SHZK-PT`, `../VTN4xx`,
  and `../VibWire-108`. Do not copy their device registers or constants.
- Profile codecs are bounded frame builders, validators, decoders and checked
  response parsers using caller-supplied buffers and capacities. The common
  axis layer supplies typed motion intent, explicit units and checked
  conversion; optional reusable sequencing advances bounded caller-owned
  state from supplied events/time and yields work without performing I/O.
- Keep reusable code independent of Arduino, ESP-IDF, GPIO, UART, clocks,
  FreeRTOS, logging, heap allocation, retries, and storage.
- Applications own transport, DE/RE, framing/timing, timeouts, scheduling,
  shared-bus arbitration, retries, commissioning and machine workflows.
  They execute yielded profile sequences and retain contexts, caches and
  health policy. Arduino, native ESP-IDF and FieldCore are independent
  consumers; no framework or FieldCore types enter the reusable core.
- Steps/counts, turns, degrees, radians and configured linear travel are
  public API concepts, not CLI-only conversions. Distinguish motor steps,
  command subdivisions, encoder counts, motor shaft and load coordinates.
  Require explicit scale/origin, checked range/rounding and angle path policy
  when preparing motion. The current pure conversion API handles signed
  displacement, velocity and acceleration; it does not establish an origin.
  Unresolved conversion or unsupported capability must fail before writes.
- Expose supported native operations through typed profile extensions. Record
  the scope for each family/model/protocol/firmware. A generic register
  escape hatch is not typed command coverage. Track unresolved fields,
  implementation coverage and hardware qualification separately; never invent
  commands for capabilities available only through external inputs.
- Keep the agreed generic builder/parser vocabulary; use short, direct helper
  names such as `readWord`, `checkReply` and `writeHeader`. All ESS
  frame parsers require request expectations; output capacity is not the
  expected register count. Payload outputs stay unchanged on error, with an
  explicit output count reset to zero.
- Keep codec `Status`, decoded motor alarms/flags, command outcome, and
  application health/freshness separate. The codec has no lifecycle or health
  service and retains no caller buffers.
- Validate expected slave address, function, exact length, byte count, CRC,
  and applicable write echoes before publishing decoded results.
- Make motion, enable/disable, homing, reset, persistent writes, and
  communication-setting changes explicit operations.
- A write acknowledgement does not prove motion completion. A timeout after
  transmission may leave execution unknown; do not inherit sensor retry or
  recovery replay policies. Local cancellation is not a motor stop.
- Stop can interrupt an active operation with explicit deceleration and queue
  semantics while the bus owner settles any in-flight transaction. Profiles
  expose required service deadlines; missed refreshes do not prove a stop.
- Example `status`/`health` are cached; explicit read/check commands refresh
  them. `reset` clears local statistics only, `recover` is host transport
  recovery, and motor operations use explicit names on every platform.
  Common and native CLI commands call the same public API available to upper
  firmware. Equivalent Arduino/ESP-IDF builds share command semantics and
  profile coverage; platform adapters own I/O.
- Each drive profile must account for discovery and an optional minimal,
  non-changing presence probe. `probe`/`ping` use `prepareProbe`; full identity
  reads remain separate. Manufacturer filtering selects reviewed profiles,
  not a universal manufacturer command. Unsupported probes return clearly
  before TX; discovery never guesses writes, clears read-to-clear state, or
  treats an ambiguous responder as a confirmed model. Applications own bounded
  scans and bus scheduling; see the discovery contract.
- FieldCore integration belongs in its device module and existing bus owner.
  RodTester now has typed motor results, 21-byte TX storage and explicit RTU/echo
  policy. Its Arduino backend still leaves RX closure timing unqualified;
  selected-target and physical qualification remain separate consumer gates.
- Establish supported register widths, signedness, scaling, word order,
  request limits, and exception behavior from the relevant vendor pages.
- ESS FC03 permits at most 16 reviewed readable words; FC06 excludes paired
  halves. FC10 admits the four documented windows 0x0024/2, 0x0021/5,
  0x001D/3 and 0x0031/6, the soft-limit pairs 0x0037/2 and 0x0039/2 promoted
  by wired bench 10, and the sixteen stored PT target pairs 0x0060 + 6(n-1)/2
  (n = 1..16) promoted by wired bench 13 W0a (D10, measured order 0 on
  0x4EEA/0x0029) and signed by wired bench 21 W0b/W0c; not a claimed device-wide
  maximum. Probe reads model register 0x0000/one word. No experiment window
  remains; a new one needs a new D4/D10 decision. Generate compact codec access
  policy from the same register ledger; basic codec use must not require
  linking the descriptive catalogue strings.
  Raw codecs validate wire shape/access, not value meaning, motion readiness
  or persistence. Keep generic RTU mechanics private and profile policy explicit.
- Keep board pins and platform adapters under `examples/common/`.
- Preserve the runner's physical TX completion and RX interval/watermark
  contracts. Polling timestamps bound observations; they are not exact wire times.
  Ambiguous intervals fail explicitly. The bench turnaround exception is not
  a family-wide timing guarantee. No automatic retries or silent
  late-response recovery; FRAME still requires the checked profile parser.
- Keep fixed storage caller-owned. Prefer PSRAM for larger task-context
  traces, retained frames and caches in ESP32 applications; keep
  ISR/cache-disabled/driver-required storage and stacks internal as required
  by the actual platform contract. Measure sizes and memory watermarks.
- Maintain the bounded Python probe/stress/health tools with the console;
  add motor-state automation when typed state reads exist.
- Maintain native protocol tests and build/package metadata with code changes.
  Match sibling conventions for Doxygen API comments, ESP32-S2/S3 examples,
  and framework-neutral consumption. Do not claim unperformed hardware tests.

## Reference maintenance

`scripts/prepare_references.py` downloads references, validates file formats,
extracts PDF text, and records SHA-256 hashes. It refuses to replace an existing
file whose content differs. Review source changes before updating snapshots.
The software archive is a commissioning reference; do not execute it as part
of documentation preparation. Vendor files are not covered by any future
library license. The ESS JSON catalogue is the register transcription source;
regenerate its C++ tables with `scripts/generate_ess_registers.py` and check
them with `--check`. Keep firmware uncertainties visible in that source.
Its gap ledger accounts for every word through 0x013F. Undocumented gaps are
not registers to invent or include in read/write windows.

`scripts/prepare_serial_contrasts.py` preserves the additional manufacturer
manuals and verifies `serial_contrasts_sources.json` offline with `--check`.
It also refuses changed snapshot bytes. These references inform the design;
they do not establish support for the compared drives.

## Commit and pull request attribution

Credit human contributors for their work. Omit AI co-author trailers, AI-generated
signatures or sign-offs, generated-by footers, session links, and other AI
attribution from commit messages and pull request titles and descriptions.
