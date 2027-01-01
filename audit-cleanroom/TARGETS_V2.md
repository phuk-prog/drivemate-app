# DriveMate target and acceptance contract v2

**Controlling target contract, 1 January 2027.** The 136 mandatory target definitions below are generated from [targets-v2.json](../audit-control/targets-v2.json). They supplement, not replace, the [sequential stages](STAGES.md), original master plan, inventory, scope and no-removal/redesign rules. S01 is reopened: no further stage is eligible until every applicable required S01 target has qualified evidence.

## How every stage is accepted

- Fixed independent truth, target and test sampling protocol BEFORE measuring. The Required column is the stage gate; Stretch is a separately reported exceptional-performance ambition, not a waiver or a claim of industry superiority. G = hard safety/integrity; E = external reference criterion, applied in scope; H = ambitious lab engineering hypothesis to validate prospectively. Targets with no stretch are already zero/complete gates.
- One active stage; execute all of its applicable tests in one coordinated GitHub run/request with parallel shards where independent. Record all first attempts, not only successful retries. Keep baseline product/harness SHA, runner profile, exact case cohort, timestamp, artifact hash, source/date/authority and sample size and actual numeric value. For every failure: root cause, fix (product vs harness vs data/environment), same-case rerun, independent confirmation/holdouts and adverse tradeoffs. A different cohort is not comparable.
- Keep each feature requirement/fixture, test ID, target ID, conditions, first result, failed attempts, final result, delta, verdict and measured vs unavailable; no averaging critical errors away. Mandatory result is computed numerically; a user-written PASS or green job is insufficient. A single mandatory FAIL/BLOCKED/missing sample/evidence locks subsequent stages. No retargeting in response to failure; new version only prospectively with independently sourced rationale, review, preserved old scores and explicit requalification of changed stage.
- Minimum N applies per listed independent stratum; capture p50/p95/p99/max for timings, confidence intervals and numerator/denominator for rates, explicit measured coverage and unknowns. The latency gate uses nearest-rank p95, not mean. Report profiles separately, not pooled. For event rates per 100 km, require >=1000 km per stratum across >=10 separately labelled drives; do not treat adjacent GPS samples as independent. For deterministic every-asset/every-feature rows, N is a floor, never permission to sample away coverage.
- Product comparison: same licensed dated map data, routing profile/weights/vehicle/time, equivalent routes/cache/CPU and versions for OSRM/Valhalla/GraphHopper; independent rules precede app outputs. Compare Google Maps, Waze, HERE, TomTom, OsmAnd and Apple Maps where lawfully accessible; no copying interfaces, no claim for inaccessible competitors. Do not use competitors as legal truth. Re-research version/data/source in each stage.
- Real driver/device evidence: emulator metrics are laboratory observations and debug vs release variant must be explicit. Platform startup metrics distinguish initial display from full usable content; actual map-ready is measured in S06 with pinned data. Android warns emulator measurements do not establish real-device performance. Human lab comprehension tasks require actual participants, not synthetic AI ratings; no real-driver glance, cabin-noise, RF, battery, thermal or head-unit claims without device/driver evidence. A required missing test stays BLOCKED, not PASS. Verified unshipped optional strata only may be N/A with independent absence evidence and explicit owner approval.
- No deleting anything without owner approval, and show existing/proposed material redesign before adopting it; before/proposed/after aligned screenshots and actual spoken/event evidence. No release from a stage pass alone. If later finding invalidates an earlier gate, reopen earliest affected stage and lock successors.
- A target scorecard is validated by [validate_targets.py](../audit-control/validate_targets.py); [prepare_completion.py](../audit-control/prepare_completion.py) prepares a candidate atomic transition only after all current targets pass; [authorize_stage.py](../audit-control/authorize_stage.py) revalidates all completed predecessor scorecards in GitHub including map workflow. Code recomputes numeric acceptance and sample floors; independent artifact inspection and completeness review still required. It cannot establish truth merely from a supplied hash or reviewer string.

## Evidence row contract

Each stage scorecard in audit-control/scorecards/Snn.json is bound to the canonical per-stage target digest and exact target/stratum set. Each row has chronological attempts, raw values or success/count/exposure evidence, product/harness SHA, frozen cohort/profile SHA, run or pinned evidence URL, SHA-256, observation, diagnosis and change summary. The final score is computed, not asserted; a prior failed attempt must have a diagnosed correction/justified expanded independent confirmation. Required results cannot be N/A except verified unshipped optional target/stratum with explicit owner approval. The completion state carries the exact scorecard digest. Missing or unknown evidence does not advance the stage.

