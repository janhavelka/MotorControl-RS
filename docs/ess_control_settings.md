# ESS algorithm, encoder, current and lock settings

These are drive configuration operations, independently of commanded velocity,
position, current or torque. ESS has no reviewed serial commanded-current or
torque-control mode. Reading or changing a current setting does not implement
either motion capability.

The original ESS function-manual physical pages 77-78 and the
[register ledger](reference/ess_rs_registers.json) own the documented values.
The [coverage inventory](reference/ess_rs_operations.json) links the eight
register records to their independent read/write and hardware dispositions.
Generated enums and descriptors remain unchanged by this feature.

| Ledger record | Native setting and documented bounds | Remaining interpretation |
| --- | --- | --- |
| `CONTROL_ALGORITHM` | `ControlAlgorithm::OPEN_LOOP` (1), `ALGORITHM_1` (2) | Bench firmware returns 3, retained unknown; no invented third algorithm |
| `ENCODER_RESOLUTION` | Four times encoder lines, raw table range 0-65535 | Zero is retained on read but rejected as a configured mathematical scale; counts do not identify an encoder part or prove accuracy |
| `MAXIMUM_CURRENT` | Maximum effective current, mA, 0-5600 | Conflicting defaults 5600/2200 have no reviewed model mapping |
| `CLOSED_LOOP_CURRENT_PERCENT` | Native percent, 0-150 | Prose names a register outside the ESS map; denominator is unresolved without independent qualification |
| `BASE_CURRENT_PERCENT` | Native percent, 0-75 | Same denominator uncertainty; no invented base-versus-maximum ordering rule |
| `OPEN_LOOP_CURRENT_PERCENT` | Native percent, 0-100 | Same denominator uncertainty |
| `LOCK_CURRENT_PERCENT` | Native percent, 0-100 | Same denominator uncertainty; no invented lock-versus-open-loop ordering rule |
| `LOCK_TIME` | Delay after motion stops, ms, 0-20000 | Stored readback does not prove the active lock transition or torque effect |

The user-confirmed ESS23-RS20 and raw model/version association are application
evidence, not a universal wire model-code mapping. The model's peak-current dial
specification does not establish the safe ceiling of the maximum-effective-
current register. No other motor's current rating, undocumented peak-to-effective
conversion or conflicting default is substituted. Percent values are native
register units; the erroneous foreign-register reference is never exposed as an
ESS alias or silently reinterpreted as the maximum-current register.

## Public operation and lifetime

[ControlSettings.h](../include/MotorControlRS/profiles/ess_rs/ControlSettings.h)
exports `prepareControlRead`, `prepareControlSettings`, `getControl` and
`ControlObservation` for typed preparation and complete observation publication.
It reuses `DriverRequest`, `DriverPrerequisites`, `DriverContext`, `nextDriver`
and `advanceDriver`, with `DriverGroup::CONTROL_SETTINGS`; there is no second
sequence, application queue, transport owner or clock. Contexts and buffers are
caller-owned and fixed-size. Preparation copies the candidate and qualifications;
retained evidence copies frame bytes rather than borrowing a caller buffer.

Two four-word reads cover the eight documented fields without exceeding the
existing fifteen-byte retained response storage. Each selected write uses one
checked FC06 exchange and a separate checked FC03 readback. Eight selected fields
fit sixteen transactions within the existing eighteen-step settings capacity.
No consuming status field, save, restore or implicit enable/release is included.

Select `DriverField::CONTROL_ALGORITHM`, `CONFIGURED_ENCODER`,
`MAX_EFFECTIVE_CURRENT`, `CLOSED_MAX_CURRENT`, `CLOSED_BASE_CURRENT`,
`OPEN_MAX_CURRENT`, `LOCK_CURRENT` or `LOCK_DELAY` explicitly. Request members are
`controlAlgorithm`, `encoderResolution`, `maximumEffectiveCurrentMa`,
`closedMaximumPercent`, `closedBasePercent`, `openMaximumPercent`, `lockPercent`
and `lockDelayMs`. `ControlObservation` preserves all eight raw words, known-field
bits and two provenance blocks, with `algorithmKnown` and `encoderScaleUsable`
reported separately. `percentBaseKnown` and `activeSettingsKnown` remain false;
the read cannot resolve the manual's denominator conflict or activation timing.

