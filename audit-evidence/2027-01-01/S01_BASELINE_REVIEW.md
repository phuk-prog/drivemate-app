# S01 — actual historical measurements; v2 requalification required

Stage 01 original infrastructure readiness passed, but the owner has asked for a stricter full target gate. This file records all historical actual checks; it is **not** a complete target scorecard. S01 reopened, S02–S09 locked. No product performance improvement demonstrated because all emulator runs reused the exact APK.

## First launch/operating latency observations

Raw Android am start -W TotalTime (initial-display proxy, not map-ready or fully usable time) from downloaded evidence. Under fixed lab protocol each p95 requires 20 samples per API; these observations have inadequate sample size and varying first-run/configured state. Do not compare as proof of speed change.

| Run/shard | Observation | State | Target | Actual | Verdict |
|---|---|---|---:|---:|---|
| 53139688872 permission | 01-first-launch-start.txt | COLD | 3000 ms | 4506 ms | OVER; qualification pending |
| 53139688872 permission | 04-granted-start.txt | COLD | 3000 ms | 4211 ms | OVER; qualification pending |
| 53139688872 location | 01-granted-start.txt | COLD | 3000 ms | 4952 ms | OVER; qualification pending |
| 53139688872 location | 03-resume-start.txt | HOT | 800 ms | 726 ms | WITHIN; qualification pending |
| 53139688872 display | 01-portrait-start.txt | COLD | 3000 ms | 6649 ms | OVER; qualification pending |
| 53140579239 permission | 01-first-launch-start.txt | COLD | 3000 ms | 5747 ms | OVER; qualification pending |
| 53140579239 permission | 04-granted-start.txt | COLD | 3000 ms | 3839 ms | OVER; qualification pending |
| 53141299481 permission | 01-first-launch-start.txt | COLD | 3000 ms | 5397 ms | OVER; qualification pending |
| 53141299481 permission | 04-granted-start.txt | COLD | 3000 ms | 2732 ms | WITHIN; qualification pending |

## Every original required emulator case (including earlier attempt outcomes)

Initial 53138701558: APK/native build succeeded, all 3 emulator jobs blocked on AVD registration. No case result from a failure to boot. Recovery 53139688872 used explicit AVD path (same APK); separate permission retries corrected preconditions.

| Case | Expected/meaning | Recovery attempt | Permission retry 2 | Permission retry 3 |
|---|---|---|---|---|
| DM-02.04-0001 | granted startup foreground | PASS | — | — |
| DM-02.04-0002 | Android location service reports app registration; console acknowledged six points (not proof of filter-level fix consumption) | PASS | — | — |
| DM-02.04-0003 | home key backgrounds activity | PASS | — | — |
| DM-02.04-0004 | resumes foreground after backgrounding | PASS | — | — |
| DM-02.04-0005 | app remains alive after location provider disabled | PASS | — | — |
| DM-02-location-crash | no app-named crash buffer entry (not exhaustive crash/ANR proof) | PASS | — | — |
| DM-02.05-0001 | portrait startup | PASS | — | — |
| DM-02.05-0002 | portrait PNG geometry | PASS | — | — |
| DM-02.05-0003 | landscape PNG geometry and app foreground | PASS | — | — |
| DM-02.05-0004 | returns to portrait and app remains foreground | PASS | — | — |
| DM-02.05-0005 | inspect screenshots and tree for clipping, contrast, glanceability; orientation alone cannot pass visual design | NEEDS_REVIEW | — | — |
| DM-02-display-crash | no app-named crash buffer entry (not exhaustive crash/ANR proof) | PASS | — | — |
| DM-02.03-0001 | fresh install opens foreground activity without location grant | PASS | PASS | PASS |
| DM-S01.03-0006 | fresh first-run setup dismissed using existing Skip setup action | — | PASS | PASS |
| DM-02.03-0002 | explicit location permission affordance available | FAIL | PASS | PASS |
| DM-02.03-0003 | both applicable system prompts handled; Home returned and fine location denied (notification prompt denied=True, denial confirmed=True) | BLOCKED | FAIL | PASS |
| DM-S01.03-0007 | separate optional notification permission prompt observed and denied | — | — | PASS |
| DM-02.03-0004 | location-granted fresh process opens | PASS | PASS | PASS |
| DM-02.03-0005 | home no longer requests location already granted | PASS | PASS | PASS |
| DM-02-permission-crash | no app-named crash buffer entry (not exhaustive crash/ANR proof) | PASS | PASS | PASS |

Original display visual-quality review remains a future S06 target; not a Stage 01 map/visual design pass. Initial missing permission CTA was an onboarding precondition failure; subsequent denial failed because of system notification prompt. Corrected harness, no product fix: final 8/8. Location 6/6; display 5/5 required, one S06 review pending.

