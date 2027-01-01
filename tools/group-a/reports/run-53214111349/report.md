# DriveMate Group A — adaptive parallel Android benchmark

**PASS 2 · FAIL 12 · NOT MEASURABLE 0**

14 Group A targets; 122-item master unchanged. 3/3 worker manifests received; zero navigation starts intended. No prior results used. The instrumented debug APK is measured only in the specified emulator configuration.
Fresh adaptive decisions: 18. All initial, extra, failure and missing observations are retained. Any observed target miss fails the target; otherwise at least two valid passing observations are required for PASS. No statistical population inference. Missing evidence is never treated as a pass.

| ID | Target | Threshold | Result | Attempts | Worst observed ms | Median ms | Observations |
|---|---|---|---|---:|---:|---:|---|
| 1.01 | Cold start first frame | <=800 ms | FAIL | 3 | 3130.000 | 2650.000 | cold-1: 3130.000 ms; cold-2: 2650.000 ms; cold-3: 2036.000 ms |
| 1.02 | Cold start interactive | <=1200 ms | FAIL | 3 | 4086.052 | 3387.671 | cold-1: 4086.052 ms; cold-2: 3387.671 ms; cold-3: 2691.963 ms |
| 1.03 | Warm start | <=300 ms | FAIL | 3 | 1497.000 | 1497.000 | warm-1: 1497.000 ms; warm-2: 1497.000 ms; warm-3: 1343.000 ms |
| 1.04 | Hot start | <=150 ms | FAIL | 3 | 163.000 | 162.000 | hot-1: 163.000 ms; hot-2: 104.000 ms; hot-3: 162.000 ms |
| 1.05 | Resume | <=200 ms | FAIL | 3 | 244.440 | 216.191 | hot-1: 244.440 ms; hot-2: 183.991 ms; hot-3: 216.191 ms |
| 1.06 | Button response | <=30 ms | FAIL | 6 | 1722.604 | 890.962 | search-open-1: 688.103 ms; search-open-2: 828.824 ms; search-open-3: 196.435 ms; settings-open-1: 1325.554 ms; settings-open-2: 953.100 ms; settings-open-3: 1722.604 ms |
| 1.07 | Open search | <=100 ms | FAIL | 3 | 828.824 | 688.103 | search-open-1: 688.103 ms; search-open-2: 828.824 ms; search-open-3: 196.435 ms |
| 1.08 | Open settings | <=100 ms | FAIL | 3 | 1722.604 | 1325.554 | settings-open-1: 1325.554 ms; settings-open-2: 953.100 ms; settings-open-3: 1722.604 ms |
| 1.09 | Route overview | <=200 ms | FAIL | 3 | 331.385 | 298.507 | overview-1: 54.426 ms; overview-2: 331.385 ms; overview-3: 298.507 ms |
| 1.10 | Map style switch | <=300 ms | PASS | 4 | 211.325 | 182.849 | style-1: NOT MEASURABLE; style-2: 180.473 ms; style-3: 182.849 ms; style-4: 211.325 ms |
| 1.11 | State restoration | <=500 ms | FAIL | 3 | 91.406 | 83.935 | restore-1: 83.935 ms; restore-2: 91.406 ms; restore-3: 52.043 ms |
| 8.01 | Search first result | <=100 ms | FAIL | 4 | 389.112 | 296.807 | search-1: 389.112 ms; search-2: 339.607 ms; search-3: 254.007 ms; search-4: 195.491 ms |
| 8.02 | Search full results | <=400 ms | PASS | 4 | 312.265 | 185.683 | search-1: 312.265 ms; search-2: 204.991 ms; search-3: 166.375 ms; search-4: 153.821 ms |
| 8.08 | Search to route | <=700 ms | FAIL | 4 | 51309.502 | 2516.023 | search-1: 51309.502 ms; search-2: 3821.279 ms; search-3: 1210.767 ms; search-4: 925.146 ms |

## Evidence and adaptive decisions

