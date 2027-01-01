# Group A — confirmed lessons, run 53214111349

Benchmark commit `b88d79cc1eb40dc173a292011d8ef1e0ac5d8e03`; [Actions run](https://github.com/phuk-prog/drivemate-app/actions/runs/53214111349). All three emulator workers and report job succeeded. All 3 workers recorded identical APK SHA-256 `6bd351c63059f360e6f17e8b2d56a2212501f62f741daa360c77185ce5fed7d3`. Each started at a stationary coordinate; their event logs contain zero Drive screen transitions, and the worker manifests report zero journeys. No earlier benchmark observations were used.

## Outcome and adaptive execution

14/14 targets measured: 2 PASS, 12 FAIL, 0 NOT MEASURABLE. 49 target observations: 38 failures, 10 passes, 1 missing observation; 18 adaptive decisions, including 11 additional case repetitions and 7 bounded stop decisions after confirmed failures. The missing first theme attempt was retained; the subsequent three actual style changes all passed. The strict aggregate status retains any valid observed miss. These are sample-scope emulator findings, not real device or fleet statistical estimates.

Raw artifacts: [lifecycle](https://github.com/phuk-prog/drivemate-app/actions/runs/53214111349/artifacts/18430684792), [UI](https://github.com/phuk-prog/drivemate-app/actions/runs/53214111349/artifacts/18431029074), [search](https://github.com/phuk-prog/drivemate-app/actions/runs/53214111349/artifacts/18431951895), [consolidated](https://github.com/phuk-prog/drivemate-app/actions/runs/53214111349/artifacts/18432191074). Full per-attempt evidence in `samples.json`; adaptive decisions in `learning.json`.

## Confirmed findings and next-measurement rules

| Confirmed symptom | Evidence / established mechanism | Next targeted measurement or prevention rule |
|---|---|---|
| First visible search result over 100 ms every time | 195.491–389.112 ms, four observations. Current SearchScreen.kt invokes delay(120) before lookup for a matching new query; this alone exceeds the threshold before search and rendering. | Retain input-to-first-visible measurement; split debounce, search compute, composition and Window frame stages. Do not exclude the debounce from user-facing score. |
| Search state lost on Activity recreation | Three recreation events produced Home instead of the previously verified Search screen/query. MainWindow creates MainState with remember; MainState defaults to Home and SearchScreen stores text with remember. | Keep a restoration assertion on both screen and query; record loss as failure regardless of elapsed time. Separately exercise retained task and process death in future recovery group. |
| First search-to-route invocation exceptionally slow | 51,309.502 ms total; pick-to-preview-ready 51,095.707 ms; ready-to-map callback 213.795 ms. Subsequent totals 3,821.279, 1,210.767, 925.146 ms. The root cause within route preparation is not yet established. | Group B should measure cold versus warm planner, core opening/data readiness, planner calls and result decoding, while Group A keeps end-to-end first/repeat samples. Never discard cold samples. |
| Slow open Settings and button response | 953.100–1,722.604 ms from action to Compose screen-state; Window frame association missing. The lower bounds alone exceed 100 ms and 30 ms. | Retain conclusive lower-bound failures; improve the Window-frame association for exact end-to-end measurements. Avoid using UI dump latency as the app timing. |
| Theme stimulus initially no-op | First action was missing a changed renderer frame; subsequent observed Night→Day, Day→Night, Night→Day passed in 180.473–211.325 ms. | Preflight actual rendered map look, choose opposite visible look when automatic theme already resolves to desired setting. Never treat unchanged theme as a successful switch. |
| Cold/warm initial display misses and hot/resume intermittent misses | Three observations per lifecycle target; hot and resume each passed once but failed twice. | Keep cold/warm/hot separate and preserve all timing distributions. Investigate startup trace phases and retained-task timing without combining cold/warm cases. |
| Route overview inconsistent | 54.426, 331.385 and 298.507 ms GL draw callbacks. | Measure cold/repeat overview, isolate map tile/geometry and GL frame completion, distinguish renderer callback from physical presentation. |

These are measurement-design rules and findings, not application fixes. No production source change or second benchmark run has been made. Unproven causes remain unproven.