## Every original independent host evaluator case

Targets: all required host checks pass; seeded independent enumeration must agree. All below passed in GitHub foundation run 53142234700; earlier local evidence and initial native evaluator passed. Scope inventory original 626 candidates → 687 candidate paths (61 added), 223 classified exclusions, 910 total, zero unclassified. 28 feature families. No old test content read/executed.

### scope-tests.txt

- test_alternate_not_truth (test_catalog_scope.ScopeTests.test_alternate_not_truth) ... ok
- test_build_and_pipeline (test_catalog_scope.ScopeTests.test_build_and_pipeline) ... ok
- test_historic_test_paths_excluded (test_catalog_scope.ScopeTests.test_historic_test_paths_excluded) ... ok
- test_map_data_and_new_stage_order (test_catalog_scope.ScopeTests.test_map_data_and_new_stage_order) ... ok
- test_prod_runtime_assets_not_test_oracle (test_catalog_scope.ScopeTests.test_prod_runtime_assets_not_test_oracle) ... ok
- test_production_test_named_feature_is_not_old_suite (test_catalog_scope.ScopeTests.test_production_test_named_feature_is_not_old_suite) ... ok
- test_truncated_or_wrong_pin_fails_closed (test_catalog_scope.ScopeTests.test_truncated_or_wrong_pin_fails_closed) ... ok

### oracle-tests.txt

- test_compulsory_turn (test_oracle.FreshOracleTests.test_compulsory_turn) ... ok
- test_directed_shortest (test_oracle.FreshOracleTests.test_directed_shortest) ... ok
- test_equal_optimal_paths (test_oracle.FreshOracleTests.test_equal_optimal_paths) ... ok
- test_external_hand_labelled_fixture_contract (test_oracle.FreshOracleTests.test_external_hand_labelled_fixture_contract) ... ok
- test_failure_sentinels (test_oracle.FreshOracleTests.test_failure_sentinels) ... ok
- test_forbidden_road (test_oracle.FreshOracleTests.test_forbidden_road) ... ok
- test_forbidden_turn_preserves_alternate_incoming (test_oracle.FreshOracleTests.test_forbidden_turn_preserves_alternate_incoming) ... ok
- test_malformed_and_unsupported_truth (test_oracle.FreshOracleTests.test_malformed_and_unsupported_truth) ... ok
- test_metamorphic_remove_allowed_edge_never_improves_cost (test_oracle.FreshOracleTests.test_metamorphic_remove_allowed_edge_never_improves_cost) ... ok
- test_positive_cycle_needed_for_legal_arrival (test_oracle.FreshOracleTests.test_positive_cycle_needed_for_legal_arrival) ... ok
- test_seeded_independent_enumeration (test_oracle.FreshOracleTests.test_seeded_independent_enumeration) ... ok
- test_start_equals_destination (test_oracle.FreshOracleTests.test_start_equals_destination) ... ok
- test_unknown_blocks_not_false_no_route (test_oracle.FreshOracleTests.test_unknown_blocks_not_false_no_route) ... ok
- test_wrong_way_unreachable (test_oracle.FreshOracleTests.test_wrong_way_unreachable) ... ok

### comparison-contract-tests.txt

- test_case_set_mismatch_blocks (test_compare_gps.ComparisonTests.test_case_set_mismatch_blocks) ... ok
- test_improvement_and_regression (test_compare_gps.ComparisonTests.test_improvement_and_regression) ... ok
- test_incomplete_and_duplicate_rejected (test_compare_gps.ComparisonTests.test_incomplete_and_duplicate_rejected) ... ok

### Original stage gate checks (8/8 PASS)

- Current stage authorized; later stage denied; map gate denied; multiple active stages denied; jump without completion denied; missing completion evidence denied; only next stage allowed; incorrect order denied.

## Remaining S01 mandatory target qualification

See [target contract](../../audit-cleanroom/TARGETS_V2.md). Expanded S01 operating requirements: repeated API 34/36 first-run cold, configured cold, warm and hot measured launches; complete specified sentinel/evidence coverage, target validator qualification and final per-target/per-stratum scorecard. Actual map content/tiles in S02, visual/render speed and driver experience S06, GPS accuracy S04 and routing performance in S03; no later product checks started under this requalification.

Historical source: [original completion record](S01_COMPLETION.md), [reviewed evidence](s01-reviewed-evidence.json), [first recovery](https://github.com/phuk-prog/drivemate-app/actions/runs/53139688872), [retry 2](https://github.com/phuk-prog/drivemate-app/actions/runs/53140579239), [retry 3](https://github.com/phuk-prog/drivemate-app/actions/runs/53141299481), [host qualification](https://github.com/phuk-prog/drivemate-app/actions/runs/53142234700).
