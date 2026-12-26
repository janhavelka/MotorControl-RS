# Configured stops and named console refusals on the bench (14 December 2026)

## Result

Image `07b0f65` passed the listed console cases on COM13 and the
regression. The untested hardware cases are listed below. Owner decision D21 (stop to a configured address without a checked
reply) and the named `io set`, `enable_settling` and `not_selected` refusals
behave as the [CLI contract](../cli_contract.md) states. The narrowed
alarm-clear witness still admits the wired bench 16 G1 case. The
`exception_example` label marks only the three function-manual example frames.

## Image and checks before the bench

- Commit `07b0f65`. Native suite 171/171; `verify.py --mode full --firmware
  all`: PASS (native, package, the four Arduino environments and the four IDF
  builds). CI run 49340665826 on the same commit.
- Arduino image `bench_s3_load_timer`, SHA-256
  `A8BD62291E965156A21BBACA6EF0C3E08BCE38BA866F021661485CA6E17FD1B5`, flashed
  to COM13. The first session after the boot ran the D21 cases, so drives 2 and
  4 had no checked reply in this boot.

Scripts, logs and run folders are in the
[evidence ZIP](2026-12-14_d21_named_refusals_bench_evidence.zip).

## Console checks (`b1.py`, drive 1 selected)

| Step | Expected | Result |
| --- | --- | --- |
| `stop normal 2`, `stop normal 4` before any read of 2 or 4 (board-table addresses) | `accepted` (was `unavailable`) | `accepted`; each terminal `observed`, execution `acknowledged` |
| `stop normal 3` (no drive, not configured) | `unavailable` before TX | `unavailable` |
| `io set x1 3 1`, no `assign` record | `invalid`, `assign_facts_required`, `io read`, `x1` | as expected; no TX |
| Same after a local `assign` record stating function 2 | `invalid`, `assign_facts_differ`, `io qualification install`, `x1` | as expected; no TX; record revoked; `io read` x1 still 2 |
| `position-clear 2` (qualification installed, drive 1 selected) | `unavailable`, `not_selected`, `useaddr` | as expected; qualification revoked |
| `enable 1`, then `move relative 100 steps` inside the 1 s wait | `busy`, `enable_settling`, `motion`, `none` | as expected; no move sent |

## Exception reads and debug labels

- `bench_probe.py read-exception 3`, `5` and `6`: each rc 0, one iteration,
  no retry.
- `debug decoded` around `read exception 3`, `5`, `6` (`dbg.py`): 30 traffic
  lines. The three example TX frames and their correlated RX carry
  `exception_example` (`empty_address`, `read_count`, `write_only`) with
  `decoded` null (decoder status `UNSUPPORTED` or `INVALID_CONFIG`). The
  ordinary `read state` TX/RX before and after decode `OK` and carry no label.
  Direction and end lines are unchanged.
- Device replies match the earlier FC03 exception route: `0x001C` and `0x0027`
  return a normal one-word reply; `0x0020/32` returns exception 5.

## Motion checks

- `bench_motion.py --phase forward` and `--phase stop-normal` on drive 1: `ok`,
  workload verified, 0 failed campaigns. Each phase states the start-speed
  relation from its own `motion-profile read` and restores the profile.
- Wired bench 16 G1 rerun on drive 4 (`bench_scenarios.py --scenario
  alarms-failures --cases G1 --image-level 16`, run
  `2026-12-14_wb16_g1`): deviation threshold 8, `move relative 2000` at
  120 rpm. Alarm 5 latched mid-move with motion word 28 and speed 0; the move
  ended uncertain. `stop fast` reached `observation_limit`. `alarm-clear` after
  one fresh read: `axis_conflict` with no frame; after a second read: admitted
  and observed (motion 0, alarm 0). `enable` and the tuning setter stayed
  `axis_conflict` until a second `stop fast` was observed; `enable` then
  passed. Threshold restored to 4000. Integrity and session verdicts PASS.
  This is the same sequence as wired bench 16; the narrowed witness admits it
  because the conflict includes the uncertain move.

## Regression and ending state

`quick` on drives 1, 2 and 4: rc 0. `baseline-compare`
(`2026-12-14_wb21_b1compare`): 573 compared, 0 differ, 0 unknown.

Not run on hardware: `wiring_unknown` and `assign_facts_stale` (native tests
cover them); a D21 stop to a group member that is not in the board table (all
group members on this bench are board-table addresses).

Ending state: image `07b0f65` on the board; drives 1, 2 and 4 at addresses 1,
2 and 4, 115200 8N1, enabled, stopped and alarm-free; outputs off; no
qualification installed. The K1 soak on this image started afterwards; its
result is recorded separately.
