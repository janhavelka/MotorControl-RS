# Three-drive bus check, 12 November 2026

The owner connected two more ESS drives to the bench bus. This session
identified them and checked the link with read-only probes. No write, motion
command or broadcast frame was sent.

## Result

- **Three drives answer**, at addresses 1, 2 and 3. Each reports model
  `0x4EEA`, firmware `0x0029`, active node equal to its address, and DIP word
  equal to its address. Address 4 does not answer. The owner confirms that only
  three drives are connected.
- **Unexpected address-3 exception.** In 5 of 600 probes of drives 1 and 2,
  `03 82 01 20 A0` followed the correct reply. This is a valid exception frame
  addressed as 3, consistent with a reply by the third drive,
  function `0x82` (FC02 refused), code 01. No FC02 request was sent. Probes of
  drive 3 itself passed 300 of 300.
- **The runner caught every case.** The estimated gap was below the
  configured 1,750 µs frame closure at 115200 baud. The runner treated the
  combined 12 bytes as one reply and failed it with `LENGTH`. No value
  was published from those replies. Each failure needed an explicit `recover`.
- **Motion and broadcast trials were put on hold** until the cause was fixed or
  the address changed. See "Risk" below.
- **After the owner moved the third drive to address 4, the link was clean:**
  0 failures in 12,000 transactions. The cause of the extra bytes is still
  unresolved.

## Fixture

| Item | Recorded value |
| --- | --- |
| Drives | Drive 1 is the user-confirmed ESS23-RS20. The two new drives report the same `0x4EEA` / `0x0029`; their model is not confirmed |
| Addresses | 1, 2, 3 by DIP switch; DIP words 1, 2, 3 (bench drive 1 earlier read DIP word 0) |
| Wiring | Short wires in a star, not a daisy chain (owner). One 120 Ω terminator on the controller board; SW1 off on all drives (owner). Board bias not known |
| Mounting | Bolted down, free shafts, powered (owner) |
| Board | Existing bench ESP32-S3 on COM13, image not reflashed; uptime about 5 minutes at first contact |
| Serial | 115200 8N1 |

The hardware manual (p9, p11) gives each drive a DIP switch SW1 for a 120 Ω
termination, and says that only the master and the last slave usually need it.

## What was run

1. Discovery of addresses 1-16 with identity reads (`00_discover.jsonl`). With
   a 100 ms query deadline, shorter than the runner's response timeout,
   address 4 ended in `REQUEST_DEADLINE` and the scan interlocked.
2. Discovery of 4-247 with the default deadline (`03_discover_4_247.jsonl`).
   Address 4 gave `NO_RESPONSE`, and the scan interlocked again.
3. `stress` 300 probes per address (`10_stress_addr*.jsonl`). Drive 1 failed
   probe 150 with `LENGTH`; the tool stops on the first failure, so the runs for
   2 and 3 saw only `recovery_required`.
4. A read-only link check (`11_link_raw.jsonl`, script `tools/linkcheck.py`):
   300 rounds of one model probe to each of 1, 2 and 3, raw traffic display on.
   After a failure the script ran one explicit `recover` and continued.

| Address probed | Probes | Passed | Failed |
| --- | --- | --- | --- |
| 1 | 300 | 297 | 3 |
| 2 | 300 | 298 | 2 |
| 3 | 300 | 300 | 0 |

Every failure has the same bytes, `<reply of drive 1 or 2> 03 82 01 20 A0`.
The 12-byte record spans 1,474-1,515 µs, against 1,042 µs for 12 characters at
115200. The excess of 432–473 µs includes inter-byte gaps and timestamp
uncertainty. It is consistent with the normal reply delay after a request.
It does not locate the gap precisely. The runner used fixed thresholds
of 750 and 1,750 µs at this baud (`RtuRunner.cpp::setRtuTiming`).

Runner statistics over the link check: 900 frames started, 8 failed in total for
the session, 0 RX errors, 0 discarded bytes, maximum poll gap 57 µs.

## Interpretation

Byte 1 of each normal FC03 reply is the function code `0x03`, which equals drive 3's
address. If drive 3 loses byte 0 of another drive's reply, the remaining bytes
start `03 02 ...` (address 3, function 2). A device interpreting this as an
unsupported function could emit the observed exception. This is a hypothesis.
For `03 02 4E EA` the expected CRC bytes are `15 8F`, whereas the two real
replies end in `0C 6B` and `48 6B`. A missing first byte alone therefore
does not reconstruct a valid request. No capture shows which bytes any
receiver accepted or the order of its checks.

We saw no such exception immediately after the master's own requests to 1
and 2. First-byte loss, turnaround timing, bias and reflections are possible
contributors. No electrical measurement or receiver trace isolates them.

## Risk

A three-word FC03 reply begins `xx 03 06 ...`. Dropping its first byte
would leave `03 06 ...`, resembling an FC06 write addressed to drive 3.
The remainder would still have to pass that drive's validation, including
length and CRC. No such write was observed. This was the reason for
suspending further work with the drive at address 3.

Addresses 6 and 16 (`0x10`) match the FC06 and FC10 reply function codes. A lost
first byte would give them function codes from register addresses, which are
not writes. They still risk exception collisions.

## Next measurements

The follow-up below records the owner's termination check and address
change. An isolated receiver trace and differential capture would be
needed to test the lost-byte hypothesis. A clean run at a different
address does not resolve it.

## Follow-up: drive 3 moved to address 4

The owner reported the termination state: one 120 Ω terminator on the
controller board, SW1 off on all three drives. The owner then set the third
drive's DIP address to 4.

- Identity reads (`20_addr4_identity.jsonl`) give active node 4 and DIP word 4
  for that drive. Drives 1 and 2 are unchanged. Address 3 gives `NO_RESPONSE`
  (`21_addr3_absent.jsonl`).
- Link check (`22_link_1_2_4.jsonl`): 1,000 rounds of one probe and one full
  state read to each of 1, 2 and 4. That is 3,000 probes, 3,000 state reads and
  12,000 bus transactions. All passed. Runner failures stayed at the session's
  earlier 9, with 0 RX errors and 0 discarded bytes.

With addresses 1, 2 and 4, dropping only byte 0 of an ordinary FC03, FC06
or FC10 reply would leave a function byte matching no configured drive.
The address change removed the observed symptom. Whether any receiver lost
a byte remains unresolved. The [fixture guide](../hardware_bench.md)
keeps 3, 6 and 16 free.

## Discovery finding

On this image a range scan stopped at the first unanswered address. The runner treats
`NO_RESPONSE` as a fault that needs recovery (`RtuRunner.cpp`), and discovery
ends with `TRANSPORT_FAULT` and an interlock (`DiscoveryApp.h`). Repair is
`recover`, `discover restore`, `discover finish`. A query deadline shorter than
the response timeout ended in `REQUEST_DEADLINE` the same way. Later
[discovery](../ess_discovery.md) added opt-in `past-silent` for one tuple
with bounded settlement. Default discovery still stops on silence.

## Evidence

[Evidence archive](2026-11-12_multi_drive_bus_check_evidence.zip): 5,873,346
bytes, 16 members, SHA-256
`703ce9d205442605688c6554019986809363dbbcd5bb0200d20bfd7760a6c5a7`. It holds
the JSONL session logs, including the follow-up, the two helper scripts and
`MANIFEST.sha256`. The scripts own COM13 and send probes, state reads and
`recover` only.

Not run: independent electrical measurement of the bus, writes, motion,
broadcast frames, termination or bias changes.
