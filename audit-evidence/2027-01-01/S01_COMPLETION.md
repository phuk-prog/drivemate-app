# S01 — Foundation and test environment: COMPLETE

Date: 2027-01-01 (Europe/London). Scope: readiness of a fresh, no-physical-device audit, not the quality, safety or legal compliance of the product itself. All four S01 completion gates were reviewed against the sequential register. No production code, design, map dataset, feature or existing test was changed or removed in this closure. Main branches remain pinned and untouched. No release was deployed.

## S01.01 — Pinned scope and owner constraints — PASS

- [Frozen source and declared data versions](../../audit-cleanroom/foundation/pinned-baselines.json): app main `454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6`; map main `b13eb6fbf4336503dd440e24a9579d07f8f4f2e5`; alternate improvements candidate `67cb0cb99fb453e365d17e4a9c4df714158e17c4` (not an independent source of truth). Exact commit/tree and data identity in the pins. Actual map data integrity is S02, not credited here.
- [Scope ledger](../../audit-cleanroom/foundation/scope-ledger.tsv) reconciles every tracked blob across all three source trees, not just the initial candidate search: 910 total, 687 catalogued for inspection, 223 explicitly excluded from the fresh audit (historical tests, tools/workflows or non-runtime material), zero unclassified. All 626 original candidate paths retained and 61 additional candidates identified. Per-repository totals: app 550 / 359 catalogued / 191 excluded; map 44 / 36 / 8; alternate 316 / 292 / 24. [Scope summary](../../audit-cleanroom/foundation/scope-summary.json).
- [Feature scope](../../audit-cleanroom/foundation/FEATURE_SCOPE.md) maps 28 feature families to their sequential stages, including map data and rendering. File accounting is not proof of runtime reachability, exhaustive product inventory or test coverage; later-stage reachability review must add any discovered surface and disposition every feature.
- Fresh checks only. Historical test contents were neither read nor executed for this qualification. Preserve all existing tests, workflows, features and data. Code improvements permitted; material redesign requires showing current/proposed evidence and rationale to owner before adoption; explicit approval before removal.
- Baseline targets and independent truth requirements are in the master plan, sequential register and [evidence contract](../../audit-cleanroom/foundation/EVIDENCE_CONTRACT.md). Legal research, observed competitor benchmarks and stage-specific measurable thresholds must be validated in each relevant stage; none are claimed completed here.

## S01.02 — Independent evaluation contract — PASS

