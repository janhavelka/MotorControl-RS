# 07 — Native segment records and serial execution

Execute this stage under [the execution contract](../../../prompts/lichuan_lc57bk_rs485/execution_contract.md), after
04-06. Status: SOFTWARE COMPLETE. Hardware NOT RUN.
See the [stage 07 handoff](../../../prompts/lichuan_lc57bk_rs485/progress.md#stage-07-handoff).

## Work

1. Extend 05's segment record with typed indexes 0..7 and seven-word candidates at
   0x2600+8*n: mode, target low/high, speed, acceleration/deceleration time and
   delay. Keep the unused stride word out of every bulk window.
2. Preserve original PA-label differences while using reviewed wire addresses.
   Reconcile which FC03/FC06/FC10 forms are justified for each segment; the
   examples are fixtures, while section 6.3 and the repeated RW table can justify
   additional bounded indexed windows. Record that derivation and tests instead
   of requiring a literal example for each segment. Exclude holes, partial pairs
   and unreviewed side effects; unresolved forms remain explicit before TX.
3. Validate bit7 relative/absolute, bits8..10 jump destination and bit15 automatic
   transition. Keep reserved bits and incomplete signed target semantics guarded.
   Configuration/staging is separate from start and from EEPROM save.
4. Implement serial starts 0x10..0x17 with explicit rearm and axis ownership.
   Provide finite single-segment execution first. Automatic paths/cycles require
   explicit graph validation, a bounded application policy, stop semantics and
   dedicated qualification; never silently create a loop.
5. Expose external DI-trigger/selector configuration as native settings. A serial
   write must not pretend to synthesize a physical input edge or qualify its wiring.

## Deliver

LC `Segments.h/.cpp` and one shared `Settings.h/.cpp`/`SettingsContext` for
prior-read, candidate validation, updates, readback and partial evidence.
Stages 08..10 reuse that context. Use ESS `Segments` and `DriverSettings` as
structural examples; `test/lc57_segments_test.cpp` and
`test/lc57_settings_test.cpp` cover the real owner-backed app/CLI routes.

Reuse the S05 clear/start sequence, not a second implementation. Add segment
speed `0x3m`/`0x5m`, m=0..7, only as a finite host run with an explicit expiry
stop. The only documented stop for this mode is `0x40`; its mode-specific
effect remains unqualified. An API requesting observed stopped completion
rejects absent qualification. If a bounded implementation cannot satisfy the
requested contract, retain the operation as unimplemented, not a placeholder.
Do not infer its ramp source from the segment table or substitute jog's `0x00`.
Settings require established quiescence including external trigger handling;
stationary feedback alone does not inhibit a trigger during a partial update.

## Verification and acceptance

Test all indexes and out-of-range values, address/stride boundaries, gap
rejection, pair order, reserved bits, candidate atomicity, delay versus motion
completion, clear/start ordering, interrupted staging and stop during segment
ownership. Test cycle detection/policy if an actual path API is implemented;
otherwise leave that capability explicitly unimplemented.

Run focused segment/codec/owner tests, quick verification and exact-commit CI.
Maintain complete coverage dispositions without inferring external-I/O or
cycle HIL from software tests. Commit/push and record the handoff.
