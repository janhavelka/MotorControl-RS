# Drive discovery and non-changing probes

ESS presence probes, typed identity/configuration reads and bounded scans are
implemented through the shared application owner. See the
[discovery API](ess_discovery.md) and [read API](ess_reads.md) for actual types,
commands and limits. The second compiled candidate, `lichuan_lc57bk_rs485`,
offers one non-changing probe. LC-USER p6 documents 0x0010 as the subdivision
setting. `lc57 probe [address]` reads one word and reports the raw value.
A valid normal or exception reply identifies a responder only. A bounded LC
scan uses the same query. Identity and firmware resolution remain unavailable.
The TL57-R candidate uses FC03 at `0x0001/1`. Its checked reply supplies a raw
version word. TL-USER p. 15 reverses the hardware and software labels between
columns. The host retains the word without assigning either label. The scan
routes cover ESS, LC57BK and TL57-R, one profile per scan; `manufacturer
lichuan` names two profiles and is refused as ambiguous. Local inventory
exposes physical probe evidence per candidate.
[LC source policy](reference/13_lichuan_lc57bk_rs485.md).

This contract defines query evidence, side effects and application ownership.
Discovery performs reviewed reads only. A valid responder does not establish
its exact model/firmware mapping, readiness or completed motion. Alternate
motor tuples remain unqualified. The [coverage inventory](ess_api_cli_coverage.md)
separates implementation from hardware evidence.

The [axis API](axis_contract.md) exposes the common operations, the
[profile contract](profile_contract.md) records per-device evidence, and the
[CLI](cli_contract.md) is one consumer. The application owns serial settings,
bus arbitration, scan scheduling, time, cancellation and result storage.

## Three separate operations

| Operation | Meaning | Traffic |
| --- | --- | --- |
| Catalog | List compiled manufacturers/profiles, identification methods and probe availability | None |
| Probe | One smallest reviewed query sufficient to test a selected endpoint's responsiveness | Normally one request/reply; explicitly bounded by profile |
| Discover | Iterate an explicit bounded set of candidate profiles, endpoints and serial tuples; refine identity where documented | Scheduled probe/identity reads only |

The implemented common `prepareProbe` is distinct from
`ESS_RS::prepareIdentity`. A quick probe can
establish that a responder exists without reporting its complete identity or
state. If the smallest documented identity read is also the best probe, both
operations may share a codec path; they still report different evidence
requirements. A profile with no documented suitable probe returns an explicit
unsupported result before yielding traffic. No placeholder success is allowed.

"Non-changing" means no requested motor action or change to configuration,
coordinates, enable state, alarms, pending commands or persistent storage,
and no consumption of latched status/events. It does not mean a nonfunctional
stub. Probe selection must account for documented read side effects and any
operational effect of communication itself. A nominal read or diagnostic
opcode alone is not evidence of suitability. Do not use stop, enable, jog,
alarm reset, save, guessed invalid writes or read-to-clear fields as probes.

## Implemented ESS probe

`ESS_RS::buildProbe` builds FC03 for read-only model register 0x0000, one word
(function manual physical p68). `parseProbe` checks the complete response and
returns the raw model value. No consuming side effect is documented for this
identity field. This is the smallest holding-register read: eight request
bytes, seven success bytes or five exception bytes. No universal timeout or
confirmed model interpretation is established; hardware evidence is limited
to the recorded read-only bench configuration.

Unknown raw values remain observable. Probe success refreshes only the caller's
responsiveness evidence, not position, readiness, alarm state or completed
motion. The codec performs no scan, retry, setting change or I/O. These helpers underpin the common `prepareProbe`; the application owns scan sequencing.
The [serial comparison](reference/08_serial_protocol_review.md) records other
manufacturers' prospective queries and why read-only alone is insufficient.

## Per-profile evidence and API

Extend the profile coverage ledger with:

- Exact supported probe/identity operation, source revision/page and applicable
  models/firmware. Record an explicit unsupported or unresolved reason where
  necessary instead of silently omitting a profile.
- Smallest sufficient request/response, address format, checksum/framing,
  exception behavior and exact validation requirements.
- Read side effects and why the chosen query satisfies the non-changing
  contract; declare any communication-watchdog interaction where documented.
- Expected response bounds, measured timing when available, and a caller-set
  deadline. "Fast" means minimal work with an explicit bound, not one universal
  timeout across all manufacturers.
- Identification fields and confidence that the reply can establish:
  responsiveness, family, exact model, firmware or ambiguity.
- Permitted serial tuples and endpoint ranges for bounded discovery, plus
  compatible candidate sets on which those queries may be used.