## Source basis (verified references; recheck applicable versions when testing)

- Android [startup times](https://developer.android.com/topic/performance/vitals/launch-time) (excessive 5/2/1.5 seconds cold/warm/hot TTID), [performance goals](https://developer.android.com/topic/performance/measuring-performance) (more aggressive physical-device design ambitions 500/200/150ms), [startup metric semantics](https://developer.android.com/reference/androidx/benchmark/macro/StartupTimingMetric) and [emulator limitations](https://developer.android.com/topic/performance/benchmarking/macrobenchmark-instrumentation-args). S01 lab targets 3/1.5/0.8s required unchanged from v1, stretch stricter; no simulated timing is a field guarantee.
- Android [rendering](https://developer.android.com/topic/performance/vitals/render), frozen frame >700ms, separate frame-budget compliance including custom surfaces; [car app quality](https://developer.android.com/docs/quality-guidelines/car-app-quality) relevant response/launch/content thresholds; [touch accessibility](https://developer.android.com/guide/topics/ui/accessibility/apps) 48dp; [WCAG text contrast](https://www.w3.org/WAI/WCAG22/Understanding/contrast-minimum) and [non-text contrast](https://www.w3.org/WAI/WCAG22/Understanding/non-text-contrast). WCAG is a screen-design proxy and not proof of safe driver use.
- UK [Highway Code, rules 149–150](https://www.gov.uk/guidance/the-highway-code/general-rules-techniques-and-advice-for-all-drivers-and-riders-103-to-158), [traffic signs](https://www.gov.uk/guidance/the-highway-code/traffic-signs), [Traffic Signs Manual](https://www.gov.uk/government/publications/traffic-signs-manual). Use jurisdiction-specific legislation and actual local traffic orders/restriction dates, not map or competition consensus; specialist legal review before claim. OSM [attribution guidance](https://osmfoundation.org/wiki/Attribution_Guidelines) where applicable and licence text itself; [OWASP MASVS](https://mas.owasp.org/MASVS/) as mobile security control reference.

## Stage target matrix

### S01 — Foundation and operating baseline (23 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S01.01-001 | Pinned repos/data and hashes accounted: ≥100 percent (G) | — | 3 | source_and_data; Check immutable commits trees declared release names and SHA; actual map bytes S02 |
| T-S01.01-002 | Source path classification complete: ≥100 percent (G) | — | 910 | all_pinned_blobs; Enumerate every tracked path and reconcile includes and excluded reason; extend denominator if new scope |
| T-S01.01-003 | Unassigned feature families: =0 count (G) | — | 28 | feature_inventory; All known families assigned to substeps and responsible owner; later discoveries append |
| T-S01.01-004 | Historical tests or fixtures imported/reused: =0 count (G) | — | 1 | audit_manifest; Inspect dependencies and invocation manifests; only fresh clean-room suite |
| T-S01.02-005 | Independent evaluator host tests passed: ≥100 percent (G) | — | 24 | scope_oracle_comparator; Seven scope fourteen oracle three comparator fresh checks plus any additional required tests |
| T-S01.02-006 | Independent graph enumeration agreement: ≥100 percent (G) | — | 300 | seeded_synthetic_graphs; Independent enumerator against oracle incl directed/turn rules; not production routing |
| T-S01.02-007 | Evaluator sentinel detection: ≥100 percent (G) | — | 10 | critical_mutations; Deliberate wrong direction cost restriction stale and missing/duplicate case defects must be detected |
| T-S01.02-008 | Evidence fields and independent truth completeness: ≥100 percent (G) | — | 1 | foundation_cases; Every required case has ID expected actual version method and evidence or explicit block; raw artifact hash and trace |
| T-S01.03-009 | APK build and install identity success: ≥100 percent (G) | — | 1 | api34_permission, api36_location, api36_display; One repeatable pinned APK SHA package signer API compatibility; same binary installed in all jobs |
| T-S01.03-010 | Independent emulator boot success: ≥100 percent (G) | — | 3 | all_emulator_shards; Fresh AVD registration KVM boot within existing 300s hard timeout; record duration per profile |
| T-S01.03-011 | ADB/evidence smoke required checks pass: ≥100 percent (G) | — | 8 | api34_permission; All eight first-run and permission cases; establish real UI preconditions and explicit denial/grant |
| T-S01.03-012 | GPS injection/lifecycle smoke checks pass: ≥100 percent (G) | — | 6 | api36_location; Six checks app foreground registration six injected acknowledgements background resume provider loss |
| T-S01.03-013 | Orientation and capture smoke checks pass: ≥100 percent (G) | — | 5 | api36_display; Five required launch orientation capture and crash-buffer checks; visual quality S06 |
| T-S01.03-014 | Decoded screenshots and parseable UI captures: ≥100 percent (G) | — | 15 | evidence_capture; Valid PNG geometry plus XML/ADB provenance; all collected files valid |
| T-S01.03-015 | Cold first-run startup p95: ≤3000 ms (H) | ≤2000 ms | 20 | api34, api36; Fixed offline fresh synthetic state Android am start -W TotalTime classified COLD; report initial display proxy and full readiness separately |
| T-S01.03-016 | Cold configured startup p95: ≤3000 ms (H) | ≤1500 ms | 20 | api34, api36; After setup force-stop process; exact same debug APK profile; initial display proxy |
| T-S01.03-017 | Warm configured startup p95: ≤1500 ms (H) | ≤800 ms | 20 | api34, api36; Retained process recreated activity; verified WARM launch classification; do not substitute hot/cold |
| T-S01.03-018 | Hot configured resume p95: ≤800 ms (H) | ≤400 ms | 20 | api34, api36; Home background/resume verify HOT launch classification; report p50 p95 p99 max |
| T-S01.03-019 | Unexpected app crash/ANR: =0 count (G) | — | 3 | startup_emulator_jobs; Crash buffer and ANR diagnostics plus process state; no claim of complete product reliability |
| T-S01.04-020 | Sequential authorization negative/positive tests pass: ≥100 percent (G) | — | 8 | stage_gate; Validate exact order one active stage predecessor scorecard digest and rejection of omission/failure |
| T-S01.04-021 | Stage target validator adversarial tests pass: ≥100 percent (G) | — | 12 | target_gate; Exercise missing targets forged status wrong thresholds bad evidence blocked missing strata insufficient samples and regressions |
| T-S01.04-022 | Required stage failures unexplained or open: =0 count (G) | — | 1 | stage1_findings; Preserve attempts and root cause; every mandatory target meets threshold after correction |
| T-S01.04-023 | Unverified hardware claims: =0 count (G) | — | 1 | scope_review; Document emulator bias no phone real vehicle/driver; do not equate device measurements |

### S02 — Map/data foundation (15 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S02.01-001 | Asset catalogue completeness and checksums: ≥100 percent (G) | — | 1 | all_pinned_assets; Download actual bytes every pinned map routing/search file verify size SHA compatible version; no metadata-only PASS |
| T-S02.01-002 | Provider provenance and license traceability: ≥100 percent (G) | — | 1 | all_data_sources; Dated supplier licence permission attribution derived-data and update obligations; ODbL where applicable |
| T-S02.01-003 | Cross-version incompatible assemblies accepted: =0 count (G) | — | 50 | mismatch_faults; Reject mixed map graph search and ABI schema versions; fail safe |
| T-S02.02-004 | Tile/index/graph decode success: ≥100 percent (G) | — | 1 | all_assets, all_index_regions; Full structural decode schema endianness compression dimensions offsets bounds no truncation |
| T-S02.02-005 | Unexplained missing or empty tiles: =0 count (G) | — | 300 | uk_regions, zoom_levels, seams; Independent expected geography; distinguish legitimate water and unavailable regions |
| T-S02.02-006 | Map cache/index open p95: ≤1500 ms (H) | ≤750 ms | 30 | cold_local, warm_local; Pinned bytes locally installed; time from open to query-ready not network download |
| T-S02.02-007 | Local tile data query p95: ≤100 ms (H) | ≤50 ms | 100 | dense_urban, rural, seam; Decode/load representative tiles from same storage/cache mode; display renderer S06 |
| T-S02.03-008 | Critical road-direction or access data errors: =0 count (G) | — | 300 | england, scotland, wales, northern_ireland; Independent current authority signs/orders and licensed facts; unknown recorded not assumed permitted |
| T-S02.03-009 | Road geometry completeness against independent sample: ≥99.5 percent (H) | ≥99.9 percent | 400 | urban, rural, motorway, region_seams; Sample road classes locations graph links bridges tunnels stacked roads; no critical omissions |
| T-S02.03-010 | Turn restriction schema preservation: ≥100 percent (G) | — | 100 | no_turn, only_turn, via_way, conditional; Independent source decode and correctly retained time profile and units; unknown fails safe |
| T-S02.03-011 | Map attributes accurate: ≥99 percent (H) | ≥99.5 percent | 300 | roads, lanes, speed_names, junctions; Independent truth actual names numbers restrictions speeds lanes; zero safety-critical known errors |
| T-S02.04-012 | Offline search index completeness: ≥99 percent (H) | ≥99.5 percent | 300 | addresses, postcodes, poi; Independent known query index entries across supported regions; interaction UX S07 |
| T-S02.04-013 | Healthy map update success: ≥100 percent (G) | — | 30 | download, install, upgrade; Hash/authentication validation atomic install and last-known-good remain; local bandwidth recorded |
| T-S02.04-014 | Faulted map update safe recovery: ≥100 percent (G) | — | 100 | interrupt, corrupt, low_space, version_mismatch; No partial destructive install; resume or rollback with explicit status |
| T-S02.04-015 | Missing data signaled with no false route coverage: ≥100 percent (G) | — | 50 | missing_region, corrupt_index, offline; Unknown/unavailable clear; preserve installed coverage; no route fabricated |

### S03 — Route planning (13 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S03.01-001 | Exact path cost and legal transition correctness: ≥100 percent (G) | — | 300 | synthetic_graphs, holdout_graphs; Independent exhaustive oracle directed weighted graphs restrictions; equal cost alternative valid |
| T-S03.01-002 | Wrong/no route outcome on known graph: =0 count (G) | — | 150 | disconnected, equal_cost, loops; Correct no-route and unknown distinction; no false route |
| T-S03.02-003 | Illegal route decisions: =0 count (G) | — | 300 | turns, conditional, vehicle_access, uk_regions; Verify legal orders/signs date vehicle mode including via-way timed restrictions and barriers |
| T-S03.02-004 | Critical unsupported restrictions fail safely: ≥100 percent (G) | — | 100 | unknown, ambiguous, time_boundary; Do not silently assume legal; explicit supported coverage and fallback |
| T-S03.03-005 | Supported connected route success: ≥99.5 percent (H) | ≥99.9 percent | 400 | urban, rural, motorway, remote; Verified connected endpoints same profile data; include holdout unknown separately |
| T-S03.03-006 | Matched objective cost regret p95: ≤5 percent (H) | ≤2 percent | 100 | urban, rural, motorway; Against independently lawful equivalent reference; cost not necessarily ETA |
| T-S03.03-007 | Destination access and stops correctness: ≥99.5 percent (H) | ≥100 percent | 200 | entrances, stops, parking, restricted_access; No critical unsafe destination; exact safe arrival and stop order |
| T-S03.03-008 | Alternative routes obey hard preferences: ≥100 percent (G) | — | 100 | tolls, avoidances, vehicle_profiles; No forbidden edge duplicated misleading alternative or ignore hard constraints |
| T-S03.03-009 | Offline route latency p95 local <=50km: ≤2000 ms (H) | ≤1000 ms | 30 | cold_cache, warm_cache; Fixed runner equivalent local data and profile; separate engine compute and usable route |
| T-S03.03-010 | Offline route latency p95 50-500km: ≤5000 ms (H) | ≤2500 ms | 30 | cold_cache, warm_cache; Fixed runner comparable route lengths and data |
| T-S03.03-011 | Offline route latency p95 nationwide: ≤10000 ms (H) | ≤5000 ms | 30 | cold_cache, warm_cache; Report max and p99 along with p95 |
| T-S03.03-012 | ETA known model correctness: ≥100 percent (G) | — | 100 | synthetic_time_model; Model exact independent calculation; real ETA requires observed trips |
| T-S03.04-013 | Matched engine comparison completed: ≥100 percent (G) | — | 100 | osrm, valhalla, graphhopper; Fixed version same dated licensed data matched profile access cost and route cases; approved lawful adapters, no winner by consensus |

### S04 — GPS/position (14 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S04.01-001 | Invalid/stale impossible fixes handled safely: ≥100 percent (G) | — | 300 | stale, out_of_order, spikes, duplicates; Independent traces with timestamps uncertainty; reject or flag no crash |
| T-S04.01-002 | GPS input processing p95: ≤250 ms (H) | ≤100 ms | 100 | nominal_load, concurrent_load; Monotonic reception to engine state; separate UI latency |
| T-S04.01-003 | Valid fix to current position p95: ≤1000 ms (H) | ≤500 ms | 100 | moving, slow_moving; End-to-end controlled fix through production position state |
| T-S04.02-004 | Correct road segment/direction nominal: ≥99 percent (H) | ≥99.5 percent | 500 | urban, rural, motorway; Hand/independently labelled unambiguous trajectories; confidence explicitly calibrated |
| T-S04.02-005 | Confidently wrong critical road or carriageway: =0 count (G) | — | 200 | parallel, stacked, ramps, forks; No forced lane-level certainty; test alternate candidate and holdouts |
| T-S04.02-006 | False stationary movement or turn completion: =0 count (G) | — | 200 | stationary, creeping, reversing; Jitter and signal drift; legitimate motion preserved |
| T-S04.02-007 | Heading absolute error p95: ≤10 degrees (H) | ≤5 degrees | 100 | well_conditioned_motion; No heading certainty at rest; independent trajectory truth |
| T-S04.02-008 | False snap switches during stable on-road travel: ≤0.1 per_100km (H) | ≤0.05 per_100km | 10 | urban, rural, motorway; Road/carriageway snap churn on independently labelled distance; count same-road legitimate transitions separately |
| T-S04.03-009 | GNSS loss uncertainty surfaced p95: ≤3000 ms (H) | ≤1500 ms | 30 | tunnel, urban_canyon, provider_loss; After defined verified stale/poor confidence threshold; no invented precision |
| T-S04.03-010 | Reliable GPS reacquisition p95: ≤5000 ms (H) | ≤2500 ms | 30 | tunnel_exit, provider_return; Unambiguous recovery after reliable fixes resume; no RF hardware claim |
| T-S04.03-011 | Unsafe dead reckoning or fake precision: =0 count (G) | — | 100 | long_outage, low_speed, divergence; Bound uncertainty, do not pretend verified position |
| T-S04.04-012 | Route progress absolute error p95: ≤10 m (H) | ≤5 m | 100 | nominal_movement, low_speed; Independent distance along expected route; severe noise stratified |
| T-S04.04-013 | False progress reversal or premature advance: =0 count (G) | — | 200 | jitter, wrong_branch, stops; No advance solely from noise; required events independently labelled |
| T-S04.04-014 | Location integration actual fix consumption: ≥100 percent (G) | — | 100 | api34, api36; Instrument production reception/state against injected timestamp, not console ack alone |

### S05 — End-to-end navigation (15 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S05.01-001 | Trip lifecycle and arrival correctness: ≥100 percent (G) | — | 100 | start, stop, pause, resume, arrive, via_stop; No premature arrival or lost stop; independent complete event timeline |
| T-S05.02-002 | Off-route confirmed detection p95: ≤3000 ms (H) | ≤1500 ms | 100 | wrong_turn, missed_exit, diversion; From first independently unambiguous deviation not raw point |
| T-S05.02-003 | Usable local offline reroute p95: ≤5000 ms (H) | ≤2500 ms | 100 | wrong_turn, missed_exit, closure; From detection to valid route published; preserve instruction until valid |
| T-S05.02-004 | False reroute churn: ≤0.1 per_100km (H) | ≤0.05 per_100km | 10 | urban, rural, motorway; Measure on-route nominal labelled distance; clustered confidence and event counts |
| T-S05.02-005 | Unsafe U-turn/stale/oscillating guidance: =0 count (G) | — | 200 | deviation, ambiguous_position, rapid_rejoin; Do not oscillate route/card or change critical instruction prematurely |
| T-S05.03-006 | Critical maneuver/action/direction correctness: ≥100 percent (G) | — | 300 | turns, motorway, roundabout, complex_junction; Correct intermediate and final actions and road identity; no prohibited turns |
| T-S05.03-007 | Roundabout exit count correctness: ≥100 percent (G) | — | 100 | mini, spiral, multi_exit, missed_exit; Verified topology and direction, unknown no guess |
| T-S05.03-008 | Critical lane recommendation errors: =0 count (G) | — | 200 | motorway, urban, complex_lanes; Verified lane geometry only; unavailable confidence explicitly labelled |
| T-S05.03-009 | Critical cue deadline violations: =0 count (G) | — | 200 | speed_strata, complex_lanes, closely_spaced_turns; Actual speech end before independently labelled safe preparation/decision deadline, not fixed metres |
| T-S05.03-010 | Expanded cue deadline compliance: ≥99.5 percent (H) | ≥99.9 percent | 400 | urban, rural, motorway; Measure audio playback timeline and event sequence; critical failures still block |
| T-S05.03-011 | Critical card/voice/action synchronization errors: =0 count (G) | — | 200 | reroute, turns, arrival, gps_loss; Actual spoken and visible event ID consistent; no stale or overlap |
| T-S05.03-012 | Incorrect verified speed-limit/alert claims: =0 count (G) | — | 300 | speed_change, conditional_limits, closures, cameras; Applicable law/source and direction time/vehicle restrictions; unknown explicit, no evasion |
| T-S05.04-013 | Offline required complete journeys: ≥100 percent (G) | — | 100 | urban, rural, motorway, wrong_turn; Network actually disabled after data install; correct event route and arrival |
| T-S05.04-014 | Independent full-trip holdouts: ≥100 percent (G) | — | 50 | unseen_journeys; Frozen holdout routes, faults, loss/resume and no critical regressions |
| T-S05.04-015 | Traffic update processing p95: ≤60000 ms (H) | ≤15000 ms | 50 | live_feed, closure_recovery; From received timely verified provider event to usable update; not provider network latency |

### S06 — Visual and spoken driver experience (24 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S06.01-001 | Ready map first usable viewport p95: ≤2000 ms (H) | ≤1000 ms | 30 | cold_local, warm_local; Separate app first frame, local data open, usable rendered tiles; complete pinned map installed |
| T-S06.01-002 | Visible tile fill p95 after pan/zoom: ≤500 ms (H) | ≤250 ms | 100 | urban, rural, seams; Local installed data representative view changes; no blank/incorrect viewport |
| T-S06.01-003 | Missing or wrong displayed essential map elements: =0 count (G) | — | 200 | road_labels, route_line, vehicle_marker, overlays; Independent screenshots and semantic geometry; correct road side/direction and route not obscured |
| T-S06.01-004 | Map update engine-to-pixel p95: ≤500 ms (H) | ≤250 ms | 100 | city, motorway, complex_junction; Synchronized engine event and video frame; actual visible movement |
| T-S06.01-005 | Camera/marker/label unstable uncommanded switches: =0 count (G) | — | 100 | stationary, parallel_roads, steady_motion; Count unwanted jumps/flicker, not intentional route/camera transitions |
| T-S06.01-006 | Steady navigation frame budget compliance: ≥95 percent (H) | ≥99 percent | 3000 | low_tier, mid_tier, high_tier; Chosen refresh budget 16.7ms at 60Hz; instrument custom GL and Compose using frame timeline |
| T-S06.01-007 | Frozen frames over 700ms: =0 count (E) | — | 3000 | pan_zoom, rotation, navigation, reroute; Actual frame presentation including custom surface; Android vitals criteria used as lab proxy |
| T-S06.02-008 | Critical card completeness and legibility: ≥100 percent (G) | — | 200 | single_turn, dual_turn, complex_turn, roundabout, motorway; No cryptic or truncated road/action/distance/lane; distinguish road codes vs names and sequential actions |
| T-S06.02-009 | Unnecessary card changes/duplicate guidance: =0 count (G) | — | 200 | stationary, approach, closely_spaced_turns, reroute; Count unjustified card churn flicker and duplication; legitimate next event explicit |
| T-S06.02-010 | Turn-card candidate task correctness: ≥98 percent (H) | ≥99.5 percent | 60 | single_vs_grouped, code_vs_name, short_vs_long; Independent human lab comprehension exact action and direction; paired randomized designs; software proxy cannot pass human target |
| T-S06.02-011 | Driver critical action comprehension: ≥95 percent (H) | ≥98 percent | 60 | day, night, complex, accessible; Independent human lab after 1.5s exposure; disclose sampling not real-road guarantee |
| T-S06.02-012 | Primary guidance exposure duration p95: ≤1500 ms (H) | ≤1000 ms | 60 | simple_turn, complex_turn; Parked participant task, action distance lane where needed; no eye-glance claim without driver study |
| T-S06.02-013 | Essential speech errors/clipping/overlap: =0 count (G) | — | 200 | tts, interruptions, reroute, close_turns; Listen to actual audio and compare timeline; no rushed or confusing wording; evaluate 3-8 vs 8-18 words normal rate test variants, not mandatory lengths |
| T-S06.02-014 | Speech exact action plus direction recognition: ≥98 percent (H) | ≥99.5 percent | 60 | short, medium, long; Independent human listening comprehension including audio interruptions; no cabin claim |
| T-S06.03-015 | Essential contrast normal text minimum: ≥4.5 ratio (E) | ≥7 ratio | 30 | day, night, high_contrast; WCAG AA proxy; measure background at actual text location; driver legibility separately |
| T-S06.03-016 | Essential contrast large text/icons minimum: ≥3 ratio (E) | ≥4.5 ratio | 30 | day, night, high_contrast; WCAG large text/non-text specified cases; not sole driving standard |
| T-S06.03-017 | Minimum accessible touch target: ≥48 dp (E) | ≥56 dp | 1 | all_phone_controls; Enumerate every applicable control; moving interactions minimized |
| T-S06.03-018 | Essential clipping/color-only/accessibility failures: =0 count (G) | — | 100 | portrait, landscape, font_scale, screen_reader; Required action readable without colour alone; parked flows reachable |
| T-S06.03-019 | Ordinary navigation touches while moving: =0 count (G) | — | 50 | normal_navigation; All ordinary guidance automatic; no unnecessary distracting interactions; actual road driver must maintain control |
| T-S06.03-020 | Android Auto button response maximum: ≤2000 ms (E) | ≤250 ms | 30 | authorized_car_simulator; Applicable Android for Cars DR-1; simulated only not actual head unit |
| T-S06.03-021 | Android Auto launch/content maximum: ≤10000 ms (E) | ≤3000 ms | 30 | authorized_car_simulator; DR-2/DR-3; separate prompt and content, no actual head unit guarantee |
| T-S06.03-022 | Android Auto/HUD critical sync/connection defects: =0 count (G) | — | 100 | auto_sim, hud, disconnect, reconnect; Applicable app quality criteria, no copied UI; if shipped unsupported real hardware limits documented |
| T-S06.04-023 | Material redesign alternatives and before/after shown: ≥100 percent (G) | — | 1 | all_material_redesigns; Owner shown current/proposed matched state rationale before adoption, original interface, approval record |
| T-S06.04-024 | Comparable consumer app behavior observed: ≥100 percent (G) | — | 1 | authorized_competitor_tasks; Version/device/network/date comparable task; observed apps not documentation-only; record unavailable products no unsupported superiority |

### S07 — All other products (13 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S07.01-001 | Known address/postcode top-1 accuracy: ≥95 percent (H) | ≥98 percent | 300 | urban, rural, variant_spellings; Independent UK query ground truth; offline and online separately |
| T-S07.01-002 | POI top-3 accuracy: ≥95 percent (H) | ≥98 percent | 300 | poi_categories, rural, urban; Verified existence/access/location and stale data disclosure |
| T-S07.01-003 | Local search usable results p95: ≤750 ms (H) | ≤350 ms | 30 | cold_index, warm_index; Time from submit to stable results; network separate |
| T-S07.01-004 | Saved places/trips/history/core task success: ≥98 percent (H) | ≥100 percent | 100 | create, edit, restore, share; Reachable workflows and state correctness including privacy |
| T-S07.02-005 | Verified traffic/parking/EV/fuel/weather accuracy: ≥95 percent (H) | ≥98 percent | 200 | traffic, parking, ev, fuel, weather; Independent provider/time sample; no fabricated availability or compatibility |
| T-S07.02-006 | Charges/fees/tolls/zone applicability verified: ≥100 percent (G) | — | 150 | region, vehicle, time, exemption; Authority current legal basis boundary fee and time; no silent guess |
| T-S07.02-007 | Shared reports stale/incorrect critical statuses: =0 count (G) | — | 100 | stale, new, duplicate, conflicting; Source/direction/time/confidence, no false certainty or unsafe distraction |
| T-S07.03-008 | Walking/off-car mode and vehicle mode isolation: ≥100 percent (G) | — | 100 | walking, driving, mode_transition; Never use prohibited road or driving rule in wrong mode |
| T-S07.03-009 | Dashcam/media permission and file integrity: ≥100 percent (G) | — | 100 | permissions, stop, low_storage, interruption; If shipped: no unauthorized recording/export, safe stop, file intact; no actual camera simulation guarantee |
| T-S07.04-010 | Settings/widgets/notifications/backup persistence: ≥100 percent (G) | — | 100 | settings, widgets, notifications, backup_restore; No hidden reset or stale notifications; all supported states traced |
| T-S07.04-011 | Reachable inventory product requirements tested: ≥100 percent (G) | — | 1 | all_inventory_features; Every reachable feature path fresh case, truth, actual outcome, defect disposition; new discoveries appended |
| T-S07.04-012 | Parked feature task success: ≥98 percent (H) | ≥100 percent | 100 | all_core_product_tasks; Independent task completion, errors and recovery; distinguish feature not shipped with evidence |
| T-S07.04-013 | Unapproved removals: =0 count (G) | — | 1 | all_diff_changes; Explicit owner approval before removal; preserve code/tests/data; no hidden regression |

### S08 — Robustness, performance, protection (12 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S08.01-001 | Open confirmed high/critical security bugs: =0 count (G) | — | 1 | mobile, backend, data_pipeline; OWASP MASVS applicable controls/auth/storage/network/platform; independently verify fixes |
| T-S08.01-002 | Privacy/legal material obligations accounted: ≥100 percent (G) | — | 1 | all_processors_and_data_flows; Location data minimisation rights consent basis retention export/delete DPIA screening; current jurisdiction verify |
| T-S08.01-003 | Unsafe permission or data exposure cases: =0 count (G) | — | 100 | denial, revoke, sharing, malformed_ipc; Least privilege; no secret or unwanted trace/log disclosure |
| T-S08.02-004 | Safe interruption/recovery scenarios: ≥100 percent (G) | — | 150 | network, process_kill, reboot, audio_focus, low_storage; Foreground trip restored safely or explicit safe stop; no lost data or stale cue |
| T-S08.02-005 | Usable state after relaunch p95: ≤5000 ms (H) | ≤2500 ms | 30 | process_death, restart; Reliable inputs and installed local data; separate startup S01 |
| T-S08.02-006 | Network freshness/error correctness: ≥100 percent (G) | — | 100 | offline, flaky, dns, timeout, server_error; No stale data mislabelled; bounded retries no unsafe route |
| T-S08.03-007 | App interaction feedback p95: ≤250 ms (H) | ≤100 ms | 100 | low_tier, mid_tier, high_tier; Monotonic action to visible feedback; not render-only; map interaction separately |
| T-S08.03-008 | Crash ANR OOM native failures during soak: =0 count (G) | — | 2 | 8h_soak, 24h_soak; Retain logs and actual durations; no physical battery/thermal claim |
| T-S08.03-009 | Sustained steady-state memory growth: ≤10 percent (H) | ≤5 percent | 20 | low_tier, mid_tier, high_tier; After warm-up same cycles and allocation accounting; absolute RAM/CPU budgets set prospectively per calibrated tier |
| T-S08.03-010 | Frozen frame regressions: =0 count (G) | — | 3000 | combined_load, junction, reroute; Actual frame timeline; severe stalls not masked by averages |
| T-S08.04-011 | Critical cross-feature fault combinations safe: ≥100 percent (G) | — | 200 | pairwise, adversarial, new_failures; Fault injection network GPS storage time-zone DST permissions playback orientation; independent holdouts |
| T-S08.04-012 | Failure learning traceability: ≥100 percent (G) | — | 1 | all_findings; Reproduce classify diagnose regression test neighbouring cases before-after and holdout; no threshold gaming |

### S09 — Independent validation (7 targets)

| ID | Required target | Stretch | N per stratum | Strata and method |
|---|---|---|---:|---|
| T-S09.01-001 | Independent end-to-end critical cases pass: ≥100 percent (G) | — | 200 | frozen_regression, blind_holdout; One frozen release candidate, no high/critical unresolved; all affected case IDs executed |
| T-S09.01-002 | Safety/legal critical violations: =0 count (G) | — | 200 | critical_road_and_driver_cases; Independent UK authoritative dated truth, no release claim from simulator alone |
| T-S09.01-003 | Noncritical target regressions beyond tolerance: =0 count (G) | — | 1 | all_prior_target_metrics; Reconfirm target and prior baseline on same cohort, report all changes; no tolerance for critical error |
| T-S09.02-004 | Competitive metric comparisons documented: ≥100 percent (G) | — | 1 | all_applicable_comparison_tasks; Same input data/settings/route class and lawful access, individual measurements and versions; blocked comparators explained |
| T-S09.02-005 | All target evidence and unknown coverage reconciled: ≥100 percent (G) | — | 1 | all_stage_scorecards; Independent completeness audit, no undispositioned target or unsupported claim |
| T-S09.03-006 | Release reproducibility/provenance verified: ≥100 percent (G) | — | 1 | app, map, data, dependencies; Pinned build artifact and release manifest hashes, SBOM licence/security; no deployment |
| T-S09.03-007 | Owner approval and real-device limitations: ≥100 percent (G) | — | 1 | design_changes, release_review; Explicit owner approval for material redesign/removal and release scope; physical/human real-world tests required before real-world claim |

