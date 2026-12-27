# ESS save and factory restore

`MotorControlRS::ESS_RS` exposes `prepareSave`, `prepareFactoryRestore`,
`nextPersistence`, `advancePersistence` and `verifyPersistence` in
[`Persistence.h`](../include/MotorControlRS/profiles/ess_rs/Persistence.h).
These functions use caller-owned bounded state and supplied time/events. They
perform no I/O, allocation, delay, recovery, restart or retry. The application
executes the yielded request through its existing owner and checked ESS parser.

The original function manual, physical PDF page26 (printed24), documents
`AuxiliaryCommand::SAVE_PARAMETERS` and `RESTORE_FACTORY` at
`Registers::AUXILIARY_COMMAND`. Both affect all parameters and are ignored
unless the motor is stopped. It specifies no completion flag, worst-case save
duration, safe power-removal delay or durability guarantee. An acknowledgement
therefore means command acknowledgement, never verified persistence.

## Preparation and retained evidence

`PersistencePrerequisites` retains the exact before identity, standard
configuration, motion-state block, responding host tuple and configuration
generation. Raw frames, CRC, expected windows, target/generation and observation
intervals are rechecked. Evidence must be fresh, alarm-free and stopped, with
explicit qualification of stationary state and the selected operation's effects.
The immutable write deadline is capped by the oldest prerequisite's expiry.
Wrong target, stale/malformed evidence or missing qualifications yield no write
and leave output unchanged. Unknown model/firmware and setting codes remain raw.

The standard configuration contains fifteen words; it is a **partial backup**.
`PersistenceContext::configurationSnapshotComplete` remains false. Factory
restore additionally requires an externally retained complete configuration
backup with a source token and a qualified recommissioning route. The standalone
application admits a begin only after the operator's stated facts (below); no
console flag manufactures them.

One operation token admits one FC06 write. Repeated `nextPersistence` inspection
returns the same work; the cooperative application prevents duplicate admission.
`advancePersistence` retains accepted TX count, checked raw response, closure
bounds, source qualification, outcome and possible execution. Lost, malformed,
late or source-unconfirmed acknowledgements remain uncertain. Explicit host
recovery and subsequent readback never change that historical write outcome.

Each retained field records its ledger-derived `RW` or `RW/S` notation,
before/readback values and evidence of survival after restart. No access notation
alone proves durability. `verifyPersistence` accepts at most two explicit valid
verification submissions. Live identity/configuration/stopped-state reads
establish live readback only. For SAVE, matching fields after an independently
established actual motor restart can become `VERIFIED_FIELDS`. This proves field
survival, not that SAVE caused it. Unread/changed fields and all-parameter
durability remain unverified. MCU reset, host tuple restoration and elapsed time
cannot provide motor-restart evidence. Factory defaults are never guessed.

## Application and console ownership

```text
persistence inspect
persistence plan save|factory-restore
persistence snapshot
persistence qualification install save stationary effects route-back backup TOKEN
persistence qualification inspect|revoke
persistence begin save|factory-restore
persistence node record
persistence node restore WORD SOURCE dip-observed
persistence node inspect
persistence verify
persistence host before
persistence finish
```

**Stated facts (wired bench 17).** `stationary`, `effects`, `route-back` and
`backup TOKEN` are required; TOKEN is the first 32 bits (8 hex digits) of the
SHA-256 of the harness field table that backs the drive's stored image
(`bench_persistence.py`). The statement is bound and age-limited like the
communication facts, to the persistence endpoint: the confirmed responding
endpoint inside an open communication session, else the selected axis. The
begin needs the statement, the snapshot and the prepared write to name the same
endpoint, so a save at a changed endpoint (D1, C2) needs facts stated after the
confirmation. A parsed `persistence begin` takes the statement before any check
(busy, an open invocation, an exhausted budget included); `plan` and `inspect`
leave it. The save write is handed to the runner only before the statement
expires; still queued at the expiry, it ends unsent and is not resent. Statements are allowed inside the commissioning lease. Factory
restore is refused `recommissioning_unavailable` both at the statement and at
`persistence begin factory-restore` (reply `reason`): the restricted
recommissioning sequence (below) is specified but not implemented, so no
factory command reaches the wire. API: `installPersistenceFacts`,
`inspectPersistenceFacts`, `revokePersistenceFacts`.

**No restart fact.** The application admits no motor restart evidence, so
`verify` never reports `VERIFIED_FIELDS`. The restart marker of prompt 17 must
use prompt 14's JOG setter inside the lease, which needs the typed reads its
admission checks to run inside the lease; until then `persistence marker ...`
is refused `marker_setter_unavailable` and `persistence restart ...`
`restart_witness_unavailable`, before any traffic. The owner-return session
proves a restart host-side (`witness_plan`): after `persistence finish`, the
ordinary JOG setter writes a speed distinct from the drive's stored JOG word,
unsaved; after the owner's power cycle `velocity read` returns the stored word.
That evidence is labelled host-only.

**Custom node route back (D7).** `node record` (local) retains the target, the
`0x0013` word and the source configuration read ID of the current checked
session snapshot, normally S1 after an owner power cycle with no write since.
`node restore WORD SOURCE dip-observed` writes exactly that word back (FC06,
then an FC03 readback) inside a later snapshot lease of the same drive. WORD
and SOURCE must equal the record; `dip-observed` states the operator's
observation of SW2-SW5; the session snapshot's identity read must be at most
60 s old and show `0x0002` equal to the drive's address while `0x0013` holds
another word; the write is handed to the runner only before that read is 60 s
old. Everything else is refused before bus admission. One attempt per
snapshot; the write does not change the responding address, and the save then
needs a fresh snapshot. API: `persistenceNode`.

