# DriveMate independent audit — numbered execution register (v2)

Use one stable stage number across both repositories; no renumbering when new cases are added. Append substage numbers as work expands. This is an execution index and supplement to MASTER_PLAN.md, not a replacement for the detailed scope/targets or governance.

- Stage ID: **02**; substage **02.03**; test **DM-02.03-0001**; finding **F-02.03-0001**; experiment **EX-02.03-0001-A**. Reserve IDs even for blocked or superseded work. Existing DM-GPS-001 is aliased to F-05.01-0001; retain both identifiers in history.
- States: NOT_STARTED, IN_PROGRESS, BLOCKED, PASS, FAIL, NEEDS_REVIEW, VERIFIED_FIX, RELEASE_READY. PASS applies only to a named test, never implies stage completion. A stage is complete only when scope, coverage, evidence, limitations and gates are signed off; unknown truth or unavailable evidence is BLOCKED.
- Priority: 0 safety/legal/security/access blocker; 1 wrong result or core app fault; 2 usability/reliability; 3 polish. Severity assessed using actual reachability, evidence and impact, not just a synthetic failure.
- All historical tests, scenarios, expected outputs and helpers remain untouched, and are excluded from this clean-room exercise. No removal without explicit owner approval. Code improvements authorized; material redesign requires owner-visible **current screen / proposed design / differences / rationale / driver-safety and accessibility evidence** before adoption. Use reversible prototypes and screen captures; obtain approval before any removal. Preserve old visuals for comparison.
- Pin commit/data/model/runner/config, scenario ID and seed, timestamp, actual output, expected independent truth and test status. Each improvement requires BEFORE and AFTER on identical inputs and measurement, followed by new protective cases and holdouts. Archive failures, retries and artifacts; never change expectations merely to make a test green. If hardware or real driver studies are unavailable, explicitly mark those gates BLOCKED. Comparison metrics with no trusted truth cannot award PASS.
- Workflow must use fast host/native checks in parallel with a single debug APK build; separate emulator runners share its exact hashed artifact. Match one fresh clean install per shard. CI image/download caches are optimizations, never proof. No auto-merging or release signing. GitHub Linux runner acceleration is supported, but boot/build must be demonstrated by run evidence.

| Stage | Workstream and substages (expand without renumbering) | Status at v2 |
|---|---|---|
| 00 | 00.01 scope and owner controls; 00.02 pins, traceability; 00.03 evidence privacy/license and environment | IN_PROGRESS |
| 01 | 01.01 source/feature inventory; 01.02 independent oracle; 01.03 targets, reference provenance and failure-sentinel tests | IN_PROGRESS — initial inventory and oracle recorded |
| 02 | 02.01 parallel host CI; 02.02 debug build/package identity; 02.03 min API permission/first launch; 02.04 GPS/lifecycle smoke; 02.05 portrait/landscape evidence; 02.06 adaptive sharding/runner cost; 02.07 broader instrumentation | IN_PROGRESS — current execution stage |
| 03 | 03.01 release metadata; 03.02 artifact bytes and decompression; 03.03 tile headers/format; 03.04 regional coverage/seams; 03.05 topology, source licensing/provenance; 03.06 updates/offline/rollback | IN_PROGRESS — map repo equal owner, metadata baseline recorded |
| 04 | 04.01 directed routing and turn restrictions; 04.02 via-way, vehicle/time/access rules; 04.03 endpoints/stops; 04.04 route quality/ETA/alternatives; 04.05 reroute/closures/traffic; 04.06 independent engine benchmark and lawful truth | NOT_STARTED |
| 05 | 05.01 GPS and compound faults; 05.02 matching/parallel roads; 05.03 dead reckoning/outages; 05.04 reacquisition and reroute stability; 05.05 Android integration, real-device limitations | IN_PROGRESS — first 31 native assertions, experimental fix isolated |
| 06 | 06.01 maneuvers; 06.02 lanes/exits; 06.03 roundabouts; 06.04 instructions/voice timing; 06.05 names/numbers/units; 06.06 driver comprehension and ambiguity | NOT_STARTED |
| 07 | 07.01 rendered map and labels; 07.02 turn cards/layout/hierarchy; 07.03 glanceability, day/night/HUD; 07.04 accessibility and orientation; 07.05 Android Auto and car display; 07.06 redesign approval evidence | NOT_STARTED |
| 08 | 08.01 search/place/addresses; 08.02 fuel/parking/charging/EV; 08.03 journeys/stop planning/trips; 08.04 walking/multimodal; 08.05 saved places/contacts/notifications | NOT_STARTED |
| 09 | 09.01 dashcam/sensors; 09.02 online/traffic/weather/hazards; 09.03 data/privacy/storage/backup; 09.04 settings and all remaining inventory features | NOT_STARTED |
| 10 | 10.01 security and permission boundaries; 10.02 fault injection/network/offline; 10.03 performance/memory/thermal proxies; 10.04 process/lifecycle/device fragmentation | NOT_STARTED |
| 11 | 11.01 comparison corpus/versioning; 11.02 OSRM/Valhalla/GraphHopper or equivalent independent engine configs; 11.03 observed consumer-app behaviour/licence-safe research; 11.04 competent driver review and source-backed UK legal requirements | NOT_STARTED |
| 12 | 12.01 independent cross-feature journeys/holdouts; 12.02 issue-by-issue before/after; 12.03 release candidate/regression checks; 12.04 owner review and release-readiness evidence | NOT_STARTED |

Current priority: 02 + 03.02 + 05.01; run these in parallel where independent. Then expand 04 actual product routing adapter, 05 integration, 06/07 driver-facing assessments. Never wait on emulator acquisition to exercise host-based routing or map checks.

## Regulatory and competitor evidence

Use a dated jurisdiction/vehicle/time profile, primary UK sources for signs/road restrictions and documented authority orders if available. Distinguish legal requirements, guidance, empirical UX hypotheses, code defects and unavailable facts. Competitors are references, not legal truth. Real-road validation and real-driver usability are separate from emulator smoke. Record source/date and do not copy protected designs. Prefer original alternatives with comparative screenshots. 