The implemented `ESS_RS::readCapabilities` reports the current non-changing
probe, identity and configuration read surface without I/O. The common discovery
capability API and `prepareProbe` are implemented, with fixed-size descriptions
and results and caller-owned operations. Concrete ESS probe contexts and native
functions live in `profiles/ess_rs/Discovery.h`, together with the common
forwarding overloads. Common inventory/outcome types remain in `Discovery.h`
without including a manufacturer header. Discovery orchestration belongs to the
consumer and can reuse those operations without parsing CLI strings or depending
on Arduino, ESP-IDF or FieldCore services.

Return structured evidence for a validated responder, identity mismatch,
ambiguous candidates, device exception, no reply, malformed/checksum failure,
unsupported/unresolved operation, busy admission or exhausted budget. Keep
normal operation/transport outcomes separate from identification confidence.
A checked exception can prove a responder rejected the query; it is not a
successful identity read. A familiar response shape does not establish a
manufacturer. An unrelated slave reply does not prove the selected endpoint
responded. A timeout is an observation, not proof that no motor exists.

The application records probe attempt/success times separately. A successful
probe can refresh communication-presence evidence, but cannot refresh motor
position, alarm, homing or readiness observations that were not read. It does
not automatically resolve an earlier uncertain motion command.

## Bounded discovery behavior

The caller selects a profile or manufacturer group and supplies the endpoint
range, baud/format candidates, per-query deadline, overall deadline, request
limit and result capacity. A manufacturer filter expands only to reviewed
profiles in that group; it does not choose a universal manufacturer command.
The default scope is the selected profile and current serial tuple, not all
possible protocols and settings. Broadcast discovery and address reassignment
are outside this read-only contract.

Scanning must not assume that queries harmless to one protocol are harmless
to another. Use explicitly selected, reviewed candidate sets on a compatible
bus or an isolated target. If a safe candidate set is not established, report
the missing prerequisite rather than transmit guessed protocol mixtures.
Supporting multiple profiles in one library does not prove safe coexistence
on one physical bus.

Only one request is in flight on a bus. Advance scans cooperatively, publish
bounded progress and stop on cancellation/deadline/capacity exhaustion with
an explicit incomplete result. Preserve already collected findings. There
are no hidden retries; the default quick probe uses one attempt. Any retry
budget is explicit, allowed only for the reviewed operation, and counted
against the scan limits. Stops and required motion refreshes take priority;
reject a scan if its host-setting changes or timing would conflict with
active operations.

A scan may change host serial settings only at settled transaction boundaries
under application ownership. Preserve the original host selection and tuple,
restore them before resuming ordinary work, and report failed restoration.
Each finding retains the actual tuple/address/profile evidence under which
it was observed. Discovery does not automatically rebind an axis, change
device settings, infer a coordinate scale or mark a motor ready for motion.

Several profiles may accept the same reply. Retain all matching candidates
and refine with documented non-changing identity reads where available;
otherwise report ambiguity. Distinguish malformed/contended traffic from
confirmed identity. Duplicate-address devices or indistinguishable replies
are not automatically repaired, and a valid reply does not prove that only
one physical device is present at that address.

A scan may continue past a silent address only in a context where a late
reply cannot be mistaken for a new one: one tuple, no address probed twice,
one bounded settle per silence, termination on any late byte or foreign frame,
and an explicit operator recovery before ordinary traffic or a new scan
(the ESS `past-silent` mode, [discovery guide](ess_discovery.md#continuing-past-a-silent-address-past-silent)).
Without such a context, a fault ends the scan.

## CLI and qualification

- `profile list` is the local manufacturer/profile catalog; `caps` includes
  probe/discovery availability and gaps.
- `probe` prepares the ESS query, `lc57 probe` the LC57BK query and `tl57 probe` the TL57-R query.
- `read identity` explicitly requests supported identity fields.
- `discover [manufacturer stepperonline | profile ess_rs|lichuan_lc57bk_rs485|lichuan_tl57_rs485] [bounds...]` performs the
  explicit bounded scan. Help specifies address/tuple, time/request and
  result limits. `cancel` stops further scan work without erasing results.

Native tests must establish that every probe/discovery path emits only its
reviewed queries, refuses unsupported/ambiguous candidate prerequisites,
validates complete responses, preserves uncertain identity, respects budgets,
and yields to stop/refresh obligations. Test malformed replies, exceptions,
wrong addresses, late frames, duplicates, cancellation, partial findings and
host-setting restoration. CLI/direct API results must agree.

Hardware qualification records probe latency and behavior with exact model,
firmware and serial settings, plus evidence that the query does not perform
a functional operation or consume state. Track implementation and hardware
qualification separately: native-tested candidate code can exist while its
hardware behavior remains unqualified. ESS is first;
Leadshine iEM-RS remains the contrasting design target. No generic probing
command or universal response-time guarantee is presumed.
