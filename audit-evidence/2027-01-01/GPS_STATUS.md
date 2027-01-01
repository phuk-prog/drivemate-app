# Stage 05.01 — GitHub before/after run 53138701558

Source audit workflow: 7395a21a6e64942d85de2c9dcc457cc24c153199
[GitHub run](https://github.com/phuk-prog/drivemate-app/actions/runs/53138701558), [GPS job](https://github.com/phuk-prog/drivemate-app/actions/runs/53138701558/job/164551328814), artifact 18400469367.

Downloaded exact-run artifact ZIP; verified before/after revision IDs, identical 31 case IDs and all five improvements with no regressions or remaining failures. Seven original artifact files preserved here under run-prefixed names. This verifies native synthetic checks on GitHub only. Experimental code remains on separate branch; broader product navigation and GNSS recovery/field validation not completed.

| Measure | Known simulated truth | Original | Candidate |
|---|---:|---:|---:|
| Single corrupt fix: estimated speed (m/s) | 10 | 77.6296187843 | 10.0000004815 |
| Single corrupt fix: next position error (m) | 0 | 133.640409577 | 0.0000542448081546 |
| Double corrupt fix: estimated speed (m/s) | 10 | 79.9376 | 10 |
| Double corrupt fix: position error (m) | 0 | 134.857 | 0.0000542448 |
| Good sample after corruption: estimated speed (m/s) | 10 | 7.69236 | 10 |

Near-zero position error is agreement with the ideal synthetic trace, not achievable real-world GPS accuracy. Preserve baseline failures. This does not prove that the experimental guard is appropriate for all real receivers/roads; do not imply release readiness. Stage 05.01 finding F-05.01-0001 / DM-GPS-001 has reproducible before/after evidence. 
