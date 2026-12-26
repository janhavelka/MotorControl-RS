# Named home qualification refusals (R-13, 11 December 2026)

## Result

R-13 added named diagnostics for the `home qualification install`
cases below. The [owner](../../examples/probe_cli/QualificationApp.h)
still returns `qualification_rejected` for other failed installs,
including [an order-1 offset](../../test/paired_values_app_test.cpp)
and [a missing declared origin](../../test/fixture_wiring_app_test.cpp).
Input refusals in this table identify the terminal. The
[CLI contract](../cli_contract.md) lists the reasons. Admission still
depends on `homeReadiness` and `ESS::checkHomeQualification`.

| Case | Before | Now |
| --- | --- | --- |
| Active release (4) or stop (5, 6) input | `qualification_rejected` | `release_input_active` / `stop_input_active`, "read state", terminal |
| Active limit the method does not use (not method 35) | `qualification_rejected` | `limit_input_active`, "read state", terminal |
| Active motion trigger input (7-13) declared `unconnected` | `qualification_rejected` | `trigger_input_active`, "read state", terminal |
| Trigger input not stated `unconnected` | `qualification_rejected` | `trigger_input_wired`, terminal, no read |
| Unknown motion bits or input bit 0x10 | `qualification_rejected` | `unknown_state_bits`, "read state" |
| Word order not 0 or 1 where it matters | `reads_required` "read config" | `word_order_unsupported`, no read |
| Input polarity bits outside X0-X3 | `qualification_rejected` | `input_polarity_unknown`, no read |

`homeFirstRead` checks attempted ≤ earliest ≤ latest for configuration
and homing parameter reads. For cached motion and I/O it checks currency,
the matching configuration operation and age. Trigger wiring is checked
before trigger activity.

## Checks

- Native `homeInstallRefusalsAreNamed` covers every row above, then the
  accepted install after the cause is cleared, and method 35 with an active
  limit. The host validator (`_check_qualification`) requires `terminal`
  exactly on input refusals; `home_console_parity` checks accepted and forged
  replies. Native suite 170/170.
- `verify.py --mode full --firmware all`: PASS (native, package, the four
  Arduino environments and the four IDF builds).
- Commit `b9f35ac`: CI run 48837149549, 4/4 jobs pass (native gcc and clang,
  Arduino, IDF).

## Bench

Arduino image `b9f35ac` (`bench_s3_load_timer`, SHA-256 `06277B5D…7AE65A`) on
COM13, drive 1. Script and logs in the
[evidence ZIP](2026-12-11_r13_home_refusals_evidence.zip). No drive write:
reads, local qualification statements and the board's relay2, which drives X1
(positive limit at baseline) on drives 1, 2 and 4. Wired bench 11 L10 showed
that an active limit on a stopped drive sets only its input bit.

| Step | Result |
| --- | --- |
| Fresh `read config`, `read state`, `home read`; install method 17 | `done`, revoked |
| Install method 35 | `stored_auxiliary_differs` (drive 1 stores an auxiliary other than 7; unchanged rule) |
| relay2 on, `read state` | inputs 0x2 (X1), alarm 0, motion 0, position 16545 unchanged |
| Install method 17 (needs the negative limit only) | `limit_input_active`, `read_first` "read state", `terminal` "x1" |
| relay2 off, `read state`, install method 17 | inputs 0, `done`, revoked |

Two runs gave the same replies; only the second saved its log. The host
validator accepted every reply. `quick` on drives 1, 2 and 4: ok. Ending
`baseline-compare` (`2026-12-11_wb21_r13end`): 573/573 equal.

Not run: `trigger_input_wired`, `trigger_input_active`, release/stop and the
state-bit and configuration rows on hardware (they need input function or
polarity writes, or bits the drives do not report); the native test covers
them.

Ending state: image `b9f35ac` on the board; drives 1, 2 and 4 at addresses 1,
2 and 4, 115200 8N1, enabled, stopped and alarm-free; outputs off; no home
qualification installed; COM13 closed.