The complete candidate must validate before yielding its first write. A current
candidate needs the exact independently identified model, raw identity/version,
target and configuration context, a model-specific effective-current ceiling
and qualified field semantics. Percentage validation uses the merged candidate
and retained settings only when its denominator is independently established;
integer arithmetic checks the resulting bound without overflow. Unknown active
mode, unresolved effective-current limits or unresolved denominator block the
affected write. They do not block raw reads or an independently qualified
lock-delay update. A stationary qualification is fresh, exact-target evidence,
not an inference from a successful identity read.

The current bound is checked at every intermediate tuple in the fixed field
write order before yielding any traffic. A safe final tuple cannot conceal an
unsafe intermediate mode/current combination, and no automatic write reordering
or rollback is promised.
An explicit closed-loop transition requires a nonzero encoder setting when the
algorithm word is written. A later selected encoder update cannot repair an
invalid intermediate transition; establish the usable setting first through a
separate explicit operation.

`DriverPrerequisites::controlIdentity` retains the checked identity context.
The application supplies `exactModelQualified`, its own nonzero `modelSourceId`,
`qualifiedModelCode` and `qualifiedFirmwareCode`, plus exact candidate effects
in `controlEffectsQualifiedFields`/`qualifiedControl` and qualified observation
bounds in `controlEarliestUs`/`controlLatestUs`. Current-dependent candidates also
require `nativeCurrentLimitQualified`, `maximumEffectiveLimitMa` and
`currentPercentBaseQualified`. These default to unavailable, not bench values.
The identity is checked against its raw frame, target and generation before use.

Candidate dependencies use documented meanings and independently supplied
qualifications. Numeric ordering such as base percent <= closed-loop percent or
lock percent <= open-loop percent is not asserted by the reviewed source and is
not invented. Changing an algorithm or feedback scale also requires qualification
of its consequences for the selected motor; merely knowing an enum is not enough.

Requested, acknowledged, observed stored and active values remain separate.
Cancellation is local; it does not restore settings or request a motor stop.
Partial application retains the selected-field progress, raw frames and possible
effects. Missing or malformed acknowledgements/readbacks remain uncertain. There
is no automatic replay, rollback, persistence claim or promotion of a checked
echo into physical completion.

## Effects and application policy

Accepted writes invalidate relevant configuration and state freshness, readiness,
prepared operations and coordinate confidence. Algorithm changes affect feedback
meaning and control mode. Encoder changes additionally invalidate the configured
encoder scale and origin relation. Current and lock changes affect torque-producing
state assumptions. Historical raw observations/results keep their original
target, configuration generation and evidence; they are never rewritten to match
a new setting. Later reads detecting an external change use the same invalidation
path. A fresh observation alone does not retroactively qualify an earlier write.

The standalone application owns exact-model evidence and the bench-specific
policy. Its ordinary read route preserves raw algorithm 3. Since wired bench 15
it admits one field per request through the candidate table below; current and
encoder writes outside it stay refused. Its stopped-state policy may use an
unconfirmed but checked, on-time FC06-shaped frame followed by confirmed FC03
readback. Matching readback settles only the observed stored word:
acknowledgement remains false, the original write execution remains unknown and
activation/persistence remain unproved. Failure does not trigger a second write.

## Admitted candidates (wired bench 15)

[Wired bench 15](reports/2026-11-19_wired_bench_15_control_tuning.md) replaced
the lock-delay-only rule with one row per field
(`examples/probe_cli/SettingCandidates.h`). `control set` and the API admit one
field per request, after the same identity, stopped-state and effects checks as
before:

