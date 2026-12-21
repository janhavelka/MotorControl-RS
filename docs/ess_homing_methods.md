# ESS homing methods and prerequisites

This table records the 35 documented choices in the preserved
[ESS function manual](vendor/Modbus-Series-Bus-Product-Function-Manual-V1.0_1_.pdf).
The source review covers physical PDF pages 19–20, 32–67 and 72–73.
The [register ledger](reference/ess_rs_registers.json) remains the source of
generated enums and catalogue descriptors. A listed enum is not an executable
capability. No methods 0, 15, 16, 31 or 32 are documented.

`H` and `L` mean the diagram's high search and low return/query rates, rather
than measured speeds. `+` and `−` are the manual's forward/reverse directions;
their physical shaft interpretation must be qualified with the actual driver
direction setting. Rising/falling below mean effective signal transitions,
after the configured terminal polarity. An active initial sensor often changes
the initial direction and omits the high-speed search.

| Method | Required reference / external signals | Initial inactive / active sensor path | Final reference approach | Physical PDF pages |
| --- | --- | --- | --- | --- |
| −4 | Collision mechanics; unresolved | Unresolved | Unresolved | 72–73 |
| −3 | Collision mechanics; unresolved | Unresolved | Unresolved | 72–73 |
| −2 | Collision mechanics; unresolved | Unresolved | Unresolved | 72–73 |
| −1 | Collision mechanics; unresolved | Unresolved | Unresolved | 72–73 |
| 1 | Internal Z + negative limit | −H / +L | +L, first Z after negative-limit falling | 32 |
| 2 | Internal Z + positive limit | +H / −L | −L, first Z after positive-limit falling | 33 |
| 3 | Internal Z + origin | +H / −L | −L, first Z after origin falling | 34 |
| 4 | Internal Z + origin | +L / −H then +L | +L, first Z after origin rising | 34–35 |
| 5 | Internal Z + origin | −H / +L | +L, first Z after origin falling | 35–36 |
| 6 | Internal Z + origin | −L / +H then −L | −L, first Z after origin rising | 36–37 |
| 7 | Internal Z + origin + positive limit | +H / −L | −L, first Z after origin falling | 37–39 |
| 8 | Internal Z + origin + positive limit | +H / −L then +L | +L, first Z after origin rising | 39–40 |
| 9 | Internal Z + origin + positive limit | +H / +L then −L | −L, first Z after origin rising | 40–42 |
| 10 | Internal Z + origin + positive limit | +H / +L | +L, first Z after origin falling | 42–43 |
| 11 | Internal Z + origin + negative limit | −H / +L | +L, first Z after origin falling | 44–45 |
| 12 | Internal Z + origin + negative limit | −H / +L then −L | −L, first Z after origin rising | 45–47 |
| 13 | Internal Z + origin + negative limit | −H / −L then +L | +L, first Z after origin rising | 47–48 |
| 14 | Internal Z + origin + negative limit | −H / −L | −L, first Z after origin falling | 49–50 |
| 17 | Negative limit | −H / +L | +L, negative-limit falling | 50–51 |
| 18 | Positive limit; conflicting figure labels | +H / −L | −L, positive-limit falling in prose | 51 |
| 19 | Origin | +H / −L | −L, origin falling | 52 |
| 20 | Origin | +L / −H then +L | +L, origin rising | 52–53 |
| 21 | Origin | −H / +L | +L, origin falling | 53–54 |
| 22 | Origin | −L / +H then −L | −L, origin rising | 54–55 |
| 23 | Origin + positive limit | +H / −L | −L, origin falling | 55–57 |
| 24 | Origin + positive limit | +H / −L then +L | +L, origin rising | 57–58 |
| 25 | Origin + positive limit | +H / +L then −L | −L, origin rising | 58–60 |
| 26 | Origin + positive limit | +H / +L | +L, origin falling | 60–61 |
| 27 | Origin + negative limit | −H / +L | +L, origin falling | 61–63 |
| 28 | Origin + negative limit | −H / +L then −L | −L, origin rising | 63–64 |
| 29 | Origin + negative limit | −H / −L then +L | +L, origin rising | 64–66 |
| 30 | Origin + negative limit | −H / −L | −L, origin falling | 66–67 |
| 33 | Qualified internal Z; no external input | −L; no slowdown input | First Z in negative direction | 67 |
| 34 | Qualified internal Z; no external input | +L; no slowdown input | First Z in positive direction | 67 |
| 35 | Current position; no sensor | No sensor-search trajectory | Current position becomes mechanical origin | 67 |

