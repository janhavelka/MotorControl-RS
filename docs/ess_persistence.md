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

The [host checks](../scripts/bench_persistence.py) require each of
the 191 baseline fields exactly once for one drive. `save_gate` rejects
unknown values and differences outside the named changes. A truncated
pair leaves the field unknown. `factory_gate` checks route coverage.
It cannot establish stored values, endpoint identity or recommissioning.
The table hash includes the route text. Retain the original table with
its token and compute a fresh token for a new backup. An S0 token alone
cannot establish a saved baseline.

### Standalone SAVE witness

See the [command and evidence format](cli_contract.md#persistence-witness) and
[checked host steps](../scripts/bench_persistence.py).

The [stage 18 result](reports/2026-12-27_ess_18.md) is a software test.
The steps below describe the owner API on a compatible build. Live
power cycles remain G3 and deferred. The retained release images and
the [4 December host procedure](reports/2026-12-04_owner_session.md)
cannot supply these in-memory facts.

Use one responding ESS23-RS20 endpoint (`0x4EEA/0x0029`) on an unchanged
host tuple. Establish that only that drive responds there and that no
outside writer can change its settings. The owner checks the binding,
active node, model, firmware, DIP readback, compatible stored node and
stored serial settings. A pending address, another serial generation,
a parent communication session or an ambiguous endpoint excludes the
witness. Ordinary nested SAVE and its confirmation rules remain separate.

1. Acquire the standalone lease with `persistence snapshot`. Copy the
   controller `boot_id`, address and snapshot operation ID. Obtain a
   fresh independent statement of the known **stored** JOG speed and
   both ramps for that endpoint. The observation must cover the current
   snapshot and complete at or after its state read. Retain the source
   outside the controller. An old log, S0 or RAM alone cannot supply it.
2. Submit `baseline` under that snapshot. The owner compares one checked
   FC03 at `0x001D/3` with all three stored words. Keep the read ID and
   time. Supported originals are positive speed words 1–3000 and ramp
   words 0–2000. Resolve the full backup, differences and rollback
   separately. Install the existing SAVE qualifications and explicitly
   begin SAVE under the same token within 60 seconds of the first
   identity request and before any earlier evidence expiry. A failed
   baseline blocks this SAVE. Finish the read-only session before
   starting again.
3. Observe the [quiet interval](#save-quiet-time). An optional
   `verify` at this point can establish live agreement only. Leave at
   least one VERIFY attempt and enough operation IDs for the inverse
   and verification. Supply one distinct marker speed from 1 to 60
   with `marker`. The owner carries forward the pinned ramps. It sends
   no JOG trigger and cannot save the marker.
4. Choose **one** outcome after a confirmed marker. With independent
   evidence that the drive completed a power cycle, submit `restart`.
   The owner expires prior readiness and reads the three JOG words.
   They must match the pinned original. A spontaneous reversion proves
   nothing. With independent evidence of **no restart**, submit
   `restore`. The current words must still match the marker. The owner
   uses the original snapshot for the exact inverse, including an
   original speed above the marker ceiling. No other speed is permitted.
   Never substitute the inverse for a power observation.
5. Submit a fresh `verify` after the selected route. Inspect the result
   and explicitly `finish` only with a settled endpoint and current
   verification. A prior verification cannot release a sent marker.
   Missing or contradictory evidence, lost acknowledgement or failed
   readback requires reconciliation with the retained record. Nothing
   automatically retries a write. Recovery that changes the binding or
   a controller restart invalidates this procedure.

If VERIFY fails partway through, keep any checked contradiction of
the pinned identity or custom node, baud and format. The owner marks
the witness `endpoint_changed`, holds the lease and refuses further
verification and finish. Reconcile the endpoint independently. A field
difference such as direction alone leaves the remaining VERIFY attempt
available after a failed capture. Each attempt starts from identity.
A failed second capture preserves the first comparison and its masks
for inspection. Check the latest attempt, witness phase and ownership
before interpreting retained fields. An endpoint change blocks finish.

Each marker or explicit inverse has its own identity, five configuration
windows, stationary state and JOG read with a three-second deadline.
The configuration must still match. Require default input polarity,
known functions 0–3, inactive inputs, stopped motion, no alarm or active
soft limits, and zero speed. A speed input on 8–10 has no surviving
inhibit qualification here. The common parameter writer executes one
FC10 and one checked FC03 at `0x001D/3` within its existing one-second
deadline for both requests. These extra reads do not enlarge either seven-read VERIFY.
A power observation by itself schedules only the separate JOG read on
the restart route.

**Evidence lifetime.** The stored-value source and power observation
each require a nonzero independent ID and completion time on the same
continuous controller microsecond clock. Both expire for admission
after 60 seconds. The power observation must follow the marker readback.
Use a new power source per invocation. The controller generates a 64-bit
boot ID to distinguish repeated operation IDs across starts. A zero ID
disables this optional route. It is a correlation check. The caller
must independently establish the stored values and the actual drive
power history. No clock gap, controller reset, UART recovery, write
echo, timeout or operator token establishes a drive power cycle.

**Fields.** Bits 0–14 in `matching_fields` follow the before and after
arrays. In order they cover direction, subdivision, custom node, baud,
format, over-limit stop, soft-limit enable, word order, input polarity,
X0, X1, X2, X3, algorithm and encoder resolution. Only a fresh,
correlated SAVE comparison after `restart` can set those same matching
bits in `verified_fields`. For example, a changed direction alone gives
`0x7FFE` for both masks. Without restart, the second mask stays zero.
The result preserves UNKNOWN execution and uncertainty. Neither JOG
nor the other settings outside those fifteen words gain a field bit.

### Other commissioning routes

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

### SAVE quiet time

The echo is sent before the drive's internal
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

The commissioning lease excludes outside producers. After possible
execution the first eligible time is
`writeEvidence.deliveredUs + SAVE_QUIET_US`. Both parent confirmations
and the marker refuse early requests. An early parent refusal retains
the remaining confirmation and the lease. A lost reply or host recovery
does not shorten the hold. A pending VERIFY keeps the parent busy.
The [stage 09 verification](reports/2026-12-27_ess_09.md#verification)
separates the parent FC03 boundary from ordinary VERIFY scheduling.
Other applications enforce their own quiet period. See the
[FieldCore handoff](fieldcore_handoff.md#pending-consumer-change-quiet-time-after-a-save).

There are two nonvolatile invocation attempts per firmware boot, one retained
persistence result, and at most two verification captures per invocation,
including failed attempts. Each capture is bounded to seven reads. The next
explicit begin may replace a finished retained result; inspect never consumes
it. Command IDs correlate console replies separately from operation IDs.
Diagnostics report invocation/verification counts, snapshot failure, lease role,
before/after raw frames and timestamps. A fresh snapshot can coexist with an ordinary
historical SAVE. Copy a finished JOG witness and its SAVE before the
next snapshot replaces them together. No persistence action runs in startup, probing,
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
measured. All these restart results remain host-only. Their original
verified mask stays zero. The timed-out 4 December marker restore was
refused. The stored word reappeared after the later power cycle.

The [durability matrix](reports/2026-12-27_ess_09.md#durability-and-factory-cases)
records which RAM and saved words were compared after restart and the
rollback for each trial. An S0 capture provides a live field table and
names missing routes. A complete factory backup needs all restored
fields, a known post-restore endpoint, and a tested restricted
recommissioning sequence through a subsequent observed drive restart.
Until these are proven, keep both F1 and F2 refused before TX. Soft-limit
enable `0x0018`, absolute PT with `0x0050` after restart, and held-input
power-up behavior remain open.
