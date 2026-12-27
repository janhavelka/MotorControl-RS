# ESS communication commissioning

Explicit communication preparations are in
[`Communication.h`](../include/MotorControlRS/profiles/ess_rs/Communication.h).
They share the checked FC06/FC03 codecs, `ActionEvent`, `ReadTarget` and
`ActiveSerialTuple`. Transport and tuple selection remain application-owned.

## Source rules

The original function manual physical pages 6 and 69 and hardware manual
physical page 11 establish these settings. Page 26 describes the separate
stopped-state save-all command, implemented separately by the
[persistence API](ess_persistence.md).

| Field | Register and source values | Pending effect / qualification |
| --- | --- | --- |
| Custom address | `0x0013`, source 0–255, usable unicast 1–247 | Hardware p. 11 requires setting and saving the custom node. On `0x4EEA`/`0x0029` (D1/D2) the drive echoed and kept answering at the old address. The saved node took effect at the next power-on with SW2–SW5 OFF. Patterns 1–14 select a DIP address. All ON requests factory reset. Unsaved activation remains unknown. |
| Baud | `0x0014`: 0=115200, 1=38400, 2=19200, 3=9600 | Power-on again is explicitly required. Measured on `0x4EEA`/`0x0029`: a save is also needed. An unsaved 38400 was lost at the power cycle (wired bench 17 C1, 5 December 2026); saved values took effect at the next power cycle. |
| Format | `0x0015`: 0=8N1, 1=8N2, 2=8E1, 3=8O1 | Power-on again is explicitly required. Measured on `0x4EEA`/`0x0029` (C2, 9-10 December 2026): saved 8E1, 8O1, 8N2 and 8N1 took effect at the next power cycle and not before. Whether a save is required is unresolved: the unsaved case was not tried. |