For 7–14 and 23–30, the table covers every documented starting-location branch:
if the origin is initially inactive on the far side, the indicated limit causes
a high-speed reversal before origin acquisition. It is therefore part of the
method's prerequisites, even if a favourable starting point can reach the
origin without encountering it. The original diagrams define intermediate
decelerations/reversals; the compact table does not replace those paths.
Several `c)` captions incorrectly say the origin is inactive while depicting
it active. Method 18's heading, Origin and Deceleration lines, both prose branches
and drawn trajectory (H forward then -L reverse, the shape of method 2 and the
mirror of method 17) all say positive limit. Only its figure captions say
“negative limit”. The [standalone 05 experiment](reports/2026-12-01_standalone_05_homing.md) confirmed
the positive limit on the firmware (see [below](#bench-disposition-wired-bench-12)),
so the captions are a caption error and method 18 is implemented.

The maintained inactive-caption/active-drawing conflicts are method 10 p43, 13 p48, 14 p50,
26 p61, 29 p65 and 30 p67. Method 28 has a separate discrepancy: the p63(a)
prose describes direct origin acquisition, while its drawing shows the far-side
negative-limit reversal. The p64 drawing following (b) shows direct acquisition,
while (b)'s prose describes limit reversal. The two drawings appear exchanged.
Both paths end at the negative low-speed origin rising edge. Preserve both
spatial branches in source-derived tests; do not use the a/b letters as reliable
path identifiers or generalize this interpretation to other methods.
See the [stage 01 source review](reports/2026-10-29_ess_software_contracts.md).

The 1 November positive-limit review corrects an earlier attribution to method
8 p40(c): its caption says **valid**, and the drawing agrees on active origin.
Methods 10 p43(c) and 26 p61(c) say **invalid** while depicting active origin
and a direct positive low-speed exit at the falling edge. Their active branches
are retained explicitly. The [positive-limit family paths](ess_homing.md#origin-plus-positive-limit-methods)
separate all three starting locations for every method.

The implemented subset is 1–14, 17–30 and 33–35. Method 35 takes auxiliary 7
(zero offset) or 6 (stated offset); the moving methods take every auxiliary choice
0-11 with a zero or stated offset (wired bench 12). All 28 switch methods
(4 + 8 + 8 + 8) have software paths and ran on the bench with host-driven switches
([below](#bench-disposition-wired-bench-12)). Their shared
[admission and observation contract](ess_homing.md#planned-auxiliary-setting-and-switch-method-integration-not-implemented)
keeps trajectories in the drive and sampled evidence in the host; it does not
require a host reconstruction of every physical edge. The four collision
methods report unresolved source semantics separately.
Unwired or disabled optional external inputs do not exclude 33–35. Internal Z
is a motor capability requiring qualification, not an external input terminal.
Software implementation establishes no physical homing qualification.

The negative-limit review independently checked pages44–50 and61–67. The
[negative-limit family paths](ess_homing.md#origin-plus-negative-limit-methods)
retain all24 spatial branches and method28's exchanged drawings. Method29's
conflicting (c) caption is on p65 and its active drawing is on p66. Method13's
content ends on p48; p49 begins method14. No unresolved method18 or collision
semantics are inferred from this completed planned partition.

The 1 November 2026 origin-method review independently checked every branch
on physical pages 34–37 and 52–55. Methods 5 (p36) and 21 (p54) repeat `a)` for
the active branch; text and drawing agree on the state. The complete
[origin-family paths](ess_homing.md#origin-reference-methods)
include intermediate reversals and separate indexed/non-indexed references.

## Parameters, auxiliary policy and unresolved fields

The p19/p20 setup uses method `0x0031`, search rate `0x0032`, return/query rate
`0x0033`, shared acceleration/deceleration time `0x0034` and offset pair
`0x0035–0x0036`. The serial trigger is `0x0027` bit 4 (`0x0010`); external
homing enable is input function 11 and is unnecessary for a serial trigger.

| Field | Documented range | Remaining interpretation |
| --- | --- | --- |
| Search `0x0032` | 5–3000 r/min, p72 | Default 120 is annotated 60 r/min; p20 writes 60 for 60 r/min. Physical encoding remains unresolved. |
| Return `0x0033` | 5–300 r/min, p73 | Default 60 is annotated 60 r/min; p20 writes 30 for 30 r/min. Reuse only qualified native words. |
| Ramp `0x0034` | 30–2000 ms, p73 | Default 50 is annotated 100 ms; p20 writes 100 for 100 ms. Physical encoding remains unresolved. |
| Offset `0x0035/2` | `−0xFFFFFFF` to `0xFFFFFFF`, p73 | The manual leaves order, sign and scale unresolved. Qualified homing uses the measured order-0 encoding below. |

Rates/ramp are explicit native register words bound to caller qualification;
these ranges do not establish a physical conversion or permission to assume
the annotated defaults. The only reviewed complete homing write is FC10
`0x0031/6`. No isolated `0x0035/2` or split FC06 offset write is permitted.
Zero words are order-independent. Nonzero offsets use signed native position
increments, two's complement, high word first. Order 0 is required for every
nonzero offset and for every auxiliary except 7 even at zero. Method 35 admits
7 with zero or 6 with offset qualification. Moving methods admit 0–11.
See the [measured cases](ess_homing.md#nonzero-home-offset) and
[pair disposition](ess_pair_writes.md).

Auxiliary `0x0030` is a choice 0–11, not independently combinable bit flags:

| Values | Physical offset motion | Resulting coordinate in order |
| --- | --- | --- |
| 0–5 | Run offset | Offset; zero; negative offset; actual; actual + offset; actual − offset |
| 6–11 | Keep position | Offset; zero; negative offset; actual; actual + offset; actual − offset |

Value 7 keeps position after reference acquisition and requests
coordinate zero; the end-coordinate rule of every choice is in the
[homing guide](ess_homing.md#auxiliary-choices-and-offsets-with-moving-methods).
Choice 7 still requires the limit-reference movement of 1/2/17/18 or index
search of 33/34. An acknowledged write or an old homed flag establishes no
new reference. Serial completion requires HOMED low then high, RUNNING clear
at completion and a fresh position pair satisfying the selected rule. Moving
methods must show RUNNING and HOMED low after the trigger. Only method 35
may use a fresh pre-start low. Missed transitions, stop, alarm, cancellation and uncertainty leave
the new reference unavailable. Device homing, explicit device-position clear
and host-origin setting remain separate actions.
The [evidence by method](reports/2026-12-21_ess_04.md#what-establishes-a-reference)
links each row to a trial or refusal. Only the sampled serial path can
publish a reference here. Function 11 observation cannot establish renewal.

Collision modes −1 through −4 appear only in the ESS appendix. Their direction,
trajectory and negative wire encoding are not defined by the positive-method
diagrams. P73's `0x003B/0x003C` lack access notation; p79's `0x0122/0x0123`
have RW/S and a conflicting threshold minimum. They remain distinct registers,
without aliases, writable permission or an invented collision procedure.

## External-input admission and fixture requirements

Use the [typed terminal setters](ess_io.md), then bind fresh X0–X3
function/polarity readback and declared wiring to the exact target and
configuration generation. Origin requires function 1, positive limit function
2 and negative limit function 3. Function 0 disables a function; unconnected
wiring alone does not. No method preparation silently changes an assignment,
polarity, stop or limit function.

Before admitting a switch-dependent method, prove the effective sensor levels,
initial starting-location branch, required rising/falling edges, return path,
shaft direction and bounded mechanical travel. Test initially active and
inactive sensors, both sides of the origin for limit-assisted methods, stuck
or absent transitions, alarm/stop preemption and loss of acknowledgement.
Methods using Z additionally require the closed-loop index capability and
its direction relationship. Independent stop and external observations must
be available for physical fixture tests; a missing switch or measurement is
NOT RUN, not simulated physical proof. Current free-shaft availability alone
provides none of the external-switch or collision fixtures.

FieldCore's current RodTester integration has 21-byte TX storage, typed motor
results and explicit RTU/echo policy. Capacity alone does not implement or
qualify a homing method; its selected motor module must explicitly support the
operation and retain checked evidence. See the [handoff](fieldcore_handoff.md)
for current consumer scope. No FieldCore types or edits are introduced here.

## Bench disposition (wired bench 12)

[Wired bench 12](reports/2026-11-19_wired_bench_12_switch_homing.md), 19 November
2026, model `0x4EEA`, firmware `0x0029`, drive 1 (representatives on drives 2
and 4), native words 16/12/100 at subdivision 1000, auxiliary 9 (7 for the zero
contract), switches emulated by the host from polled positions: origin window
1000 wide, 3000 ahead of the start (approaching), around it (active) or behind it
with the family's limit 500 ahead (beyond); the limit 4000 beyond the window.
Every branch is drive-reported (status, positions) and controller-timestamped
(GPIO times, sample windows); none is independently observed.

| Methods | Branches | Result |
| --- | --- | --- |
| 17, 1, 2 | inactive, active limit | PASS: phase order, HOMED completion, stop within dx of the limit release (17); 1 and 2 end on the first Z after it |
| 19-22 | inactive, active origin | PASS |
| 3-6 | inactive, active origin | PASS; final Z within one revolution plus dx of the edge |
| 23-26, 7-10 | approaching, beyond, active | PASS (all 24) |
| 27-30, 11-14 | approaching, beyond, active | PASS (all 24) |

Measured on drive 1: the internal Z is at a fixed angle (end positions 347-352
modulo 1000 in every indexed run). The direction sequence of every branch
matched the method row above, including the caption conflicts of 10, 13, 14,
26, 29 and 30 (the active drawings hold) and method 28's exchanged drawings
(both spatial branches as tabulated). The emulated switch is not a mechanical
switch: these results qualify the drive's sampled trajectory against ideal
edges with a bounded position error, not a real sensor, its bounce or its
electrical timing.

Method 18 (standalone 05, 1 December 2026, drive 1): an experiment image
admitted both limit roles, and the harness put either the positive-limit line
(X1, function 2) or the negative-limit line (X2, function 3) ahead in the
positive direction. With the positive line, the approaching branch searched to
the line, reversed and stopped at its release; the active branch returned
directly to the release. Both reported HOMED, twice each. With the negative
line, all four searches ran on to the travel guard. The conclusion holds for
that drive, firmware `0x0029` and X1 = 2, X2 = 3; a configuration without
function 3 assigned was not tested. The production image then ran method 18
through the ordinary route (case H1). See the [report](reports/2026-12-01_standalone_05_homing.md). Collision methods −1..−4 stay unresolved for the reasons above;
a run needs a mechanical stop and the vendor's negative encoding.
