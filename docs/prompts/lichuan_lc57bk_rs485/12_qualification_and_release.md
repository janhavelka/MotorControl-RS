# 12B — LC57BK qualification and release reconciliation

Use these cases within the [RS campaign](../ess_driver/12_qualification.md#other-profiles)
under [the execution contract](execution_contract.md). Hold all changes,
automation and offline checks in [19–21](../ess_driver/README.md#where-to-start).

## Software closeout

Completed on 14 December 2026. The [software review](../../reports/2026-12-14_lc57bk_12b_software_closeout.md)
covers the 127 source rows, unresolved questions, API, console, tests and
packaging. See the [handoff](progress.md#stage-12b-software-closeout-handoff-2026-12-14)
for the verified scope. Recheck affected packages, profiles and consumers
on the exact final commit after software changes.

## Physical qualification when the fixture exists

Stage 12A and physical qualification remain open. Begin with the
[12A first-contact questions](12a_first_contact.md) on an identified,
authorized LC57BK fixture. The COM13 fixture has only ESS drives.
Qualify only the named subset.

1. Record nameplate/model, open/closed-loop hardware, firmware/raw identity if
   available, source revision, supply, wiring, shaft/load condition, serial tuple,
   adapter/image and authorization. Resolve listing/manual encoder/model
   discrepancies; do not infer firmware identity from a generic responder.
2. Begin with non-changing reads and retained raw frames. Establish configuration,
   state address, coherent feedback, parser/echo evidence and transport timing.
   No automatic writes, alarm clears, setup changes or probing by motion.
3. Establish explicit command/stop prerequisites and a restoration plan. Run
   small finite position moves, prepared stop paths, repeated starts/rearm,
   absolute/relative policies and negative native wire values only when their
   encoding is actually qualified. Moving toward a smaller nonnegative absolute
   target is distinct from encoding a negative displacement. Retain before/after
   settings and all uncertain outcomes.
4. Qualify open-loop and closed-loop behavior independently. Measure encoder
   mapping and shaft displacement when claiming physical position accuracy.
   Software timestamps bound observations; electrical timing needs measurement.
5. Add method-specific homing, switch/output/brake tests only with their fixtures.
   Add communication/persistence restart cases only with actual restart control.
   Deliberate wire faults and lost-ACK scenarios must preserve no-replay and have
   an explicit bounded test plan. No unbounded jog, moving link-loss or extended
   unattended soak is implied by this stage.
6. If failures occur, deliberately reproduce within authorization and retain
   bounded diagnostics for root-cause analysis. Keep failed aggregates and raw
   evidence. Return defects to G0 and require a new verified candidate
   and admission before rerunning the original scenario and short regression.
   Leave an unresolved investigation when the distinguishing measurement is absent.

## Completion criteria

Deliver a matrix by exact model/firmware/image/operation: implemented,
software-tested, hardware-tested, unsupported and unresolved. Attach local/CI
results and any hardware report with restoration outcome. Do not label the entire
family qualified from one free-shaft motor. Archive completed implementation
prompts only after transferring remaining qualification obligations to the
maintained backlog. If hardware is absent, finish truthful software closeout and
leave physical qualification explicitly open. Commit/push the owned changes.