| Field | Row | Reason | Bench effect |
| --- | --- | --- | --- |
| `algorithm` | refused | Neither target mode has a qualified current tuple. The percent base and effective-current ceiling remain unresolved | T10 NOT RUN. T11 passed refusal only for 1 and 2. Neither transition ran |
| `encoder-resolution` | refused (`encoder_change_refused`) | T12 (5 December 2026): 2000 in RAM made drive 4 hunt and `stop fast` did not end it, so encoder changes are refused again (`44f7417`) | T12 FAIL |
| `maximum-effective-current`, `closed-base-current`, `open-maximum-current` | refused | Effective-current ceiling and percent base unresolved; open loop only applies under algorithm 1 | Current needs an instrument (standalone 08) |
| `closed-maximum-current` | listed: 50, 25, 10 % of the pinned word, alone, pin and prior read at algorithm 3 | Core `listedCurrent*` qualification (A2-F12): one field, one value, bound to the prior read and the algorithm word; no lower-current claim | T9 |
| `lock-current` | listed: 50 % of the pinned word, as above | As above | T8 |
| `lock-delay` | 0..20000 ms | Documented range; no current change | T7 |

The core's listed-current qualification
(`DriverPrerequisites::listedCurrentQualified`, `listedCurrentField`,
`listedCurrentValue`, `listedCurrentAlgorithm`, `listedCurrentSourceId`)
replaces the ceiling and percent-base requirements for that one write only,
and only for slot 3 or 6 at algorithm word 3. Every other current candidate
keeps the refusals above.

