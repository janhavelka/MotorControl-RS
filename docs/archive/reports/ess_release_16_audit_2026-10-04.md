# Prompt16 fresh independent audit

Baseline `6446dfe`; original prompt16 and execution contract were reread in full.
The audit checks actual committed core/application/console/Python callers, native
failures, generated ledger, original PDF and current FieldCore RS485 owners read-only.
It does not rely on the implementation summary. No firmware change was needed.

| Requirement/failure | Actual path / independent finding | Verification | Hardware / remaining proof |
| --- | --- | --- | --- |
| Three real indexed layouts; all16 indexes, reserved/pair access | Segments wrappers share DriverContext; generated helpers; no schema/queue/trigger engine | segments suite and18 actual C++/Python fixtures PASS | Six boundary reads PASS; pair writes unsupported, signed negative encoding unresolved |
| Candidate/context lifetime and partial failure | Raw copies, index/target/config generation, previous checked provenance, fixed absolute deadlines and six cancel boundaries verified |39/39 CTest; installed C++11 consumer remains1/1 PASS | No replay or changed retained result; shared-start mismatch remains unresolved |
| Public API/CLI/host parity | Actual owner/SDK and Python correlation reviewed independently | Found/fixed summary vocabulary `io-read/io-set` incorrectly used for segment scenarios; actual accepted/terminal/inspection/release regression PASS | Exact new campaign lines retained in JSON |
| Optional trigger fixture and source claims | Fresh passive assignments/wiring/polarity/levels separate; storage16/max8, PT5ms notPV | Native no-TX wiring/assertion/reserved/index cases PASS | External-trigger execution NOT RUN; no fixture/stop qualification |

Independent API reviewer found no further confirmed correctness defect in the
completed implementation. Source/coverage review also checks manual provenance,
model-specific selection limits and honest hardware dispositions. Required reusable
boundaries remain intact; FieldCore cancellation/borrowed buffers/echo stripping
are deliberate differences, not imported implementation. The only correction in
this audit affects Python diagnostics; no device control or wire behavior changed.

Another53 non-changing frames/533 RX bytes passed on the unchanged492000-byte
image SHA256 `daebd769bb8dbb11fafdb79edce0c5c19d06481aa9b878fc28234380dc9488c3`.
See [exact raw audit evidence](ess_release_16_audit_2026-10-04.json). Cumulative
board counters193frames/1920RX; errors/timeouts/discards/capture faults/drops0.
PT/PV original records, shared-start0, configuration/I/O/state remain unchanged.
Minutes-later shared-start reads remain0 and do not transform the original
uncertain0-to1 mismatch into success or prove firmware ignored the write.
No write or hidden retry occurred in this audit. On
[16 November](../../reports/2026-11-16_unattended_bench_tests.md#shared-start-speed-record-1-the-4-october-fail-reproduced)
a source-confirmed write still read back 0 on record 1. Records 2 and
16 stored their values. The discrepancy remains unexplained.

Final owner/results empty, DE released, no recovery required; load/monitor off.
Owner/capture maximum gaps302/54us and stack headroom3444/3268bytes; RAM/PSRAM
watermarks match the implementation report. Package/four-build evidence remains
current because the audit changes only host Python diagnostics and tests.
Generator/descriptor check and167 Python transport cases PASS;19 inventory
failure tests and18 actual segment fixtures remain in39 passing CTest suites.
No unperformed physical trigger, ramp, motion or all16 write test is advertised.
