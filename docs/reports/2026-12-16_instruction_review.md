# Instruction and ignore-rule review

Date: 2026-12-16. Reviewed revision: `main` at
`a519d0fce41bc563ea8ddfc322021d3b948e4ef3`. Origin: a cross-repository
documentation review on 2026-12-16. Status: review record for the owner; no
correction applied.

This is a documentation review. Nothing was built, flashed or run and no
frame was sent. The proposed corrections are
suggestions to review; they are not instructions to apply without review.
**Decision** marks a point that needs the owner.

The review started at `9195812`. `main` advanced to `a519d0f` during it; the
files cited below (`AGENTS.md`, `.gitignore`, `docs/esp32_probe.md`) are
identical in both commits, and every citation was read from `a519d0f`. The
working tree held two untracked files from another session; they were not
read or touched. This record and its row in `docs/reports/README.md` are the
only changes.

## Review summary

The candidate points for this repository were checked one by one against the
committed files. Three are filed; the others are listed under "Checked and not
filed" with the reason.

| ID | Severity | Finding | Kind |
| --- | --- | --- | --- |
| X01 | Medium | Three dated rules for hands-on bench steps stand side by side in `AGENTS.md`, and the bench contract it points to does not carry the latest one | **Decision**, then a correction |
| X02 | Low | Superseded authorization records and an old fixture description remain in `AGENTS.md` as instruction text | Correction |
| X03 | Low | `.gitignore` covers the generated ESP-IDF configuration of two of the three ESP-IDF projects | Correction |

## Method

- Read at the commit: `AGENTS.md`, `CLAUDE.md`, `README.md`, `.gitignore`,
  `library.json`, `docs/hardware_bench.md`, `docs/esp32_probe.md`,
  `docs/runner.md`, `docs/ess_velocity.md`,
  `docs/reference/09_timing_and_gap_audit.md`,
  `docs/prompts/ess_wired_bench/COMMON.md` and `README.md` there,
  `docs/reports/README.md`, `scripts/verify.py` and the two consumer READMEs
  under `test/`. The repository has no `CONTRIBUTING.md` or `SECURITY.md`.
- For each candidate the cited lines were opened and the repository was
  searched for a later statement that already settles the point.
- Evidence is cited as `path:line` at `a519d0f`.

## Findings

### X01. Three dated rules for hands-on steps. Medium. **Decision**

Claim: `AGENTS.md` gives three rules, dated 18 November, 8 December and
11 December, for a bench step that needs a person. The first two say to ask
the owner. The third says not to plan such steps. The file does not say
whether the third replaces the first two for a power cycle or a plug pull,
and the bench contract that the file points to still carries only the second.

Evidence:

- `AGENTS.md:156-157` (18 November) "Remote power control still does not
  exist; ask the owner to power-cycle when a test needs a restart."
- `AGENTS.md:165-166` (8 December, D19) "Hands-on steps (power cycle, plug
  pull, rewiring, DIP switch) are asked for once with the exact action and not
  waited on."
- `AGENTS.md:172-175` (11 December) "wiring and hardware changes are deferred
  until the owner says otherwise. Do not plan rewiring, new fixtures or
  instruments, DIP changes or other hands-on steps; list work that needs them
  as deferred."
- `AGENTS.md:169-170` points to the wired-bench COMMON contract for details.
  `docs/prompts/ess_wired_bench/COMMON.md:207-211` (D19, rule 2) "**Hands-on
  steps** (power cycle, plug pull, rewiring, DIP switch, observation) are
  asked for once in the session with the exact action and the cases they
  unlock."
- `docs/prompts/ess_wired_bench/COMMON.md:97-99` "A power cycle, a cable pull
  or a rewiring needs the owner's hands (gate G3): ask for it once, with the
  exact action".
- `docs/prompts/ess_wired_bench/README.md:94-96` "executors ask for a hands-on
  step once, add a row for it here if it is not done in the session, and do
  not wait."
- `docs/hardware_bench.md:80` under "Current authorization, 18 November":
  "There is still no remote power control; ask the owner for a power cycle."
- `docs/reports/2026-12-16_camera_campaign_2.md:170-172` "Loaded mechanisms,
  linear travel, electrical timing and power cycles need hardware that is not
  on the bench (owner direction of 11 December)."