Hardware p. 11 assigns SW1 to 120 Ω termination and SW2–SW5 to address
weights 1, 2, 4 and 8. All address switches ON request factory restore.
The [owner's photos](reports/2026-12-09_owner_session_3.md#dip-switches)
show SW1 OFF and SW2, SW3 or SW4 ON on drives 1, 2 and 4 respectively.
The function manual's p. 68 labels raw `0x0003` bits 0–6 as SW1–SW7.
That map predicts 2, 4 and 8 for these switches, while the drives returned
1, 2 and 4. D1 read 0 with all address switches OFF. Keep the bit mapping
unresolved and use checked `0x0002` and actual responding traffic for
the active node. Unused external inputs may remain unwired. A
communication write changes only its requested word.

The [route and activation matrix](reports/2026-12-27_ess_09.md#route-and-activation)
separates the before and echo routes, RAM, saved values, observed
restarts and rollback. D1 proved address activation on image T.
Its subsequent wiring snapshot failed. The later declaration fix
has native coverage and still needs an address-change trial on hardware.
Keep the original binding and checked responses across host changes.
The new address needs a fresh wiring check before use.

**DIP fact (wired bench 17).** `addressDipOffQualified` states that the
operator will set SW2–SW5 OFF before the activation restart. `0x0013` is
written while the switches still set the old address: with every switch OFF
and custom node 0 the drive would have no usable address. The order is
`0x0013` = new address, save, switches OFF, power cycle, confirm at the new
address. The route back restores the exact `0x0013` word recorded from the
drive's S1 snapshot (word 0 included) while a fresh identity read shows the DIP
address again and the operator states the switch observation, through
`persistence node record` and `persistence node restore WORD SOURCE
dip-observed` ([persistence](ess_persistence.md)), then a save. Inside an open
communication session the save writes to the confirmed responding endpoint, so
the persistence facts must be stated for that endpoint. Harness policy for this bus refuses 0, 3, 6, 16, 131, 134, 144
(the function codes this application sends and their exception codes: a
drive that loses a frame's first byte reads the function byte as an address)
and the addresses in use; the core keeps 1–247.

## Core sequence and evidence

`prepareCommunication` takes one typed `CommunicationRequest`, exact target,
operation ID, before-configuration provenance, observed host tuple, age budget
and candidate-specific stationary/effects/route-back qualifications. It rejects
bad values, stale/mismatched provenance, an already-pending baud/format baseline
or missing prerequisites before yielding
traffic. `nextCommunication` yields one bounded write. Applications must admit
each token only once; repeated preparation queries are not retry authorization.

`advanceCommunication` validates event correlation/envelopes before mutation,
then retains transmission, source confirmation, raw reply and failure evidence.
The write never schedules a follow-up. An address echo at the original endpoint
does not resolve acknowledgement/activation rules; a new-address reply is not
silently accepted as an old-address response. Missing/lost replies retain both
candidate contexts and unknown execution. No write is replayed.

After the write settles, `prepareCommunicationConfirmation` explicitly selects
either the exact before candidate or requested candidate for one FC03 read of
the changed register. The application first establishes the selected host tuple
and settles recovery. There are at most two confirmation attempts in a context;
the caller explicitly arms each, with its own bounded deadline. Both evidence
slots and the original write evidence remain available after failure. Exhaustion
leaves the uncertain session for operator-directed recovery; it never scans or
restarts a write sequence automatically.

The context separates previous/requested/readback register words, original and
candidate endpoints/tuples, and the interface observed responding to a checked
confirmation. A matching stored word can exist while the old tuple responds.
A mismatch can still establish which candidate responded, while preserving the
mismatch outcome. After a checked FC06 rejection, readback equal to the known
previous word is expected and does not create new uncertainty. A different word,
or a changed earlier readback, remains a contradiction. Accepted TX and the
original rejection evidence stay retained in both cases.
Neither observation proves identity, persistence or physical
activation. Save/restart requirements and `activationUnknown` remain explicit.

## Application ownership and restoration

The standalone application retains one commissioning context in its existing
PSRAM allocation. `BusOwner::beginCommissioning` acquires a generation-token
lease only when settled, excludes normal/urgent producers, invalidates old
producer sequences and preserves retained results. Only `admitCommissioning`
with that token can admit session work. There is no second bus queue or UART.
Active profile continuations and monitoring also prevent entry.

Host configuration and explicit recovery keep this lease. Ordinary `host`
changes, axis changes and normal producers cannot bypass it. Session host
commands reuse the [host serial](host_serial.md) adapter and timing implementation.
Failed configuration keeps the host blocked and both candidates inspectable;
successful UART repair alone does not establish a responding target. Recovery
does not clear write evidence or replay it.
Selecting an already-active, settled host tuple preserves its current candidate
confirmation. An actual host change, failed selection or recovery invalidates
finish eligibility and requires a new explicit confirmation.

After possible transmission, old transport-confidence caches are invalidated.
Session finish requires a settled known host and a checked candidate response
under the current serial generation. An attempt that sent no write may instead
finish on its unchanged original tuple. A selected responding endpoint starts
a new binding generation and invalidates dependent axis assumptions. Historical
session evidence remains inspectable after finish until an explicit new begin.
Console pressure cannot consume this context or release the lease.

## Console and finite host procedure

Execution commands use the public preparation through the same application
callback. Plan reports source rules and fixture availability; it does not
certify execution readiness. Begin needs the operator's stated facts for the
exact request (wired bench 17):

```text
communication qualification install baud 38400 stationary effects route-back
communication qualification install address 20 stationary effects route-back dip-off
communication qualification inspect
communication qualification revoke
communication inspect
communication plan baud 38400
communication begin baud 38400
communication host before
communication confirm before
communication finish
```

`stationary`, `effects` and `route-back` are required; `dip-off` is required
for an address and refused for baud or format. The statement binds the selected
target, its binding, configuration and host serial generations (recovery and
`useaddr` advance the binding) and expires after 60 s. A parsed `begin` takes
it before any check, refused or not; a begin without a valid statement of the same request is
refused `unavailable` before TX. The begin's write is handed to the runner only
before the statement expires; still queued at the expiry, it ends unsent
(`not_transmitted`) and is not resent. Statements are refused while a commissioning
lease or a discovery scan is held. The programmatic API is
`installCommunicationFacts`, `inspectCommunicationFacts` and
`revokeCommunicationFacts` ([ProbeApp.h](../examples/probe_cli/ProbeApp.h)).
`route_ready` reports the open session's route or a valid statement.

`address` accepts an integer; `baud` accepts a documented nominal rate; `format`
accepts 8N1/8N2/8E1/8O1. Plan/begin optionally take the currently bound address.
`host` and `confirm` each require `before` or `requested`; they never choose or
scan a candidate automatically. Inspect returns retained state and the current
host snapshot. A successful command admission with `pending:true` is not a
completed write/read. Inspect until the finite attempt settles before another
step. Use ordinary explicit `recover` only for a transport recovery requirement;
it cannot release commissioning ownership.

The Python `communication` mode sends one explicit command. The finite
`communication-check` procedure prints/retains a plan first, executes only when explicitly
selected, bounds its inspection polls, and never automatically saves, restarts,
replays writes or guesses recovery. Candidate confirmation and finish are
explicit options. A failed/lost command stops the procedure; any acquired lease and
retained session evidence remain for inspection.

Without a statement the bench application refuses begin before TX (measured
on image T, 19 November: `unavailable`, runner frame count unchanged). Native
tests state the facts through the same API as the console.

**Baud changes on the bench** (ESS23-RS20, `0x4EEA`/`0x0029`, owner present):

- 5 December 2026 ([owner session 2](reports/2026-12-05_owner_session_2.md)):
  drive 2 alone at a saved 38400 failed its confirmation. Its replies start
  about 1.3 ms after TX end, inside the 1750 µs t3.5, so the host refused them
  as `EARLY_REPLY`. Drive 2 was routed back with the fixture-only
  `unconfirmed` route.
- 7 December 2026 ([bus faults](reports/2026-12-07_bus_faults.md), image R
  with the D17 first-reply gap, `e57ea1e`): drives 1, 2 and 4 changed to
  38400 8N1 at the same power cycle through this session (begin sent once,
  confirm before, save inside the session, confirm before, finish). After the
  power cycle all three answered at 38400; probes, tables and 1 s velocity
  runs passed with no RX error, and the same route brought them back to
  115200. Ten-minute soaks with all three drives at 115200, 38400, 19200
  and 9600 8N1 then passed with no failed frame or RX error.

**Keep one serial tuple per physical bus.** On 5 December the host saw
stray bytes and RX errors with drive 2 at 38400 and drives 1 and 4 at
115200. [Mismatched probes](reports/2026-12-07_bus_faults.md) reproduced
the early byte. No capture identified a sender or explained the ten-minute
stream without host TX. The successful rate changes used a shared restart.

On 9-10 December ([owner session 3](reports/2026-12-09_owner_session_3.md),
[owner session 4](reports/2026-12-10_owner_session_4.md)) drives 1, 2 and 4
went through 115200 8E1, 8O1, 8N2 and back to 8N1 by the same route, and
drive 2 went to custom address 20 and back (D1, D2). Not run: runs longer
than ten minutes at any rate, and formats at other bauds.
The [persistence API](ess_persistence.md) can save a
pending custom address through this same token-based commissioning lease.
Candidate confirmation precedes its bounded snapshot; save and post-save reads
never release the parent lease. Communication finish needs fresh confirmation
after save or recovery. Both confirmation routes refuse until
[the SAVE quiet interval](ess_persistence.md#save-quiet-time) expires.
An early refusal leaves the confirmation count unchanged. A scheduled
VERIFY also holds the parent until its capture settles. The JOG witness
requires a separate standalone SAVE at an unchanged responding endpoint.
Use `writeEvidence.deliveredUs + SAVE_QUIET_US` (2 s) after a SAVE
that may have executed. This deadline permits traffic only. Safe
power-removal timing is unknown. Explicit host recovery preserves
SAVE uncertainty and the original quiet deadline. With one confirmation
left, use it only at a known candidate after the hold. If neither
explicit confirmation proves a serving endpoint, retain the lease and
evidence for operator reconciliation.
Native tests cover both original/requested responding
addresses and host setup failure/restoration. Physical saved-address
activation passed in D1 with the owner's power cycle (10 December 2026).
[Discovery](ess_discovery.md) remains non-changing and never uses these writes.
