# 19 - Next release

Read the [execution contract](execution_contract.md),
[verification](../../../verification.md#first-release-tag), the
[1.0.0 scope](../../../releases/1.0.0.md) and [CHANGELOG](../../../../CHANGELOG.md).

## Entry gate

[13](13_closeout.md) has its closeout report, and the owner has given an
explicit release instruction in the session. Without that instruction, stop
after block 4 and leave the tree releasable but untagged. Never retag or move
`v1.0.0`.

## Small blocks

1. **Compatibility.** Compare the public headers, CMake package and console
   protocol with `v1.0.0` (`git diff v1.0.0 -- include/ CMakeLists.txt
   library.json`). Classify every change as an addition, a behavior change or a
   break. Additions and documented behavior changes give 1.1.0. A break goes
   to the owner with the list; the owner chooses 2.0.0 or a fix.
2. **Version.** Set `library.json`, run `python scripts/generate_version.py
   sync`, and update the current version references (`find_package(...
   1.0.0 EXACT ...)` in README, the ZIP name in
   [verification](../../../verification.md), consumer tests). Old evidence keeps
   its recorded versions.
3. **Scope record.** Write `docs/releases/<version>.md` in the 1.0.0 layout:
   per feature, implementation and hardware evidence separately, with report
   links; the named native gaps; stored PT signed or non-negative as
   measured; the Lichuan profiles as software only; real switches, loads,
   electrical timing, calibrated shaft measurement and S2 as not qualified.
4. **Changelog and pointers.** Move Unreleased into a dated version section.
   Update the AGENTS current-scope paragraph, README release text, the
   [documentation index](../../../README.md), [roadmap](../../../roadmap.md) and
   [backlog](../../../backlog.md).
5. **Verification.** Full verification (`python scripts/verify.py --mode
   full`), the core ZIP and its SHA-256 from `summary.json`, Doxygen without
   errors, and exact-commit CI green on all four jobs. Flash the release commit
   and run wired bench 01's short regression, prompt 20's M2 refusal check and
   `baseline-compare`; record the image hash.
6. **Tag.** Only with the owner's instruction and after block 5: create the
   annotated `v<version>` tag on the pushed release commit, push it and check
   its CI run. A GitHub Release with the core ZIP is a separate owner action.

## Acceptance

The release commit, tag, CI runs, ZIP hash and bench image are recorded in
`docs/reports/DATE_release_<version>.md`. The scope record claims nothing
that a report does not show. If the gate or a check is not met, the report
says which and the tag is not created.
