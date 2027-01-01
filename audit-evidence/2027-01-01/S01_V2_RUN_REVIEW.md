# S01 v2 qualification — first consolidated run

[Run 53147172184](https://github.com/phuk-prog/drivemate-app/actions/runs/53147172184) completed with two failed startup benchmark jobs. S01 remains ACTIVE; S02–S09 LOCKED. Original bootstrap and historical launch observations remain evidence. All five emulator jobs reused the same pinned debug APK; no production change or performance improvement is attributable to this rerun.

## Results against the target

All values are Android am start -W TotalTime launch proxies in a disposable offline emulator, not full ready/usable map time, physical-device or field latency. Valid samples per mode/API must total 20. A partial percentile does not qualify a target.

| Startup metric | Required p95 | API 34 actual | API 36 actual |
|---|---:|---|---|
| First-run cold | 3000 ms | 11567 ms partial, 19/20 valid, BLOCKED | 5039 ms, 20/20, FAIL |
| Configured cold | 3000 ms | 2755 ms, 20/20, PASS | 2229 ms, 20/20, PASS |
| Configured warm | 1500 ms | 0/20 valid, BLOCKED | 0/20 valid, BLOCKED |
| Configured hot | 800 ms | 286 ms, 20/20, PASS (400 ms stretch achieved) | 367 ms, 20/20, PASS (400 ms stretch achieved) |

The warm benchmark's recreation precondition yielded HOT or missing classification, not WARM. It is a harness block, not evidence of slow actual warm-start. API34 first-run iteration lacked a verified stopped process; diagnose without suppressing failed sample or outlier. The API36 fully measured first-run cohort missed its gate; investigate product/runner startup and optimize only with controlled evidence.

- GitHub gate/foundation jobs: 59/59 host checks passed (28 stage/target gate; 7 scope, 14 oracle, 3 comparison, 7 startup parser). Scope ledger passed with zero unclassified.
- Permission API34: 8/8 required PASS. Both prompts and denial handled.
- Location API36: 6/6 required PASS. Injection acknowledgement, not actual in-app GPS consumption or road matching.
- Display API36: 5/5 required PASS; separate visual-quality review remains in S06.
- Detailed per-iteration raw data plus each successful smoke case and artifact provenance: [run evidence](run-53147172184-s01-target-results.json).

## Incidental opportunities and follow-up

The [shared improvement register](../../audit-control/improvement-register.json) captures S01 required startup findings I-S01-001 through 003, S06 display and route-preview investigation, and S07 first-run permission-experience opportunity. Distinguish confirmed misses, invalid harness measurements, and proposals not yet inspected. No separate product stage is run out of order. Unresolved S01 targets and the new review gate prevent closure.