**Recommissioning after a factory restore (specified, not implemented).**
Factory restore sent, then under the same lease only target identity,
configuration and state reads, the field table's restoration writes, one save
(the second invocation of the boot), verification captures and finish; motion,
enable/release, communication changes, other addresses and discovery refused
before TX; after the save no other write. A lost
factory or save reply stays UNKNOWN and restoration proceeds from reads. After a
controller reset the session is gone: the harness run log is the witness and
refuses a second factory command in that run (`factory_guard`).

Inspect/plan are passive. Snapshot acquires the existing exclusive commissioning
lease and executes identity, five configuration windows and one state window
(`0x0006/7`): seven FC03 requests within one three-second deadline. Every
capture uses the same token; ordinary/urgent producers, monitoring and ordinary
host changes are excluded. The original host tuple is retained even if capture fails. Explicit
`host before` can repair failed UART setup without abandoning the lease.

**Quiet time after a save.** The echo is sent before the drive's internal
write ends. On the bench drives (ESS23-RS20, `0x4EEA`/`0x0029`) the drive
ignored requests for 1.03-1.13 s after the echo, for unchanged and one-word
changed images; requests sent then were dropped or, once, answered 74 ms late
([report](reports/2026-12-05_post_save_silence.md)). `SAVE_QUIET_US` (2 s)
keeps a margin over that, and `persistenceQuietUntilUs` gives the earliest
time for the next request to the drive. The application starts a capture's
first read no earlier than that; `verify` stays pending meanwhile. This is a
scheduled start, not a retry, and not a completion signal. Factory restore is
unmeasured and uses the same value. The delay is a property of this drive and
firmware, declared by the ESS profile.

The commissioning lease excludes outside producers. In a nested SAVE
the parent session shares the lease. Its confirmation reads can still
transmit during the [quiet period](reports/2026-12-27_ess_prompt_review.md#nested-save-quiet-period).
Keep nested live SAVE excluded until [stage 18](prompts/ess_driver/18_persistence_evidence.md)
closes this gap and stage 09 checks the candidate. A lost reply or host
recovery does not shorten the hold. Other applications enforce their
own quiet period. See the
[FieldCore handoff](fieldcore_handoff.md#pending-consumer-change-quiet-time-after-a-save).

There are two nonvolatile invocation attempts per firmware boot, one retained
persistence result, and at most two verification captures per invocation,
including failed attempts. Each capture is bounded to seven reads. The next
explicit begin may replace a finished retained result; inspect never consumes
it. Command IDs correlate console replies separately from operation IDs.
Diagnostics report invocation/verification counts, snapshot failure, lease role,
before/after raw frames and timestamps. A fresh snapshot remains visible beside
the historical operation. No persistence action runs in startup, probing,
statistics reset, transport recovery, polling or stress traffic.

Possible TX invalidates configuration, units, polarity, origins, readiness,
pair-decoding and prepared motion assumptions, including a confirmed new address
that still belongs to the original physical axis. Historical raw results survive.
Standalone SAVE finish requires current post-action readback and a settled
original responding tuple. Changed communication requires explicit
recommissioning; factory restore retains manual-intervention status and its
lease. Repeated cached inspection cannot establish verification or freshness.

For a pending custom address, first explicitly confirm a responding candidate
in the existing [`CommunicationContext`](ess_communication.md), then snapshot
and save through the **same commissioning token**. Persistence finish retains
the parent lease. Communication finish requires its own new candidate
confirmation after save or recovery; restoring the UART alone cannot release
it. Custom address activation requires the documented saved setting and DIP
address switches OFF. Baud/format require motor power-on again. A baud change
also needs a save: an unsaved 38400 was lost at the restart (wired bench 17
C1, 5 December 2026). The format save requirement is untested. No motor
restart or route is manufactured here.

The Python `persistence` command validates strict correlated records.
`persistence-check save|factory-restore` defaults to planning; explicit
`--execute`, `--verify`, `--finish` request bounded steps. Any failed/unknown
step leaves retained evidence and ownership for explicit inspection/recovery;
there is no automatic replay or cleanup persistence write.

Implementation tests and bench dispositions are in the
[persistence report](archive/reports/ess_release_21_2026-10-04.md) and
[wired bench 17](reports/2026-11-19_wired_bench_17_communication_and_persistence.md).

**Bench record** (ESS23-RS20, `0x4EEA`/`0x0029`, owner present for the power
cycles; each restart witnessed host-side by an unsaved JOG speed marker or by a
stored baud taking effect):

- 4 December 2026 ([owner session](reports/2026-12-04_owner_session.md)):
  drive 4's saved lock delay `0x0107` 300 survived the power cycle and its
  saved return to 200 too; drive 1's unsaved `0x0107` and `0x0108` changes
  reverted.
- 5 December 2026 ([owner session 2](reports/2026-12-05_owner_session_2.md)):
  saves A-D, including two-word stored changes (word order and over-limit on
  drive 1; input filter and X3 on drive 4), read back after the following
  power cycles and were routed back to S1; save E (drive 2 baud 38400) took
  effect at the next power cycle. Unsaved baud and X3 writes reverted.
- 5 December 2026 ([post-save silence](reports/2026-12-05_post_save_silence.md)):
  the quiet time above; six saves with an immediate `verify` passed on image O.
- 7 December 2026 ([bus faults](reports/2026-12-07_bus_faults.md)): eighteen
  baud saves on drives 1, 2 and 4 took effect at the next power cycle.

Factory restore remains NOT RUN (F1, F2) and factory defaults are not
measured. `verify` still cannot report `VERIFIED_FIELDS` (no restart fact,
above): these restart results are host-only, from the witness and fresh tables.