Checked: a search of `AGENTS.md`, `README.md`, `docs/hardware_bench.md`,
`docs/prompts/` and `docs/backlog.md` for the 11 December direction finds it
at `AGENTS.md:172-175` and as a reason at `docs/backlog.md:1562-1563` and
`:1646` only. The wired-bench contract and the bench guide do not carry it.
The 8 December rule itself lists a power cycle and a plug pull as hands-on
steps (`AGENTS.md:165`), so "other hands-on steps" at `AGENTS.md:174` can be
read to include them; the latest report reads it that way for power cycles.
Read the other way, the 11 December rule covers only wiring, fixtures,
instruments and DIP switches, and a power cycle is still requested once.
Both readings are consistent with the text.

Also noted: the 11 December rule holds "until the owner says otherwise" and
names "new fixtures or instruments". A camera was added to the bench for the
15 December campaign (`docs/bench_camera.md:3-4`). A search for "camera"
together with "owner" in the maintained documents finds no record of the
owner statement behind it, so the file gives no place where "says otherwise"
is recorded.

**Decision** for the owner: after 11 December, may an executor still ask
once for a power cycle or a plug pull, or are those deferred with the wiring
and hardware changes.

Smallest correction after the decision:

- Replace the three dated sentences about hands-on steps in `AGENTS.md` with
  one current paragraph that states the rule in force and where a later owner
  statement is recorded.
- Carry the 11 December direction into
  `docs/prompts/ess_wired_bench/COMMON.md` beside D19 rule 2, and into the
  "Current authorization" paragraph of `docs/hardware_bench.md`.

### X02. Superseded authorization records stay in the instruction file. Low

Claim: `AGENTS.md:118-146` keeps three dated paragraphs from October. One is
marked as superseded by its own last sentence. The other two describe a
fixture that no longer matches the bench and are not marked.

Evidence:

- `AGENTS.md:7` "Keep current instructions separate from dated test records."
- `AGENTS.md:135-146` "Updated user direction on 2026-10-04: [...] Do not
  replace finite position tests with unbounded velocity or moving link-loss
  experiments. (The 2026-11-18 authorization below supersedes these limits.)"
- `AGENTS.md:148-153` (18 November) authorizes "velocity, JOG and
  input-started motion [...] link-loss experiments" on "all three drives".
- `AGENTS.md:119-121` "As reported on 2026-10-02, COM13 connects to a board
  running" another project's firmware "with the motor on its RS485 bus. The
  motor has a green indicator, was left at defaults".
- `AGENTS.md:127-129` "Reconfirmed on 2026-10-04: only power and RS485 are
  connected to the ESS23-RS20. [...] there are no external switches, output
  loads or driven mechanics."
- `AGENTS.md:157-158` "The wired I/O fixture is in bench I/O" (link markup
  removed).
- `docs/hardware_bench.md:69-71` "The terminals are therefore **connected**
  [...] Earlier "unconnected terminal" entries describe the older setup."
- `docs/hardware_bench.md:80-81` "The narrower limits in the next three
  paragraphs are history."

