# TL57-R progress

| Stage | Software | Physical evidence |
| --- | --- | --- |
| 01 | SOFTWARE COMPLETE | NOT RUN |
| 02–12, including 02b | NOT STARTED | NOT RUN |

## Stage 01 handoff

The [source review](../../reference/14_lichuan_tl57_rs485.md) and
[operation ledger](../../reference/lichuan_tl57_rs485_operations.json) freeze
the initial host policy. The four preserved snapshots, 203 documented
register words, 79 gaps through `0x0119`, 53 published frames and six model
candidates were checked. The original TL-USER pp. 8–26, TL-OP pp. 8–13 and
TL-EX pp. 4–12 were reopened against the field and operation tables. The
five DI function rows now retain the printed 0–17 range separately from
their sparse definition.

The field join resolves the exact source types, ranges, units, defaults,
pair members and raw labels. All 16 position and speed slots are accounted
for. The operation layer has 49 named records. It tracks 41 unstarted, five
unresolved and three unsupported operations and keeps implementation and
physical evidence independent. TL-D01–TL-D15 retain their specific open
qualification questions. No motor code, source snapshots, or discovery
inventory entries changed. No manufacturer contact or fixture traffic.

### Stage 02-ready codec subset

- FC03 unicast 1–247 and contiguous reviewed windows of up to 48 words.
  The longest is `0x00B0/48`, with a 101-byte reply. Raw half reads are
  valid. A typed 32-bit value requires both high-first words from one
  checked reply. There are 21 typed pairs, including read-only position.
- FC10 admits 20 complete two-word windows at `0x0037`, `0x0044`, `0x0046`,
  `0x0048` and `0x0050 + 6k` for `k = 0..15`. A full request is 13 bytes.
  This wire policy establishes no atomic write or sampling guarantee.
- FC06 admits the 123 ordinary unpaired settings and separate explicit
  output, commissioning and action classes. The codec stage checks wire
  shape and access. Typed operations own the full logical domain and
  fixture admission. Pair halves, holes, action reads, unrelated control
  bit combinations and factory setters remain excluded.
- Preserve raw exception codes. `TL-V02`, `TL-V44` and `TL-V52` remain
  rejection fixtures. `TL-V14`, `TL-V15`, `TL-V42`, `TL-V50` and `TL-V51`
  retain their valid bytes but violate the initial TL57 host policy or
  its request expectation. The polarity frames remain configuration
  examples with no ordinary trigger API. Use the independent ±1000
  printed target frames and separate derived integer-limit fixtures.

Start the codec under `MotorControlRS::Lichuan_TL57_RS485`. The checked
envelope and correlation helpers, ESS and LC57BK validators and operation
contexts, owner and common units were inspected at `7976d86`. A real
`0x0001/1` responder-only probe and inventory entry belong to 02b. The current
standalone 64-byte RX scratch covers the probe. Longer requests need an
explicit application size check or a capacity change. FieldCore `b5ab02a9`
remains read-only with an ESS implementation, 21-byte TX, 192-byte RX and
an 8N1-only motor admission policy. No FieldCore types enter the codec.

T1/T3 already run both offline bundles and exercise their required files,
semantic fields and provenance. The existing TL57 offline phase now also
checks the operation ledger and compares the reviewed access tables with
the register rows and published frame dispositions. Negative fixtures cover
gaps, partial pairs, unsupported windows, missing words, false qualification
and invalid citations. Workflow triggers and test registration stay unchanged.

### Verification

The policy commit `9ce69fea0def6c04bc104f46d7304c89a6798a6f` passed both
Lichuan offline source checks, the repository check, 36 reference tests and
17 verifier self-tests. Local quick verification passed all 159 native
tests and both source and installed package consumers, including the
codec symbol checks.

[Exact-commit CI](https://github.com/janhavelka/MotorControl-RS/actions/runs/46886438810)
passed native GCC, native Clang, Arduino and ESP-IDF. Physical qualification
was **NOT RUN**.