[GitHub foundation run 53142234700](https://github.com/phuk-prog/drivemate-app/actions/runs/53142234700), source `6e1c00cc98c3fc1083e94dd30a53c0284fdaf899`, job 164562428648, artifact 18402058852 (scope/hash/evaluator outputs actually downloaded and verified):
- Seven fresh scope-classifier unit checks, exact reconciliation and digest verification passed.
- Fourteen fresh synthetic-oracle tests passed, including seeded independent enumeration (300 small graphs), direction/turn restrictions, positive cycles, alternate paths, malformed truth and unknown eligibility. Five frozen synthetic reference-only cases emitted; no production routing result asserted.
- Three fresh comparison-contract checks passed, including regression recognition and fail-closed mismatched/incomplete/duplicate case IDs; no later-stage GPS comparison re-executed.
- Stable case IDs, fixed baseline/candidate inputs, truth provenance, outcomes and artifact identities, before/after replay and independent holdout requirements recorded. Unavailable or ambiguous truth is BLOCKED/NEEDS_REVIEW, never manufactured PASS.

## S01.03 — Build and three independent emulator capability shards — PASS

[Build run 53138701558](https://github.com/phuk-prog/drivemate-app/actions/runs/53138701558): native host evaluator and one actual debug APK build succeeded. Build artifact 18402090670; build evidence 18401098541. Product source `7395a21a6e64942d85de2c9dcc457cc24c153199` (frozen audit-branch APK source); package `com.drivemate.app`, version 0.1.0 (1), min API 34 / target API 36. APK SHA-256 `bd58934a321b39d412e83618536d3098eeca4ab64452531645af8ee939165f84`; debug signer SHA-256 `8107b2e7ea2aabad90abf9fff49587f517fbe5b3df3e783a6696a86dec372e3d`. The same artifact hash was verified by each independent successful emulator job; no rebuild of successful jobs. This establishes repeatable binary identity, not bit-for-bit reproducibility of independent Gradle rebuilds.

| Capability | Run / job | Artifact | Reviewed results |
|---|---|---|---|
| Location / lifecycle (API 36) | [53139688872](https://github.com/phuk-prog/drivemate-app/actions/runs/53139688872) / 164554389321 | 18400869801 | 6 PASS. Foreground registration, six acknowledged synthetic location points, background/resume, provider loss process survival. |
| Orientation / capture (API 36) | [53139688872](https://github.com/phuk-prog/drivemate-app/actions/runs/53139688872) / 164554389171 | 18402236120 | 5 PASS for startup/capture/rotation/survival; 1 product visual-quality NEEDS_REVIEW in S06. |
| Setup and permissions (API 34) | [53141299481](https://github.com/phuk-prog/drivemate-app/actions/runs/53141299481) / 164559490434 | 18401957520 | 8 PASS. Fresh launch, Skip setup, request/deny location, separate optional notification denial, Home returned, fresh grant launch and no repeat prompt. Actual package dump confirms fine/coarse location granted=false after denial. |

19 required smoke observations passed across three independently booted emulators on the **same APK**. Actual downloaded ZIPs were checked: 15 PNGs decoded/verified with dimensions and digests (including portrait, landscape and return to portrait) and UI XML parsed; artifact provenance matches APK/build/run identities. See [reviewed evidence](s01-reviewed-evidence.json) for per-case results, screenshot fingerprints, XML package evidence and provenance. Screenshot capture and system-level location injection acknowledgments are qualified; driver visuals, real fix consumption inside the GPS filter, actual routing, traffic and guidance correctness remain untested by this gate.

### Before / after and learning from failures

| Failure / observation | Before (preserved) | Correction and after |
|---|---|---|
| Emulator AVD registration | Initial 53138701558: all three emulator setups failed before boot; APK build still passed. | Explicit AVD registration/path in harness; 53139688872 booted all three, two shards passed. Retry reuses exact APK and does not rebuild successful jobs. |
| Fresh installation precondition | 53139688872 permission shard: onboarding covered Home; artifact 18402335321. | Harness invokes existing Skip setup; 53140579239 reached Home and Android location dialog. |
| Sequential Android prompts | [53140579239](https://github.com/phuk-prog/drivemate-app/actions/runs/53140579239): six PASS, one failed assertion; artifact 18401598720. Screenshot/XML showed optional notification prompt after location denial. | Explicitly handle both system prompts, verify Home and actual denied package permission. [53141299481](https://github.com/phuk-prog/drivemate-app/actions/runs/53141299481): eight PASS, no app code change, same APK. |
| Scope omissions | 626 candidate paths listed initially; no full path reconciliation. | 910 tracked paths reconciled, 687 assigned to inspection (61 additional), 223 exclusions with explicit reason; zero unclassified. |

The observed permission failures were harness precondition failures, not evidence of a product defect. Earlier failed artifacts and run history are preserved. No app UI redesign was made. S06 will assess actual clipping, contrast, glanceability, wording, turn-card design and compare original proposals before adoption.

## S01.04 — Stage authorization and infrastructure blocker closure — PASS

[Foundation run 53142234700](https://github.com/phuk-prog/drivemate-app/actions/runs/53142234700), authorization job 164562379905: eight stage-gate unit checks passed, including missing evidence, attempts to jump, multiple active, order and map gate denial. Combined with the 24 scope/oracle/comparator tests, **32 host checks PASS**. All three required emulator capability jobs now succeeded. No remaining S01 infrastructure blockers.

The canonical state transition was independently exercised on the new state: only S02 is authorized; S01 and S03–S09 are denied. This validates the state machine locally without executing any S02 product checks. The completion record and state are committed together; only the immediately following stage becomes eligible. No run request was issued for S02. The map register refers to the app canonical state.

## Limits and onward requirements

- Physical phone, actual vehicle motion, real GPS reception, device sensor fidelity, thermal/battery behaviour, phone/head-unit audio and real-driver usability are unavailable; simulated evidence cannot certify these. Real-world safety or legal compliance is not yet established.
- No real driving, navigation guidance accuracy, rerouting, map topology/road restrictions, full offline data path, competitor equivalence, performance or release gate passed by this stage. Earlier map/GPS/matcher probes remain immutable preliminary evidence, not later-stage credit. 
- S02 is eligible but not started. S03–S09 stay locked. If later evidence invalidates a required S01 gate, reopen S01, lock all successors and requalify it before continuing.