Checked: the bench guide has already solved the same problem by stating the
current authorization first and labelling the older paragraphs as history.
`AGENTS.md` marks only the third October paragraph. A reader of `:118-133`
alone meets one motor, a board with other firmware and no wired I/O, none of
which describes the present bench (`docs/hardware_bench.md:73-74` three
drives, `:107-109` this repository's image). Some sentences in the old paragraphs
are still rules and are not repeated elsewhere in the section: inspect the
actual port, firmware and settings (`AGENTS.md:124`); unwired terminals do
not establish disabled function assignments (`AGENTS.md:133`); keep the
encoding, framing, stale-evidence and no-replay checks, and an echo is not a
confirmed write (`AGENTS.md:140-141`). A plain deletion would drop them.

Smallest correction: reduce `AGENTS.md:118-146` to the sentences that are
still rules, stated without dates, and leave the dated record to the bench
guide, which already keeps it.

### X03. Ignore rules cover two of the three ESP-IDF projects. Low

Claim: the repository builds three ESP-IDF projects. `.gitignore` ignores the
generated `sdkconfig` of two of them. A build of the third by its documented
commands leaves an untracked generated file in the source tree.

Evidence:

- `.gitignore:19-23` ignores `sdkconfig`, `sdkconfig.*` (except
  `sdkconfig.defaults`), `dependencies.lock` and `managed_components/` under
  `examples/probe_idf/`.
- `.gitignore:24-26` ignores `sdkconfig` and `sdkconfig.*` (except
  `sdkconfig.defaults`) under `test/idf_consumer/`.
- `scripts/verify.py:331-334` builds `examples/probe_idf`,
  `test/idf_consumer` (two targets) and `test/portability_consumer`.
- `scripts/verify.py:337-338` passes `-B <build>` and
  `-DSDKCONFIG=<build>/sdkconfig`, so the verifier writes nothing into the
  project folders.
- `test/portability_consumer/README.md:19-20` documents `idf.py -C
  test/portability_consumer -B $portableBuild ... set-target esp32s2` and
  `build`, with no `SDKCONFIG` argument.
- `test/portability_consumer/sdkconfig.defaults` is tracked; no ignore rule
  names `test/portability_consumer/`.

Checked: `.gitignore:5` (`build/`) covers the build directories the READMEs
use. Without an `SDKCONFIG` argument, ESP-IDF writes `sdkconfig` into the
project directory; the two existing rule groups exist for that file. The same
documented command for `test/idf_consumer`
(`test/idf_consumer/README.md:14`) is covered by `.gitignore:24-26`; the one
for `test/portability_consumer` is not. Not checked: no build was run, so
whether `dependencies.lock` also appears in the two `test/` projects was not
observed.

Smallest correction: add the three `test/portability_consumer/` lines that
mirror `.gitignore:24-26`. A repository-wide pattern is the alternative; a
bare `sdkconfig.*` would then also match the tracked fake header
`test/fakes/esp32_uart/sdkconfig.h`, so that form needs an exception for it.

## Checked and not filed

| Topic | Result | Evidence and reason |
| --- | --- | --- |
| Driver-enable timing and electrical timing against the 304 microsecond first-reply gap | Already recorded as open | `docs/esp32_probe.md:323-324` gives the gap, and the DE setup and hold row reads "20 / 20 microseconds; bench policy pending electrical measurement"; `:333` "host policy, not measured or vendor-guaranteed upper bounds"; `docs/backlog.md:1058-1061` keeps the independent TX/RX/DE measurement open and cache-off capture unsupported |
| Transaction time per serial setting | Not filed | `docs/reference/09_timing_and_gap_audit.md:95-97` the manuals give no maximum response-processing delay and no minimum request period; `:100-112` gives calculated wire times. The measurement belongs to the open electrical timing item above |
| Drive reaction to a silent host | Already addressed | `docs/ess_velocity.md:196-202` no documented timeout, watchdog or heartbeat, and a measured run through 60 s of silence; `docs/reference/09_timing_and_gap_audit.md:195`; `README.md:204` "No communication-loss stop or industrial certification is claimed" |
| 8N1 against the serial line guide | Already addressed | `docs/reference/09_timing_and_gap_audit.md:52-57` the guide's 11-bit character, the vendor's 8N1 default and "do not silently substitute 8N2 for 8N1" |
| Broadcast policy | Already addressed | `docs/runner.md:185-195` address 0 is a broadcast, transmit-only, "no drive confirms a broadcast"; `include/MotorControlRS/profiles/ess_rs/Codec.h:26` "Supported unicast range 1..247; broadcast/vendor extensions deferred"; `docs/reports/2026-11-12_broadcast_and_sync_review.md:21-26` broadcast is not documented for the drive |
| Use of the protocol name in a claim | Nothing to correct | A search of `README.md`, `library.json`, the top-level documents under `docs/` and `docs/reference/` found no compliance, conformance or certification claim; `README.md:204` disclaims certification |
| How the library is consumed; revision pins | Nothing to correct | `README.md:100-138` CMake install and `find_package(MotorControlRS 1.1.0 EXACT CONFIG REQUIRED)`; `library.json`; tags `v1.0.0` and `v1.1.0` exist |

## Checks

`python scripts/check_repository.py` and `git diff --check` were run on this
record and its index row; both passed. Builds, tests, bench runs and remote CI
were not run and do not apply. This record uses no Markdown links, and each
table has a fixed number of cells per row.
