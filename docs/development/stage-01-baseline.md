# Stage 01 — foundation and baseline evidence

Status: **IN PROGRESS — partial verification only.** 1 January 2027. This is Stage 01 of the owner's new 18-stage programme, not an earlier repository stage numbering system.

## Source baseline (read-only inspection before changes)

| Repository | Main revision observed | Role |
|---|---|---|
| [drivemate-app](https://github.com/phuk-prog/drivemate-app) | [454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6](https://github.com/phuk-prog/drivemate-app/commit/454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6) | Current Kotlin/Compose and native C++ app |
| [Drivemate-map](https://github.com/phuk-prog/Drivemate-map) | [b13eb6fbf4336503dd440e24a9579d07f8f4f2e5](https://github.com/phuk-prog/Drivemate-map/commit/b13eb6fbf4336503dd440e24a9579d07f8f4f2e5) | OSM-derived map/graph packaging and release |
| [drivemate-improvements](https://github.com/phuk-prog/drivemate-improvements) | [67cb0cb99fb453e365d17e4a9c4df714158e17c4](https://github.com/phuk-prog/drivemate-improvements/commit/67cb0cb99fb453e365d17e4a9c4df714158e17c4) | Earlier app/benchmark and routing experiments; do not presume production equivalent |

App data pins from data-versions.json at the observed app revision:
- Routing: routing-core-5-20261202T105716Z-7d3fb1d7c0d7 (859632789 download bytes); manifest SHA256 6ef47a7f273ebd48084c4b84d1efd41b4729451410e2c3091939f76b236a139d.
- Overview: map-packs-20261204; uk-base.pmtiles SHA256 5496b5ba839c744eab2cb32fef7561516635c80074726e6961f48f129019fc1a.
- Search: search-uk-20261225T230928Z; compressed/raw bytes 74123220/155775102, SHA256 8e9f7fc3746ddf7d9d69240ca768440286729e3acef3dac61c1f384913cac274 / 13fc5eddb85b4da403e04ccd5b7e991713cd2ab6092e1ff4d5dbcb28b395a3c4.
- Android app 0.1.0 (build.gradle.kts), min SDK 34, target SDK 36, compile SDK 37.2, NDK 30.0.16248370. No APK binary or checksum independently verified. The map workflow builds with a separately pinned app commit 4a8bf44a0a2342d34671f62cc59ee75d4ac26f75; do not assume the newest map release is the app's pinned one.

## Four checkpoints and findings

| Checkpoint | Existing implementation inspected | Remaining work and evidence |
|---|---|---|
| 01 — baseline and contract | Native C++ engine includes routing, GPS, guidance, MVT/PMTiles renderer and native search. Map rehearsal/publishing workflows and checksum pins exist. Direct catalogue shows standard AndroidX/Compose and test libraries; no ad/analytics alias identified. Manifest disables backups and includes optional camera, mic, contacts, SMS, Bluetooth permissions. | Full dependency graph and network/privacy/permission audit, exact released APK and compatible pack identities, no-key airplane-mode route/search/guidance, rollback rehearsal, full check and benchmark on supported devices. Catalogue review is not a full security audit. |
| 02 — diagnostics | DriveLog.kt stores raw/snapped position, timing, route/GPS/lane/traffic events, camera, frame/battery/thermal/memory metrics; opt-in full log, ring mode, 10 logs/14 days, replay/deletion/share UI; ReplayTest.kt covers retention, damaged line, off-by-default, sharing/deleting. TraceRecorder logs raw fixes privately. | Verify exact field/retention/byte caps, ring behavior, disk-full and export privacy; verify separate raw-trace lifecycle and consent, actual recording overhead and end-to-end replay on a device. Preserve existing code. No private traces in GitHub. |
| 03 — accelerated CI replay | tools/check/check.sh, CMake tests, 15 recorded traces, 205 synthetic routes with variants, 167 voice drives, 1,000 exits, fresh seeded journeys, OSM legal/card checks, replay parity and fault injection. Existing app tests use Robolectric and real host JNI. | Verify injectable clocks/providers, reproducibility across speeds/seed, holdouts, lifecycle integration and end-to-end replay; compare map pins with actual check data (check.sh fetches latest core unless CORE provided). Added scorecard gate self-tests to quick/full check. |
| 04 — benchmarks and Baseline Profiles | Existing baseline.json (51 definitions) and baseline-roads.json (15) regression gates. Direct catalogue does not contain Baseline Profile or Macrobenchmark aliases and the search found no matching code; absence not proven without full checkout. | Establish cold startup, 100-mile route, reroute and postcode benchmarks p50/p95/p99 at fixed data/device revisions, implement Baseline Profiles if absent, compare before/after on physical release-like devices. Existing journey gate figures do not measure all 28 approved KPIs. |

Existing baseline JSON is a historical acceptance reference, not a newly measured result. Some accepted historic defects remain (e.g. baseline-roads cards.lit_lane=1, missed_turn=1, and exit_miss.never=12 in baseline.json); these are not proof of road accuracy or an excuse to lower the new gates.

## Overlapping open work — do not duplicate or merge without reconciling

- App [#172](https://github.com/phuk-prog/drivemate-app/pull/172): voice work (new programme Stage 13). PR author reported improvements but no phone/road check and remaining voice targets missed.
- Map [#90](https://github.com/phuk-prog/Drivemate-map/pull/90): building heights (Stage 11); [#91](https://github.com/phuk-prog/Drivemate-map/pull/91): parking/entrances (Stage 15); [#92](https://github.com/phuk-prog/Drivemate-map/pull/92): lane links/gantries/warnings (Stages 10/12). Stacked PRs; integrate in dependency order only with compatible checks.
- Improvements [#4](https://github.com/phuk-prog/drivemate-improvements/pull/4): scorecard (Stage 1); [#5](https://github.com/phuk-prog/drivemate-improvements/pull/5): static conditional access (Stage 6). Existing branch-specific evidence does not establish dynamic access or production app integration.

## Actual newly performed checks

Run in local workspace against source files fetched at the exact observed app revision; updated check.sh and new test file are on development/18-stage-programme.
- PASS: `python tools/check/test_check_metrics.py` — 8 passed (equal/within tolerance; improvement/new metric; lower/higher/exact regression; missing; empty; malformed metric). Tests verify a comparison does not edit baseline JSON. Negative fixtures must return exit 1. No application runtime claim.
- PASS: `bash -n tools/check/check.sh` after adding the call to the scorecard suite.
- PASS: parsed both baseline JSONs (51 + 15 metric definitions, direction and nonnegative tolerance); TOML library catalogue (17 aliases); Android manifest XML.
- PASS: plan script verified all 18 stages, all 51 distinct checkpoints, all 63 decision IDs and 28 targets; plan fetched back from GitHub matched local content.
- Changes: new test suite; one invocation in existing check.sh before native build. No production navigation behavior, data pins, or release changes.

## GitHub Actions evidence inspected (existing, not freshly run here)

| Source | Observed conclusion | What it proves / does not prove |
|---|---|---|
| [Map Checks 52827916808](https://github.com/phuk-prog/Drivemate-map/actions/runs/52827916808) | SUCCESS, rehearsal job and all steps green | Rehearsal on observed map revision; not road validation |
| [Map updates 53113878451](https://github.com/phuk-prog/Drivemate-map/actions/runs/53113878451) | SUCCESS, due/packs/routing/report jobs green | Existing packaging/publish run; not new app integration |
| [Map #90 Checks](https://github.com/phuk-prog/Drivemate-map/actions/runs/52830571521), [#91 Checks](https://github.com/phuk-prog/Drivemate-map/actions/runs/52832253527), [#92 Checks](https://github.com/phuk-prog/Drivemate-map/actions/runs/52858638975) | SUCCESS | Separate candidate branches, not main qualification |
| [Improvements #4 Scorecard 50500807643](https://github.com/phuk-prog/drivemate-improvements/actions/runs/50500807643) | SUCCESS: prepare, guidance, 1,000 routes at 192 MB, score jobs; APK and drive jobs SKIPPED | Branch scorecard, no emulator/physical device pass |
| [App #171](https://github.com/phuk-prog/drivemate-app/pull/171) | Author-reported full check and pixel parity; not independently rerun | PR body reports 1,000 exit test results (wrong lane 8→0, never called 0, last word after lane opens 94→0). Lane rule not independently photo verified. |
| App baseline 454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6 | No push, pull_request, schedule, workflow_dispatch or workflow_run results returned for exact commit | NOT VERIFIED. Need fresh full Check at recorded revision/PR revision. |

## Fresh CI and additional existing work discovered in Actions

- **Fresh run [Check #5 / 53167371030](https://github.com/phuk-prog/drivemate-app/actions/runs/53167371030)** was manually dispatched on the development branch at exact commit 7fe3d629fc7e61acf5cc869f2d0f39af35c095ae. Inputs: quick=false, roads=true, same=main, faults=true. The check and faults jobs were both in progress on observation; no pass yet. This documentation-only follow-up does not change the tested script. Inspect logs and artifacts when the run finishes.
- [Prior Check #4](https://github.com/phuk-prog/drivemate-app/actions/runs/53047669479) on exits-and-lanes: check SUCCESS; faults SKIPPED. This independently confirms a prior branch check, not the new branch.
- Existing **audit/clean-room-audit** work is separate from main and must be reconciled before new Stage 1 benchmark/evaluator changes. [Scope and fresh evaluator qualification](https://github.com/phuk-prog/drivemate-app/actions/runs/53142234700) passed both jobs; [permission retry](https://github.com/phuk-prog/drivemate-app/actions/runs/53141299481) passed its authorization and API 34 emulator retry.
- [Complete target qualification](https://github.com/phuk-prog/drivemate-app/actions/runs/53147172184) failed two startup launch jobs (API 34 and 36); location, permission and display jobs passed. The failed logs show configured-warm samples reporting HOT, correctly rejected as BLOCKED rather than counted as warm. Do not weaken/rename the target to force a pass.
- [Startup diagnostic preflight](https://github.com/phuk-prog/drivemate-app/actions/runs/53149590238): gate and API 36 diagnostic succeeded; API 34 diagnostic failed. Diagnostic-only results do not count as performance qualification.
- [GPS-to-route integration](https://github.com/phuk-prog/drivemate-app/actions/runs/53139457605) passed on another audit branch, relevant to new Stage 5. Reconcile and rerun against the active app/appropriate map release; no current-main qualification claim.

## Current blockers / next actions

- Full repository clone failed with TLS certificate chain error. Local CMake, Android SDK/NDK, adb and emulator unavailable; connector permits file-level inspection, not a full local native/Android build. Do not disable TLS validation.
- Run app GitHub Actions **Check** with quick=false, roads=true and faults=true on this branch, then inspect each job and stored logs; use pinned compatible core where required, record actual data identity. The full Check was dispatched through GitHub Actions; see live run below. Until jobs complete and logs are inspected, full suite, app build and actual journey outcomes remain NOT VERIFIED.
- Run reproducible release-like APK build and phone/emulator checks; collect actual hardware measurements with device and source versions; Android Auto/device/real-road checks as applicable. Do not reuse skipped emulator jobs as passes.
- Finish source review and reconcile master specification, complete missing diagnostics/CI/profile implementations only after precise baseline and test evidence. Keep Stage 1 open until all four checkpoints pass.

Progress: **0 of 18 stages fully passed; Stage 1 in progress; 17 not started.** No production changes or releases. Update this record as new evidence is obtained.