**D7 exact restore.** Every row also admits the same field's word of the pinned
read: the first complete checked control read of that drive in this host serial
session. A recovery or `useaddr` does not replace the pin; a host tuple change
or a restart does. Pins are kept for four drives per session; a drive read
after every slot was taken has none, and its changes refuse `pin_required`
before TX. The core checks it (`DriverPrerequisites::exactRestore`,
`restoreSource`, `restoreSourceId` naming the pin's read): one field, a complete checked read of the same group and
drive whose words match its frames, the value equal to the source word,
whatever its range (a lowered current word). Stopped state, the prior read,
identity, effects and a nonzero encoder word are still required, and a current
word (slots 2..6) is restored only while the live algorithm word equals the
source read's. The application writes the algorithm word back only as the
bench's 3. The update terminal names
the source (`exact_restore_source`). `tuning candidates check control FIELD
VALUE` runs the same admission without a frame; wired bench 15 ran it with the
baseline word before every listed change.

The pin can predate recovery and a binding generation change. Its times
must be ordered within each exchange and end by admission. Age limits
apply to the current prior read, stopped state, identity and qualifications.
Verified writes update the comparison baseline. They leave the original
pin intact. An ordinary candidate takes precedence when it also matches
the pin. See the [D7 review](reports/2026-12-27_ess_08.md#source-and-freshness).

### Measured effects (wired bench 15)

Model `0x4EEA`, firmware `0x0029`, 19 November 2026, drive 4 with Y0 on the
board input `aux1` (read inverted), reference move M (+2000 native steps at
120 rpm, ramps 100 ms, then the return).

| Field | Values | Result |
| --- | --- | --- |
| `lock-delay` | 1000, 3000 (stored 200) | Brake output (Y0 = 5, on after an enable) did not change during M or within the lock time plus 1.5 s after the stop, at 200, 1000 and 3000: function 5 follows enable and release (p28), not the lock time. Lock transition and holding torque need an instrument |
| `lock-current` | 20 (50 % of 40), listed row | Stored word only: M completed as at 40 (in-position sample 1136-1144 ms after the move request); holding torque needs an instrument |
| `closed-maximum-current` | 50, 25, 10 (of 100), listed rows, restore proven before each | M completed without alarm at 600 rpm. Drive 4 reported +2000 and returned exactly. Drive 2 reported +2001 and returned one count short in all 26 trials including controls. Drive 4's running output lasted 489 ms at 100 and 500, 324 and 378 ms at 50, 25 and 10. Cause and current remain unknown |
| `algorithm` | 1, 2 | Refused before any frame (T11); the open-loop maximum (T10) and the `0x000A` meaning per mode were not exercised |
| `encoder-resolution` | 2000 | Not run on 19 November (owner away). **FAIL on 5 December 2026** (T12, owner present, image P from `50470bc`, 4000 stored): a +200 move changed the feedback by 240, then the motor hunted by about ±12 increments with loud vibration and reported RUNNING. `stop fast` did not end it; a controller reset and `motor-release 4` released the motor. The word stayed 2000 until the next power cycle reloaded 4000 ([owner session 2](reports/2026-12-05_owner_session_2.md)) |

None of these is a current or torque measurement; the percent base stays
unresolved.

The native profile route uses the same public candidate and sequence:

```text
control read [address]
control set FIELD INTEGER [FIELD INTEGER ...] [address]
```

Fields are `algorithm`, `encoder-resolution`, `maximum-effective-current`,
`closed-maximum-current`, `closed-base-current`, `open-maximum-current`,
`lock-current` and `lock-delay`. They use strict integer parsing with native
counts, mA, percent or ms. Unselected values do not change, and no startup/probe/read or
ordinary motion preparation writes these settings. The Python console preserves
command/operation correlation, checked raw evidence and explicit retention and
release. Its finite setting campaign never retries an uncertain write.
The console allows 128 input bytes including the terminator and 22 tokens
including an optional `@ID`; long field names
can limit a single CLI candidate before the public API's eight-field capacity.
Split explicit commands are separate non-atomic updates, each with its own fresh
baseline, qualifications and retained result. The core API still supports all
eight fields as one validated candidate within fixed storage; the standalone
application admits one field per request (wired bench 15).
Every field is individually reachable through the CLI. Python rejects an
oversized candidate before writing a console line; it never splits or retries
one automatically. Full sixteen-step formatter fixtures test retained output
capacity, independently of console input admission.
Algorithm also accepts the named enum values `open-loop` and `algorithm-1`;
these select documented codes 1 and 2 through the same typed preparation.

## Qualification

Native source, range, model, stopped-state, stale-context, partial-application and
uncertainty tests pass through the real core and application SDK paths. The
twenty-three actual core/formatter fixtures include full sixteen-step output and
cancellation at every boundary; the largest current fixture is 2980/8192 bytes.
These are software evidence, independently of physical behavior.

The [implementation COM13 evidence](archive/reports/ess_release_17_2026-10-04.json) reads all
eight fields as `[3,4000,5600,100,40,100,40,200]`. The stopped lock-delay update
200 to 201 ms and explicit restoration to 200 ms both have confirmed separate
readbacks. Every FC06 frame keeps acknowledgement false, response source
unconfirmed and execution unknown. Stored-value settlement passes; active lock
behavior, torque and persistence remain unqualified. In particular, the observed
effective-current code 5600 does not resolve the model ceiling or justify a
peak-current conversion.

Algorithm, encoder and current candidates fail before traffic through nine
application gates. Their effects are not exercised merely to credit coverage;
physical mode switching, current increases, lock transition timing and torque
effects remain NOT RUN. The one feedback change tried later (T12, above)
failed. The ending control baseline exactly
matches the original, with no motion or automatic replay. Detailed named-image
latency, errors, owner/capture gaps, resources and cleanup are in the report.

Configured encoder counts remain distinct from physical resolution and shaft
accuracy. Lock readback is not measurement of holding torque or transition timing.
No hardware setup assumption becomes a universal profile default. Larger retained
contexts/cache remain application storage in PSRAM on the reference ESP32-S3;
ISR/capture/driver state and stacks remain internal. Final ABI sizes and memory
watermarks belong to the named-image report.

The [fresh combined audit](archive/reports/ess_release_16_17_audit_2026-10-04.md) checks
stored-segment and control-setting contracts. Write acknowledgement or checked device
rejection requires qualified frame closure within the retained write budget;
late checked bytes stay raw evidence with unknown execution. An on-time closure
delivered later keeps its original classification. The Python checker follows
the same rule.

The [fresh 17/18 audit](archive/reports/ess_release_17_18_audit_2026-10-04.md) caps writes
by every copied previous-settings window as well as stationary, identity and
effects evidence. `driverWriteDeadline` supplies the same immutable budget to
the CLI. Baselines require the complete checked transport envelope. A failed
grouped refresh retains prior raw values but invalidates dependent assumptions
when its checked prefix already proves a changed setting. Historical results
retain their original context. The final image repeats all eight reads and
lock-delay stored restoration with zero transport/capture errors.