- **1.01:** cold-1: cold-cold-1-launch.txt: Android COLD TotalTime (initial display) | cold-2: cold-cold-2-launch.txt: Android COLD TotalTime (initial display) | cold-3: cold-cold-3-launch.txt: Android COLD TotalTime (initial display)
- **1.02:** cold-1: cold-cold-1-launch.txt; ready Home Window frame at 58629503738; focus at 58696052263; launch shell clock has ~10 ms resolution; interactive readiness requires routing data and location permission | cold-2: cold-cold-2-launch.txt; ready Home Window frame at 66224927609; focus at 66297671425; launch shell clock has ~10 ms resolution; interactive readiness requires routing data and location permission | cold-3: cold-cold-3-launch.txt; ready Home Window frame at 72583277308; focus at 72641962785; launch shell clock has ~10 ms resolution; interactive readiness requires routing data and location permission
- **1.03:** warm-1: warm-warm-1-launch.txt: Android WARM TotalTime, retained PID and new Activity | warm-2: warm-warm-2-launch.txt: Android WARM TotalTime, retained PID and new Activity | warm-3: warm-warm-3-launch.txt: Android WARM TotalTime, retained PID and new Activity
- **1.04:** hot-1: hot-hot-1-launch.txt: same live Activity and PID; Android HOT TotalTime | hot-2: hot-hot-2-launch.txt: same live Activity and PID; Android HOT TotalTime | hot-3: hot-hot-3-launch.txt: same live Activity and PID; Android HOT TotalTime
- **1.05:** hot-1: hot-hot-1-launch.txt: background-to-interactive same task, window focus and completed Window frame | hot-2: hot-hot-2-launch.txt: background-to-interactive same task, window focus and completed Window frame | hot-3: hot-hot-3-launch.txt: background-to-interactive same task, window focus and completed Window frame
- **1.06:** search-open-1: ui_action Search at 106125616473 → matching completed Window frame 106813719624; clickable enabled actual UI control | search-open-2: ui_action Search at 120918363572 → matching completed Window frame 121747187099; clickable enabled actual UI control | search-open-3: ui_action Search at 135507395233 → matching completed Window frame 135703829752; clickable enabled actual UI control | settings-open-1: Action callback → Compose screen-state lower bound; completed Window frame missing | settings-open-2: Action callback → Compose screen-state lower bound; completed Window frame missing | settings-open-3: Action callback → Compose screen-state lower bound; completed Window frame missing
- **1.07:** search-open-1: ui_action Search at 106125616473 → matching completed Window frame 106813719624; clickable enabled actual UI control | search-open-2: ui_action Search at 120918363572 → matching completed Window frame 121747187099; clickable enabled actual UI control | search-open-3: ui_action Search at 135507395233 → matching completed Window frame 135703829752; clickable enabled actual UI control
- **1.08:** settings-open-1: Action callback → Compose screen-state lower bound; completed Window frame missing | settings-open-2: Action callback → Compose screen-state lower bound; completed Window frame missing | settings-open-3: Action callback → Compose screen-state lower bound; completed Window frame missing
- **1.09:** overview-1: Native map overview request at 226428859603 → completed GL draw/overlay callback at 226483285950; not physical display fence | overview-2: Native map overview request at 236691456464 → completed GL draw/overlay callback at 237022841935; not physical display fence | overview-3: Native map overview request at 247074453890 → completed GL draw/overlay callback at 247372961091; not physical display fence
- **1.10:** style-1: No confirmed changed renderer style frame after actual theme setting action | style-2: Benchmark receiver requests actual setting change Night → Day; application settings and renderer path to GL draw completion | style-3: Benchmark receiver requests actual setting change Day → Night; application settings and renderer path to GL draw completion | style-4: Benchmark receiver requests actual setting change Night → Day; application settings and renderer path to GL draw completion
- **1.11:** restore-1: Activity recreation produced Home instead of prior Search screen; query not retained | restore-2: Activity recreation produced Home instead of prior Search screen; query not retained | restore-3: Activity recreation produced Home instead of prior Search screen; query not retained
- **8.01:** search-1: Final query 'Milton Keynes' → matching result list Window frame; app publishes all local results together | search-2: Final query 'Bletchley' → matching result list Window frame; app publishes all local results together | search-3: Final query 'Milton Keynes' → matching result list Window frame; app publishes all local results together | search-4: Final query 'Bletchley' → matching result list Window frame; app publishes all local results together
- **8.02:** search-1: Final query 'Milton Keynes' → publication of entire offline result list, count 25; includes actual debounce; no online provider configured | search-2: Final query 'Bletchley' → publication of entire offline result list, count 25; includes actual debounce; no online provider configured | search-3: Final query 'Milton Keynes' → publication of entire offline result list, count 25; includes actual debounce; no online provider configured | search-4: Final query 'Bletchley' → publication of entire offline result list, count 25; includes actual debounce; no online provider configured
- **8.08:** search-1: Selected Milton Keynes at 94443341303 → successful preview state 145539048305 → rendered route callback 145752842884; enabled GO validated (never tapped) | search-2: Selected Bletchley at 165361825525 → successful preview state 168640552714 → rendered route callback 169183104441; enabled GO validated (never tapped) | search-3: Selected Milton Keynes at 186734921674 → successful preview state 187520368574 → rendered route callback 187945688360; enabled GO validated (never tapped) | search-4: Selected Bletchley at 203020207958 → successful preview state 203171685594 → rendered route callback 203945353489; enabled GO validated (never tapped)

## Learning for the next run

- lifecycle/cold: targeted additional sample; failure, missing proof, or within 20% of target.
- lifecycle/cold: stop after confirmed failure evidence; bounded stop rule.
- lifecycle/warm: targeted additional sample; failure, missing proof, or within 20% of target.
- lifecycle/warm: stop after confirmed failure evidence; bounded stop rule.
- lifecycle/hot: targeted additional sample; failure, missing proof, or within 20% of target.
- lifecycle/hot: stop after confirmed failure evidence; bounded stop rule.
- lifecycle/restore: targeted additional sample; failure, missing proof, or within 20% of target.
- lifecycle/restore: stop after confirmed failure evidence; bounded stop rule.
- ui/search-open: targeted additional sample; failure, missing proof, or within 20% of target.
- ui/search-open: stop after confirmed failure evidence; bounded stop rule.
- ui/settings-open: targeted additional sample; failure, missing proof, or within 20% of target.
- ui/settings-open: stop after confirmed failure evidence; bounded stop rule.
- ui/overview: targeted additional sample; failure, missing proof, or within 20% of target.
- ui/overview: stop after confirmed failure evidence; bounded stop rule.
- ui/style: targeted additional sample; failure, missing proof, or within 20% of target.
- ui/style: targeted additional sample; failure, missing proof, or within 20% of target.
- search/search: targeted additional sample; failure, missing proof, or within 20% of target.
- search/search: targeted additional sample; failure, missing proof, or within 20% of target.

Benchmark-only observation semantics: initial draw from Android launch reporting, UI Window frame completion rather than physical display, map renderer callback rather than GPU presentation fence, stationarity, local search list publication (including real typing debounce), route-ready plus draw when available. Hot task return via window-focus proxy when Android does not report a HOT TotalTime. State restoration verifies Search screen and query through Activity recreation. Failed scenario remains a failure even if a later repeat succeeds.
