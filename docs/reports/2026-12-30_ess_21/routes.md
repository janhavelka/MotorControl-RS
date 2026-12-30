# Stage 21 simulated cases

The [software record](software.json) identifies the two images. See the [Arduino runs](arduino_simulations.json) and [IDF runs](idf_simulations.json).
Every result below is synthetic. A PASS means the selected offline procedure passed at least once. A FAIL has no passing observation. REFUSED means preparation failed for the stated reason.
Counts show failed steps including deliberate faults. Unreached steps remain in the individual reports. Aggregate H9 and K1 require all their parts. A blank hold column grants no permission. Apply all fixture and measurement gates.

| Selector | Arduino | IDF | Failed steps Arduino / IDF | Refusal or additional fixture hold |
| --- | --- | --- | --- | --- |
| `ESS/02/forward/absolute-negative` | PASS | PASS | 0 / 0 |  |
| `ESS/02/forward/absolute-positive` | PASS | PASS | 0 / 0 |  |
| `ESS/02/forward/relative-negative` | PASS | PASS | 0 / 0 |  |
| `ESS/02/forward/relative-positive` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-fast/absolute-negative` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-fast/absolute-positive` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-fast/relative-negative` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-fast/relative-positive` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-normal/absolute-negative` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-normal/absolute-positive` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-normal/relative-negative` | PASS | PASS | 0 / 0 |  |
| `ESS/02/stop-normal/relative-positive` | PASS | PASS | 0 / 0 |  |
| `ESS/15/active-pair` | PASS | PASS | 1 / 1 |  |
| `ESS/B01/1` | PASS | PASS | 0 / 0 |  |
| `ESS/B01/2` | PASS | PASS | 0 / 0 |  |
| `ESS/B01/4` | PASS | PASS | 0 / 0 |  |
| `ESS/standstill/1` | PASS | PASS | 0 / 0 |  |
| `ESS/standstill/2` | PASS | PASS | 0 / 0 |  |
| `ESS/standstill/4` | PASS | PASS | 0 / 0 |  |
| `ESS/stop-check/1` | PASS | PASS | 0 / 0 |  |
| `ESS/stop-check/2` | PASS | PASS | 0 / 0 |  |
| `ESS/stop-check/4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb01/B05` | PASS | PASS | 0 / 0 |  |
| `ESS/wb01/B08` | REFUSED | REFUSED | 0 / 0 | Staged 100/2000-step group trial needs a verified inverse on each original member. The wired 19 absolute plans do not establish that return. |
| `ESS/wb01/B08v` | REFUSED | REFUSED | 0 / 0 | Historical equal-profile substitution only. Preserve the three first-sample failures. The 5000-step observation cannot qualify staged B08. |
| `ESS/wb03/S04` | PASS | PASS | 0 / 0 |  |
| `ESS/wb03/S05` | PASS | PASS | 0 / 0 |  |
| `ESS/wb03/S06` | PASS | PASS | 0 / 0 |  |
| `ESS/wb03/S07` | PASS | PASS | 0 / 0 |  |
| `ESS/wb03/S08` | PASS | PASS | 0 / 0 |  |
| `ESS/wb03/S10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb03/S12` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H01` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H02` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H04` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H05` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H06` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H08` | PASS | PASS | 0 / 0 |  |
| `ESS/wb04/H09` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-1-filter-0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-1-filter-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-1-filter-10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-1-filter-100` | REFUSED | REFUSED | 0 / 0 | Wired 05 N01 dropped filter 100. The checked setter rejects it. |
| `ESS/wb05/F01/member-1-filter-20` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-1-filter-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-1-filter-50` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-100` | REFUSED | REFUSED | 0 / 0 | Wired 05 N01 dropped filter 100. The checked setter rejects it. |
| `ESS/wb05/F01/member-2-filter-20` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-2-filter-50` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-100` | REFUSED | REFUSED | 0 / 0 | Wired 05 N01 dropped filter 100. The checked setter rejects it. |
| `ESS/wb05/F01/member-4-filter-20` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F01/member-4-filter-50` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F02` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F02/member-2-filter-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F02/member-4-filter-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/F04` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/M01` | PASS | PASS | 0 / 0 |  |
| `ESS/wb05/M05` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O7h` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb06/O9` | REFUSED | REFUSED | 0 / 0 | Err5 silence requires recovery. The original selected profile is unavailable for restoration. |
| `ESS/wb07/G1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/G1/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/G1/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/G2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/G2/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R1/function-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R1s` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R1s/function-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R2a` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R2a/function-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R2b` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R2b/function-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R2d` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R2d/function-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/R3/function-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S1/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S1/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S2/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S2/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S3/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S3/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S4/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S5/function-4` | FAIL | FAIL | 1 / 1 | release refusal reason not reproduced |
| `ESS/wb07/S5/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S5/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S6/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S6/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S7/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S8/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S8/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S9/function-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb07/S9/function-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A11` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A11e` | REFUSED | REFUSED | 0 / 0 | Stage 12 needs switch time, position and following error at the switch. The reference console lacks that observation. Keep the two +100 failures. |
| `ESS/wb09/A12` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A13` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A3n` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A5` | FAIL | FAIL | 1 / 1 | report-only observation |
| `ESS/wb09/A6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A6d` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/A9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/B1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/B1p` | FAIL | FAIL | 1 / 1 | missing spacing evidence |
| `ESS/wb09/B2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/B2d` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/B3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/E1` | REFUSED | REFUSED | 0 / 0 | Serial endpoint switches members without restoring the individual profile on each member. |
| `ESS/wb09/E1S` | REFUSED | REFUSED | 0 / 0 | Wired 19 E1 requires a separate short enable-wait measurement image. |
| `ESS/wb09/I1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/I1R` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/I2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/I3` | FAIL | FAIL | 1 / 1 | missing RUNNING observation |
| `ESS/wb09/I3K` | FAIL | FAIL | 1 / 1 | missing original stopped observation |
| `ESS/wb09/I3N` | FAIL | FAIL | 1 / 1 | missed race |
| `ESS/wb09/I4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb09/R` | REFUSED | REFUSED | 0 / 0 | No verified selected-to-group inverse. Do not reselect after a pending write. |
| `ESS/wb09/Z` | PASS | PASS | 0 / 0 |  |
| `ESS/wb10/E1` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/E2` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/E2R` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/E3N` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/E3P` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/E3X` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/P1` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/P2` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/P3` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/P3D` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/P4` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb10/R10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb10/RB` | REFUSED | REFUSED | 0 / 0 | Historical experiment or recovery record. Its experimental image route was withdrawn. |
| `ESS/wb11/L1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L1/member-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L1/member-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L3/member-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L3/member-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L4` | REFUSED | REFUSED | 0 / 0 | bench_limits.prior_l1 admits drive 4 mode 1 only for S4 after three verified L1 trials. |
| `ESS/wb11/L5a` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L5b` | REFUSED | REFUSED | 0 / 0 | Function-7 input/start conflict. |
| `ESS/wb11/L6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/L9` | REFUSED | REFUSED | 0 / 0 | Plan-only by stage 05. |
| `ESS/wb11/S1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S4/member-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S4/member-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S4/mode-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S5` | REFUSED | REFUSED | 0 / 0 | Active soft-limit incompatibility. |
| `ESS/wb11/S6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb11/S7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H0/methods-19` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H1/methods-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H1/methods-17` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H1/methods-18` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H1/methods-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H10` | REFUSED | REFUSED | 0 / 0 | No proved function-11 trigger, dead-man and independent stop route. |
| `ESS/wb12/H12` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H12/methods-24` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H13` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H13/methods-24` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H2/methods-19` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H2/methods-20` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H2/methods-21` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H2/methods-22` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H3/methods-3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H3/methods-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H3/methods-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H3/methods-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-23` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-24` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-25` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-26` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H4/methods-9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-11` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-12` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-13` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-14` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-27` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-28` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-29` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H5/methods-30` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H6/methods-20` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H7/methods-24` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-11` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H8/choices-9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-10` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-11` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/H9/choices-9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/L8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb12/L8/methods-20` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/B1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/G1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P10` | REFUSED | REFUSED | 0 / 0 | Plan-only pending same-drive return and renewed group admission. |
| `ESS/wb13+21/P11` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P12` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P2` | REFUSED | REFUSED | 0 / 0 | Historical only. Absolute PT refuses. Keep P2r as the refusal trial. |
| `ESS/wb13+21/P2r` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P3s` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P4` | PASS | PASS | 0 / 0 | offline PT comparison only |
| `ESS/wb13+21/P5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P6` | PASS | PASS | 0 / 0 | offline PT comparison only |
| `ESS/wb13+21/P7` | PASS | PASS | 0 / 0 | offline PT comparison only |
| `ESS/wb13+21/P8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/P9` | REFUSED | REFUSED | 0 / 0 | Plan-only pending same-drive return and renewed group admission. |
| `ESS/wb13+21/P9s` | REFUSED | REFUSED | 0 / 0 | Plan-only pending same-drive return and renewed group admission. |
| `ESS/wb13+21/W0a` | REFUSED | REFUSED | 0 / 0 | Historical experimental image only. |
| `ESS/wb13+21/W0b` | PASS | PASS | 0 / 0 |  |
| `ESS/wb13+21/W0c` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/C1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/C2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/C3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/C4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/C5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/G2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J0b` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J0c` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J3n` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/J4` | REFUSED | REFUSED | 0 / 0 | a second bench ON during a JOG run needs an interlock row for a running input-started member |
| `ESS/wb14/PV1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/PV2` | REFUSED | REFUSED | 0 / 0 | a PIN change during a held run needs an interlock row for a running member's selector |
| `ESS/wb14/PV3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/PV3n` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/PV4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/PV5` | REFUSED | REFUSED | 0 / 0 | Input assignment conflict. Preserve the refusal. |
| `ESS/wb14/PV6` | PASS | PASS | 1 / 1 |  |
| `ESS/wb14/R1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/R2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/R3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/R4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/R5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/R6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb14/V1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/B` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T10` | REFUSED | REFUSED | 0 / 0 | needs T11 (open-loop maximum under algorithm 1) |
| `ESS/wb15/T11` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T12` | REFUSED | REFUSED | 0 / 0 | First FAIL remains. No retry to infer activation or setting effect. |
| `ESS/wb15/T13` | REFUSED | REFUSED | 0 / 0 | Stage 08 bars repeating the earlier collision write. Preserve raw 0/0. |
| `ESS/wb15/T14` | REFUSED | REFUSED | 0 / 0 | D8 experiment-read measured 200/50 on 4 December. No ordinary access or alias established |
| `ESS/wb15/T2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T6` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T7` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T8` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/T9` | PASS | PASS | 0 / 0 |  |
| `ESS/wb15/start-speed` | PASS | PASS | 0 / 0 |  |
| `ESS/wb16/A1` | REFUSED | REFUSED | 0 / 0 | No pinned drive 4 return and renewed position evidence after Err5 and alarm clear. |
| `ESS/wb16/A2` | REFUSED | REFUSED | 0 / 0 | Err5 silence loses the selected motion profile. No confirmed same-binding return after recovery. |
| `ESS/wb16/A3` | REFUSED | REFUSED | 0 / 0 | Requires A1 latched on the same drive, including its qualified return. |
| `ESS/wb16/A4` | REFUSED | REFUSED | 0 / 0 | The inverted Y0 trial requires the same qualified alarm return as A1. |
| `ESS/wb16/A5` | PASS | PASS | 0 / 0 |  |
| `ESS/wb16/F1` | REFUSED | REFUSED | 0 / 0 | Stage 02 retains the 50000 increment/s ceiling. No separate boundary or creep observation. |
| `ESS/wb16/F2` | REFUSED | REFUSED | 0 / 0 | Part of F1 only. No independent trial. |
| `ESS/wb16/F3` | REFUSED | REFUSED | 0 / 0 | Stage 02 retains the 50000 increment/s ceiling. No separate boundary or creep observation. |
| `ESS/wb16/F4` | REFUSED | REFUSED | 0 / 0 | deferred: cable pull requires hands-on work |
| `ESS/wb16/G1` | REFUSED | REFUSED | 0 / 0 | The conflict clear needs motion 28. The stopped Err5 interlock rejects its RUNNING bit. |
| `ESS/wb16/N1` | REFUSED | REFUSED | 0 / 0 | Err1 needs a phase fault; Err2 exceeds the 24 V input and 36 V TVS ratings; Err3 needs lowering the shared supply that also feeds the board and inputs |
| `ESS/wb16/R1` | REFUSED | REFUSED | 0 / 0 | deferred: R1 requires --owner-present for possible HW-01 restart |
| `ESS/wb16/R2` | REFUSED | REFUSED | 0 / 0 | Stage 02 retains the 50000 increment/s ceiling. No separate boundary or creep observation. |
| `ESS/wb16/R3` | REFUSED | REFUSED | 0 / 0 | deferred: R3 requires --owner-present for possible loss of RAM settings |
| `ESS/wb17/C1` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/C2` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/D1` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/D2` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/F1` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/F2` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/P0` | REFUSED | REFUSED | 0 / 0 | Needs the owner to disconnect the correct combined plug and witness the return. |
| `ESS/wb17/P2` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/P3` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/P4a` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/P4b` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/P4c` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/P5` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/S0` | PASS | PASS | 0 / 0 |  |
| `ESS/wb17/S1` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/S2` | REFUSED | REFUSED | 0 / 0 | Requires controlled restart, saved baseline or proved return to the original endpoint. |
| `ESS/wb17/S3` | REFUSED | REFUSED | 0 / 0 | Requires the post-change endpoint and saved settings. D1 alone cannot prove persistence. |
| `ESS/wb18/G1` | REFUSED | REFUSED | 0 / 0 | Moving reset or flash would lose the binding and independent stop. See stage 10. |
| `ESS/wb18/G2` | REFUSED | REFUSED | 0 / 0 | Moving reset or flash would lose the binding and independent stop. See stage 10. |
| `ESS/wb18/H1` | REFUSED | REFUSED | 0 / 0 | Drive 4 return needs independent evidence. A deliberate host stall cannot pass qualification. |
| `ESS/wb18/H2` | REFUSED | REFUSED | 0 / 0 | No independent stop owner survives a killed harness on this fixture. |
| `ESS/wb18/L1` | REFUSED | REFUSED | 0 / 0 | Hands-on cable pull deferred. No controlled link break on this fixture. |
| `ESS/wb18/L2` | REFUSED | REFUSED | 0 / 0 | Hands-on cable pull deferred. No controlled link break on this fixture. |
| `ESS/wb18/L3` | REFUSED | REFUSED | 0 / 0 | Hands-on cable pull deferred. No controlled link break on this fixture. |
| `ESS/wb18/L4` | REFUSED | REFUSED | 0 / 0 | Hands-on cable pull deferred. No controlled link break on this fixture. |
| `ESS/wb18/PR` | REFUSED | REFUSED | 0 / 0 | Historical baseline repair cannot replace the original member snapshots. |
| `ESS/wb18/R0` | REFUSED | REFUSED | 0 / 0 | The withdrawn commissioning image and drive 4 return require new evidence. |
| `ESS/wb18/RV` | PASS | PASS | 0 / 0 |  |
| `ESS/wb18/U1` | REFUSED | REFUSED | 0 / 0 | Hands-on cable pull deferred. No controlled link break on this fixture. |
| `ESS/wb18/W1` | REFUSED | REFUSED | 0 / 0 | Moving reset or flash would lose the binding and independent stop. See stage 10. |
| `ESS/wb18/W2` | REFUSED | REFUSED | 0 / 0 | Moving reset or flash would lose the binding and independent stop. See stage 10. |
| `ESS/wb18/W3` | REFUSED | REFUSED | 0 / 0 | Controller reset needs separate admission after the three-drive interlock. |
| `ESS/wb19/D1` | PASS | PASS | 7 / 7 |  |
| `ESS/wb19/D2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/D3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/G1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/G2` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/G3` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/G4` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/R1` | PASS | PASS | 0 / 0 |  |
| `ESS/wb19/broadcast` | REFUSED | REFUSED | 0 / 0 | Broadcast remains NO-GO. Responder and per-drive stop are unproved. |
| `ESS/wb20/group_absolute_sequential` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/group_absolute_staged` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/group_relative_sequential` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/group_relative_staged` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/group_stop_armed` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/group_stop_fast` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/group_stop_normal` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/interrupt` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/pt_trigger` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/start_absolute` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/start_group` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/start_relative` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/stop_input` | PASS | PASS | 0 / 0 |  |
| `ESS/wb20/velocity` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/K1` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/K2/extended` | PASS | PASS | 0 / 0 | stress cannot reinstall drive 4 word 30 minimum and activation evidence |
| `ESS/workload/K2/standard` | PASS | PASS | 1 / 1 | stress cannot reinstall drive 4 word 30 minimum and activation evidence |
| `ESS/workload/control/group_absolute_sequential` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/group_absolute_staged` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/group_relative_sequential` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/group_relative_staged` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/group_stop_armed` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/group_stop_fast` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/group_stop_normal` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/interrupt` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/pt_trigger` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/start_absolute` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/start_group` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/start_relative` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/stop_input` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/control/velocity` | PASS | PASS | 0 / 0 |  |
| `ESS/workload/smoke` | PASS | PASS | 0 / 0 |  |
| `LC57BK/12A/Q1` | PASS | PASS | 0 / 0 |  |
| `LC57BK/12A/Q10` | REFUSED | REFUSED | 0 / 0 | No torque and command interlocks for enable-affecting reset. |
| `LC57BK/12A/Q11` | REFUSED | REFUSED | 0 / 0 | Requires real switches or qualified index and a bounded method plan. |
| `LC57BK/12A/Q12` | REFUSED | REFUSED | 0 / 0 | No controlled restart. PA_049 and hole 0x0031 remain excluded. |
| `LC57BK/12A/Q2` | PASS | PASS | 1 / 1 |  |
| `LC57BK/12A/Q3` | REFUSED | REFUSED | 0 / 0 | No owned finite slot, bounded move and independent stop on this read-only fixture. |
| `LC57BK/12A/Q4` | REFUSED | REFUSED | 0 / 0 | Requires RC hardware and independent shaft measurement. |
| `LC57BK/12A/Q5` | REFUSED | REFUSED | 0 / 0 | No measured shaft scale, finite displacement bound or setting activation evidence. |
| `LC57BK/12A/Q6` | PASS | PASS | 0 / 0 |  |
| `LC57BK/12A/Q7` | REFUSED | REFUSED | 0 / 0 | No qualified relative basis, finite rearm or switch fixture. |
| `LC57BK/12A/Q8` | REFUSED | REFUSED | 0 / 0 | Negative native encoding remains unresolved. Test host rejection only. |
| `LC57BK/12A/Q9` | REFUSED | REFUSED | 0 / 0 | No bounded position move, qualified pause or independent stop observation. |
| `LC57BK/12B/1` | PASS | PASS | 0 / 0 |  |
| `LC57BK/12B/2` | PASS | PASS | 1 / 1 |  |
| `LC57BK/12B/3` | REFUSED | REFUSED | 0 / 0 | No authorized slot, command, stop and restoration fixture for finite moves. |
| `LC57BK/12B/4` | REFUSED | REFUSED | 0 / 0 | Requires separate loop hardware, encoder and independent shaft measurement. |
| `LC57BK/12B/5` | REFUSED | REFUSED | 0 / 0 | No switch, brake, controlled restart or bounded fault fixture. |
| `LC57BK/12B/6` | REFUSED | REFUSED | 0 / 0 | Failure follow-up needs a new verified candidate and separate admission. No automatic replay. |
| `TL57/12/3` | PASS | PASS | 0 / 0 |  |
| `TL57/12/4` | PASS | PASS | 1 / 1 |  |
| `TL57/12/5` | REFUSED | REFUSED | 0 / 0 | No switch, load, restart, instrumented timing or separately authorized stress fixture. |
| `TL57/12/6` | REFUSED | REFUSED | 0 / 0 | Failure follow-up needs a new verified candidate and separate admission. No automatic replay. |
