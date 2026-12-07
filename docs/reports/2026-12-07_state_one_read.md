# One-request state read, 7 December 2026

Scope: `prepareState` reads the drive state in one FC03 request instead of
three, with a short bench check. Drives 1, 2 and 4 on COM13 (ESS23-RS20,
`0x4EEA`/`0x0029`), all at 115200 8N1. The owner was present (D16); this
check made no save, communication change, rewiring or DIP change.
Work files: `build/bench/2026-12-07_state_one_read/` (not committed).

## Change

| Before | After |
| --- | --- |
| Three FC03 requests: `0x0006/2`, `0x0008/2`, `0x000A/3` (9, 9, 11-byte replies) | One FC03 request `0x0006/7` (19-byte reply) |
| Each block published when its own step succeeded, also when a later step failed | Only a complete successful read publishes blocks; a failed read publishes none |
| Three provenances per read | One provenance shared by the MOTION, IO and FEEDBACK blocks |

The seven registers are one contiguous documented window with no ledger gap
and no read-to-clear word. `StateBlock`, `STATE_BLOCK_COUNT` and
`getStateBlock` keep their API, so callers (FieldCore, the examples) build
unchanged. The manual does not say whether the drive samples the seven
registers together, so one reply is not claimed as an atomic drive snapshot.
Persistence still checks alarm and motion from the first two words of the
retained reply. The console cache keeps every previous block when a read
fails. A monitor poll is one transaction. The bench tools check the new
window, and their state samples share one timing window.

## Bench check

Arduino image S (`11b8ef3`): image R (`e57ea1e`) plus this change, SHA-256
`A63E3E0B…081C`. Before flashing, the read-only check on image R passed with
the previous tools; after flashing, the same check passed on image S with
the updated tools.

| Check | Result |
| --- | --- |
| `read state` 5 times on each of drives 1, 2, 4 | 15/15: one step `0x0006/7`, 19-byte reply, three blocks |
| Raw traffic during the reads and `monitor 100 10` | 25 transactions, all `0x0006/7` (15 reads, 10 polls); first reply 437-558 µs after TX end; no frame error |
| Monitor | 10 admitted, 0 rejected |
| Duration of a whole `read state` | 9.75-9.96 ms without raw debug (18 reads); 10.55-11.12 ms with raw debug (15 reads) |
| Finite +30 rpm 1 s velocity run on drives 1, 2, 4 | Stopped; velocity words restored and read back; position words high word first |
| Full tables of drives 1, 2, 4 | Equal to S1 |
| Final baseline compare | 573/573 fields equal |

On image N (4 December) a three-request `read state` took 26.6-34.7 ms
([ESS core gaps](2026-12-04_ess_core_gaps.md)). The window between a pre-trigger
`read state` and a `position interrupt` frame shrinks accordingly
([N05](../ess_position.md)).

## Limits

The check covers image S, 115200 8N1 and three stationary or slow drives. It
does not show whether the drive samples the seven registers together, and it
does not replace the soak or electrical qualification gates.
