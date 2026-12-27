# Audit integration, 27 December 2026

The [26 December corrections](2026-12-26_audit_corrections.md) were
prepared against `41128bd`. The later audit examined `a9f1294`, which
did not include them. At handoff, main and origin/main both pointed
to `3eefd02c0c5513f02031205912acca5e82cbd882` with no tracked changes.
The local [assignment](../archive/prompts/audit_corrections.md) is now
archived. The ESS sequence and runner selection are unchanged.

All seven failures reproduced at handoff. The exported files matched the
delivery hashes. The report index needed a manual merge to retain the
stage 06 and 08 entries. The original stage 08 work was in `0c96168`.
The [stage 08 review](2026-12-27_ess_08.md) covers the tuning procedure.

## What the evidence supports

| Finding | Decision and limit |
| --- | --- |
| Transmit-only window | Fix the ordering of an earlier expiry or cancellation against a completed window. A late poll alone is valid. Closure wins equality. SENT still says nothing about execution. |
| Input start observation | Four early samples cannot cover the release interval. Require a final sample requested at or after the boundary. A forced direct event does not establish that the normal owner scheduled a late read. |
| Repeated absolute target | Speed alone at the held endpoint cannot prove another start. Drift alone cannot establish one either. Keep standstill and start evidence separate. |
| JOG bounds | The approximate request exceeded the software admission bound. There was no measured overspeed. Check both signs and the remaining margin in TL57 and ESS. |
| Velocity limits | An unknown kind returned success as inspection. There was no demonstrated arming, raised limit or motor write. Reject the kind explicitly. |
| Interrupt capture | A truncated or corrupt diagnostic copy cannot prove a count. The synthetic example does not invalidate a historical trial. |
| Decoder | The out-of-bounds read was in the test fixture. Correct the frame and CRC there. |

The homing check also distinguishes zero offset for methods 33 and 35
with auxiliary 7 from paths that depend on word order. Both orders are
covered by complete staging frames. The original source pages and controls
are recorded in the [correction report](2026-12-26_audit_corrections.md).

## Further review

- Clamp the next wake-up to the armed deadline, including at the clock
  limit. A checked or lost read near that deadline now waits for expiry
  instead of scheduling a read at a wrapped timestamp. Copy caller
  options before reconstructing the sequence so
  rearming from its own options preserves the requested window.
- A stale capture watermark after noise could leave the runner busy.
  Limit the historical RTU silence exception to ordinary receive handling.
  Test expiry with and without cancellation.
- Reject absent, negative, fractional and non-integer start counts when
  interpreting captured evidence. A valid zero count remains meaningful.
- Exercise the installed headers and library for the final input sample
  and TL57 JOG admission. Test the Python client's existing `tl57-probe`
  command through a fake port. Its command list previously rejected the
  parsed request before I/O.

FieldCore-node was inspected read-only at `61ac6429`. RodTester pins
MotorControl-RS 1.0.0. It uses RUNNING for its observed state and owns
its 21-byte TX and 192-byte RX buffers. The standalone owner also checks
zero speed for standstill. Arduino RX closure timing and physical
qualification remain consumer work. No consumer policy was imported.

## Delivery and independent checks

| Commit | Scope |
| --- | --- |
| `e87e437` | Transmit-only cutoff order, stale capture and owner results |
| `8104f97` | Post-release sampling, repeated targets, deadline and rearming |
| `dc6107f` | Velocity bounds, invalid commands and installed consumer controls |
| `9ed1f85` | Interrupt evidence, decoder and homing fixtures |
| `d23b307` | Python TL57 probe and removal of unused declarations |
| `13cecef` | Tuning returns, brake evidence and safe cleanup after failed operations |

An independent reviewer reproduced all seven on the export base. The
reviewer rechecked the four additional defects in the wake-up, rearming,
stalled capture and malformed count paths after their fixes. Both runs
of the 26 focused suites passed. Additional controls covered 512 runner
and 96 input-start combinations. Source and installed consumers each
passed three tests. The optimized GCC 15.1 decoder warning was gone.

The TL57 client rejected a valid probe before I/O on the old command
list. The parser and fake-port tests now cover the responder and exception
paths, including one release per retained result. The command set gained
only `tl57-probe`. Private cleanup removed an unused TL57 enum, a stale
timing comment and an unused binding while retaining the home restore call.
Public entry points and historical evidence are intact.

Another reviewer reproduced a repeated threshold restore, a threshold
write after failed Y0 setup and a contradictory return position accepted
by the grader. All three controls passed after correction. The review
covered 84 alarm plans and 346 Python tests across tuning, alarms,
velocity, scenarios and records. An uncertain inverse now leaves the
setting unresolved. A separate verified recovery is still required.

## Integrated verification

The integrated Release build passed 26 audit suites and 32 suites for
the ESS settings, harness and parity checks. These selections overlap.
An earlier build mixed an older input-start object with the new rearming
test. Rebuilding the affected targets resolved the failure. The separate
fresh builds exercise the same regression. The optimized decoder check
passed with `-O3 -Wstringop-overread -Warray-bounds=2`.

Repository, promptset, register generation and ESS operation checks passed.
Both strict stage 01 matrices regenerated byte-for-byte, 2517 Arduino
rows and 1700 native IDF rows. Each has 1700 keys and zero validation
problems. No historical trial or release image received new credit.

The checked implementation and package inputs are in
`e7a6f029423ee1fbe7add9554f4adc64374308cc`. The stage 08 changes are
included. The first full run overlapped the review. It was stopped
before the IDF builds and is excluded from the following results.

| Stock verifier | Result | Evidence |
| --- | --- | --- |
| `--mode quick` in `quick-final` | 17/17 | 179/179 native suites, 3/3 source clients, 3/3 installed clients and both codec symbol checks |
| `--mode full` in `full2` | 22/22 | The same host, package and symbol checks plus four Arduino builds and four native ESP-IDF builds |

PlatformIO 6.1.19 built `bench_s3_units`, `bench_s3_probe`,
`bench_s3_load_poll` and `bench_s3_load_timer`. ESP-IDF 5.5.5 built
the S3 application, S3 and S2 core consumers and portable S2 consumer.
The application reports `v1.2.0-54-ge7a6f02`. The SDK reported a dirty
tree at `b774170f`. Ignoring CR at line ends gave no tracked difference.

Both ZIPs contained the same 120 files. Each member matched the checkout
byte-for-byte. The SHA-256 of both archives was
`3d29a0ed4f0c59820afafd98ceef586e9c7129ad8f9d1272bdbbc17782df3164`.
These local outputs do not replace the published 1.2.0 artifacts.

## Limits

The [stage 05 recovery gate](2026-12-26_ess_05.md#recovery-gate) remains
closed. No port access, firmware upload, motor write, restoration or bench
qualification took place. Preserve drive 4 binding 21 and the outstanding
573-field comparison. None of these reproductions establishes the cause
of S4. The Verify workflow is manually disabled. Remote CI is unverified.
