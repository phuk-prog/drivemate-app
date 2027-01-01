# DriveMate: approved 18-stage implementation and verification programme

Owner-approved grouping: 1 January 2027. The 18 stages are execution units; the original 51 checkpoints are retained below as independently verified tasks. All 63 approved decisions and 28 performance targets are preserved. This does not renumber or supersede unrelated historical PR stages.

## Execution and evidence contract

- Start each stage with the current app/map/improvements repository revisions, applicable instructions, open overlapping changes and reproducible data pins. Reuse working code. Coordinate with existing PRs; do not overwrite or duplicate their changes.
- One stage at a time, with parallel independent tasks and shared APK builds/emulator runs where feasible; no arbitrary duration. If a task must be split, keep its parent incomplete. Dependencies and evidence, not calendar estimates, determine order.
- Every checkpoint must meet its own pass criteria plus targeted tests, broader regression checks, native/Android build when relevant, data/schema validation, device/road/head-unit validation when needed, privacy/licensing/security review, rollback and performance budget. Record precise revision, commands, outputs, artifact identity, limitations and status. No loosening of gates, false pass, or guessing. Never publish or enable unvalidated safety-critical guidance.
- Preserve the independent native routing, rendering, offline search and offline core; other engines for comparisons; no compulsory cloud/account/API keys/tracking; optional services only with consent, licenses, and measured cost. Privacy: private GPS records stay local by default; never publish user journeys or secrets in this public repo.
- End each stage with the evidence in docs and a PR, fix defects and repeat checks; mark PASS only with appropriate evidence. BLOCKED or NOT VERIFIED is not PASS. No direct pushes to main or bypassed CI. Optional features remain off until qualified.
- Dependencies: stage 2 map rollback before stage 4 format changes; stage 5 positioning before position-sensitive guidance; stage 6 access rules before specialist routing; stage 8 data before dependent curve/junction guidance; stage 12 verified lane data before detailed lane rendering; stage 14 audio before offline voice; stage 16 uses prior validated UI/guidance. Re-run affected earlier checks after shared-code changes.
- Stage 18 must verify all 63 decisions and applicable minimum KPIs; all unresolved mandatory evidence blocks completion. Stretch targets are aspirations. For exact detailed pre-existing specification reconcile any missing details during Stage 1; this plan does not claim production implementation.

## Stages

### Stage 01 — Repository audit, diagnostics and automated testing

Status: IN PROGRESS — baseline audit started; see stage-01-baseline.md.

- [ ] **Checkpoint 01: Repository baseline and release contract** (App + Map; Q01, Q02, Q39, Q40, Q63).
  - Implementation: Audit latest commits, open PRs, map releases, CI and real-device results. Freeze reproducible APK/data versions and all 28 metric definitions. Preserve independent routing/render/search, offline/no-key core and seven privacy/cost principles.
  - Pass checks: Record versioned baseline and all existing test results; document unknowns and failing gates; run no-key offline route/search/guidance, dependency/privacy scan, rollback rehearsal. No new feature until baseline is usable.
- [ ] **Checkpoint 02: Local diagnostics and visual replay** (App; Q34).
  - Implementation: Add opt-in local time-aligned GPS, match, route, lane, voice, camera, traffic, FPS, battery and thermal logs; replay UI; retention, export and deletion.
  - Pass checks: Replay known bugs deterministically; inspect exported files for secrets and personal data; verify opt-in, deletion, storage cap, missing samples, offline use and recording overhead.
- [ ] **Checkpoint 03: Accelerated deterministic CI replay** (App; Q50).
  - Implementation: Extend existing engine tests with injectable clock, GPS/IMU providers, lifecycle/audio/renderer events, fixed seeds and 1x/10x virtual time; keep independent hold-outs.
  - Pass checks: Identical results for repeated seeds and replay rates; clean traces no false reroutes, rough traces existing thresholds; prompts/lanes/camera events, kill and reconnect tests. Check CI blocks deliberate regression.
- [ ] **Checkpoint 04: Device benchmarks and ART Baseline Profiles** (App; Q35, Q49).
  - Implementation: Measure cold-to-interactive, offline routes/search and reroutes; add Android Baseline Profile generation for key flows and benchmark native init separately.
  - Pass checks: Release-like physical phones, p50/p95/p99, cold/warm caches, before/after profile; KPI 1–4. Distinguish route computation from off-route detection. APK size and startup regression checks.

### Stage 02 — Journey recovery and protected map updates

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 05: Resilient active-journey recovery** (App; Q48).
  - Implementation: Atomic versioned local snapshots every ~10s and on meaningful changes, including stops, profile, preferences, overrides, progress, average-speed state. Recover fresh guidance, clear on deliberate end.
  - Pass checks: Kill/relaunch, OS restart, corrupt/stale snapshot, new map edition, GPS loss; exact remaining stops and no duplicate/stale prompts or false resumed trip; invalidate interrupted average speed. KPI 25.
- [ ] **Checkpoint 08: Atomic A/B map editions and rollback** (App + Map; Q47).
  - Implementation: Stage compatible graph, road facts, search and display packs; verify integrity, atomic manifest pointer, crash journal and retain previous known-good edition. Only activate parked/no active trip.
  - Pass checks: Fault inject download/verification/activation at each checkpoint, power/process loss, low storage, drive starts, invalid format; still one compatible edition; automatic/manual rollback and safe open mappings. KPI 27.

### Stage 03 — Rendering architecture, frame pacing and thermal management

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 06: Allocation-free critical rendering path** (App; Q45).
  - Implementation: Preallocate reusable map/label/JNI buffers; separate high-frequency native pose/render from 1–2Hz noncritical Compose snapshots; send critical events immediately.
  - Pass checks: Profile per-frame allocations, GC/min, thread safety, label and UI recompositions; stress roundabouts and rapid camera changes; no missed lane/voice/route events or frame degradation. KPI 22.
- [ ] **Checkpoint 07: Adaptive FPS and proactive thermal governor** (App; Q26, Q46).
  - Implementation: Shared render/thermal budget for map, background work and later dashcam, with sensor capability checks, cruise/normal/complex frame modes, graceful quality reduction and slow recovery.
  - Pass checks: Physical device frame timings by mode, controlled 1h soak within hardware limits, charging/battery and lifecycle tests; verify critical guidance stays available; KPI 8–10,26. Mock thermal levels before actual test.

### Stage 04 — Map optimisation and MLT v2

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 09: Offline pack and regional build efficiency** (Map + App; Q38, Q42).
  - Implementation: Optimise existing regional extracts, deduplication, compression/deltas and network request cache, retaining verified detail and update system; cover regional-build part of Q42.
  - Pass checks: Compare whole UK installed and delta bytes, peak memory and mobile data per hour; equal quality/route/search, region boundaries and rollback; KPI 11–12; repeat after MLT and new graph features.
- [ ] **Checkpoint 10: Native MLT v2 experiment and guarded adoption** (App + Map; Q41).
  - Implementation: Add versioned native MLT decoder and compatible encoder/packs; MVT fallback, nested properties and geometry where beneficial. Keep independent renderer and no new runtime MapLibre dependency.
  - Pass checks: Compare equal-content MVT/MLT dense/rural/overview decode, geometry, labels, memory, upload and disk; verify migration/delta/rollback, KPI 21; adopt only if proven better, otherwise retain MVT and record benchmark.

### Stage 05 — Advanced GPS, sensor fusion and road matching

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 11: Adaptive L1/L5 raw GNSS** (App; Q43).
  - Implementation: Capability-detect raw GNSS and use signal quality/consistency for multipath handling; enable full tracking only where beneficial, retain old filter fallback.
  - Pass checks: Independent city/hedgerow/reference tracks, reflected signal and unsupported phones; assess RMS and p95, battery/thermal, GPS reacquisition. KPI 23.
- [ ] **Checkpoint 12: Sensor fusion and optional OBD-II** (App; Q25).
  - Implementation: Calibrated phone IMU, barometer and optional supported wheel-speed/vehicle telemetry integrated with existing positioning; expose confidence and safe sensor fallback.
  - Pass checks: Tunnel, stopped/slowing car, bends, sensor drift, changed mount and OBD loss; compare reference drift without and with OBD, reacquire smoothly. KPI 7.
- [ ] **Checkpoint 13: Native HMM/Viterbi and intelligent off-route detection** (App; Q24, Q44).
  - Implementation: Network candidate-edge sequence scoring (distance, heading, legal topology, relative altitude, motion); keep Kalman and confidence-aware deviation rules.
  - Pass checks: Parallel slip/service roads, stacked roads, tunnels, true wrong turns, low confidence and no-signal; measure wrong-road duration and true reroute detection separately. No route-lock bias; KPI 3,24.

### Stage 06 — Vehicle profiles, restrictions, charging zones and road suitability

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 14: Six vehicle profiles and verified constraints** (App + Map; Q29).
  - Implementation: Car, van, caravan, motorbike, EV and HGV; dimensions/weights/trailer, fuel/charge context and preferences; carry verified applicable hard restrictions and unknown status.
  - Pass checks: Fixture matrix for every profile, width/height/weight/turn/vehicle access, trailer and destination access; unsupported/unknown clearly stated; no illegal routing on known facts or specialist claims before validation.
- [ ] **Checkpoint 15: Arrival-time conditional road access** (App + Map; Q42, Q59).
  - Implementation: Implement native time-dependent edge/turn evaluator without compromising accelerated routing correctness: school streets, bus gates, tidal/conditional and destination-only access, time zone/holiday/exemption states.
  - Pass checks: Independent authority-backed before/during/after restriction, DST, holiday and vehicle tests; compare legal full-search reference, route recalculation on changing ETAs; conservative unknown handling.
- [ ] **Checkpoint 16: Charging and paid-zone route choices** (App + Map; Q59).
  - Implementation: Verified dated ULEZ/LEZ/CAZ, congestion, toll/bridge/tunnel fee estimates; vehicle eligibility, Avoid Paid Zones, distinguish chargeable from prohibited routes.
  - Pass checks: Check each supported zone/fee against relevant authority; test exempt/unknown profile, daily-charge dedup, time boundary, no free route available; explicit estimate/date and official checker, no compulsory plate upload.
- [ ] **Checkpoint 17: Road suitability and rat-run prevention** (App + Map; Q30).
  - Implementation: Distinguish hard legal restrictions from vehicle-aware road width/surface/class suitability penalties; retain necessary local destination access.
  - Pass checks: 50 representative rural trap routes and independent routes; compare meaningful detours, no prohibited movements and proper local access. KPI 13.

### Stage 07 — Multi-stop planning and offline search

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 18: 50+ stop planning and optional optimisation** (App; Q31).
  - Implementation: Persistent ordered list of at least 50 stops, edit/reorder/skip, optional route-cost optimisation and recovery of remaining/visited legs.
  - Pass checks: Test 50+ stops, duplicates, unreachable stops, manual order, route constraints, strong improvement vs naive sequence, process recovery and no return to visited stops.
- [ ] **Checkpoint 19: Independent offline search refinement** (App + Map; Q36).
  - Implementation: Optimise native index, relevance/typos/postcode and address precision; use licensed data only; no compulsory online search/index provider.
  - Pass checks: 10,000 representative UK postcode/address/POI queries, cold/warm timing, exactness, typo, locality and street-vs-house confidence. KPI 4.

### Stage 08 — Road curvature, junction intelligence and predictive curves

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 20: Native road curvature data pipeline** (Map + App; Q42).
  - Implementation: Precompute robust distance-resampled edge curvature, suppress digitisation noise and expose confidence to native navigation; compatible format/update.
  - Pass checks: Verified curves, hairpins, straight jagged geometry, roundabouts and mixed segment lengths; measure geometry error and false curve signals, format compatibility and routing performance.
- [ ] **Checkpoint 21: Complex junction topology and prompt grouping** (Map + App; Q42).
  - Implementation: Preserve junction internal edges/connectivity and combine only redundant prompts through large and signalised intersections without hiding legal choices.
  - Pass checks: Verified hamburger/large roundabouts, central reservations, split roads and close turns; compare expected instruction sequence; no double/missed instruction or blocked legal choice.
- [ ] **Checkpoint 31: Predictive bends and severity warnings** (App; Q12).
  - Implementation: Use verified curvature data from Stage 20 for severity, adaptive map framing and suitable warning timing; uncertain or noisy geometry suppressed.
  - Pass checks: Independently verified moderate/sharp/hairpin and ordinary bends, jagged map data and different vehicle/speeds; measure false positives and lead time; no promise of safe speed.

### Stage 09 — Independent traffic, closures, corrections and offline detours

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 22: Independent live traffic adapters** (App + Map/service; Q03).
  - Implementation: Integrate suitably licensed independent incident/flow data (evaluate DATEX II), optional TomTom enhancement; direction, freshness, severity, expiry and optional consented community input.
  - Pass checks: No-key traffic where licensed available, offline/no-signal fallback, stale/conflicting reports, direction matching and legal closure reroutes; data usage, consent/cost and provider rights. KPI 12,20.
- [ ] **Checkpoint 23: Distinctive road closures, existing traffic colours** (App; Q19).
  - Implementation: KEEP existing colour-changing route and surrounding traffic; add distinctive dashed closure indicators and clear status, not a new halo system.
  - Pass checks: Golden before/after congestion colours unchanged; closed vs stopped identifiable without colour; direction correct, route/labels not obscured; verify live/local closure expiry.
- [ ] **Checkpoint 24: Verified local map correction and upstream review** (App + Map; Q28).
  - Implementation: Quick safe reporting, parked review, confidence/provenance and local overlay for verified speed/lanes/restrictions/closures; undo and reviewed upstream submission only.
  - Pass checks: Offline apply/replan, scope and expiry, undo, restart/update, review audit and no automatic upstream publishing. KPI 15; track upstream submission separately from acceptance.
- [ ] **Checkpoint 25: Offline Block Ahead and detours** (App; Q57).
  - Implementation: Temporary direction-aware exclusions (~550yd, half-mile, mile), expiry/undo and safe permitted action; reuse closure visuals/override model; no automatic publishing.
  - Pass checks: Offline legal detour, parallel/opposite carriageway, multiple blocks, no legal route response, undo/expiry, persistence and correct dashed indicator; measure calculation-to-display, aspirational <0.5s.

### Stage 10 — ETA, average-speed zones, hazards and weather

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 26: Separate online/offline ETA accuracy** (App + Map; Q37).
  - Implementation: Calibrate junctions, road/time, profile, personal pace and optional live traffic without mandatory network.
  - Pass checks: Held-out real journeys over 30 days; separate online/offline MAE, bias, route class, delay and reroute; KPI 6 for online; establish offline accuracy gate without data leakage.
- [ ] **Checkpoint 27: Automatic and manual average-speed zones** (App + Map; Q21).
  - Implementation: Verified directional entry/exit/limit, progress, average and signal confidence; preserve manual measurement and invalidate interrupted recovery.
  - Pass checks: Known reference distance/time; multiple zones, manual start/end, wrong direction, missing data, tunnel/stop, reroute/restart. KPI 14; no enforcement-grade claim.
- [ ] **Checkpoint 28: Adaptive hazard and speed-camera warnings** (App; Q23).
  - Implementation: Speed-, direction- and severity-aware alerts using verified relevant hazards; prioritise with manoeuvre speech, suppress repeats.
  - Pass checks: Replay 30/50/70mph, adjacent roads, wrong direction, expired alerts, simultaneous turn/camera and GPS loss; verify lead time, no overlaps, visual priority.
- [ ] **Checkpoint 29: Optional route weather and crosswind advisories** (App + Map/service; Q60).
  - Implementation: Licensed corridor forecasts and authority alerts at ETA; ice, flood, rain, fog and vehicle-aware crosswind risk; refresh/freshness, local privacy, confirmed closures only.
  - Pass checks: Matched corridor/time and vehicle class, exposed road, stale/outage, repeated alerts, verified closure and data budget; do not confuse forecast with confirmed road condition or guarantee safety.

### Stage 11 — Intelligent camera, 3D environment and map appearance

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 30: Adaptive camera zoom, 3D pitch and stability** (App; Q09, Q10, Q11).
  - Implementation: One native camera model: speed/road/junction-aware lookahead and pitch, calibrated viewport, smoothing with hysteresis, manual override and no oscillation.
  - Pass checks: Replay speeds/roads/curves/roundabouts/stop-start; verify visibility, anchor, transitions, settling, no jitter/feedback, manual recenter, FPS and varied screens.
- [ ] **Checkpoint 36: Performance-optimised 3D buildings and multilayer roads** (App + Map; Q17).
  - Implementation: Native geometry height, level separation, bridge/tunnel and lod/horizon budgets; only verified data.
  - Pass checks: Golden city/overpass/tunnel fixtures, missing height and level data, route visibility, GPU memory, frame/thermal budget and graceful degraded mode.
- [ ] **Checkpoint 37: Map hierarchy, AMOLED and adaptive sunlight** (App; Q18, Q55).
  - Implementation: Keep route contrast and hierarchy/traffic palette; Day, Night Blue, AMOLED Black, high-contrast sunlight (~15k lux initial threshold), manual override, debounce and thermal coordination.
  - Pass checks: Contrast/colour-blind screenshots, direct light/shadow/tunnel/sensorless devices, mode persistence, no flicker, visibility and temperature. Preserve Q19.

### Stage 12 — Lane verification, roundabouts, lane animation, markings and gantries

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 32: AI-assisted lane QA with human verification** (Map + App; Q15).
  - Implementation: Licensed imagery-based anomaly detection; human confirmation and provenance before publishing lane facts; build independent held-out set.
  - Pass checks: At least 200 independently verified junctions/roundabouts; measure true/false/missing lane facts, separate training and hold-outs; KPI 5, no automated unverified publication.
- [ ] **Checkpoint 33: Verified spiral roundabout path guidance** (App + Map; Q13).
  - Implementation: Use verified circulating-lane connectivity and topology from Stages 21,32; adaptive whole-junction framing, selected path and exit labels; conventional fallback.
  - Pass checks: Spiral/ordinary roundabouts, entry/exit changes, lane continuation vs lane change, missing topology, wrong exit; compare photos and ground truth, correct voice/cards. KPI 5.
- [ ] **Checkpoint 34: Progressive lane guidance animation** (App; Q14).
  - Implementation: Retain current lane selection, dim unsuitable lanes, progressively highlight as mapped lanes become relevant; never infer actual occupied lane from ordinary GPS.
  - Pass checks: Lane gains/drops, motorway split, chained turns and roundabout; compare card/audio and confidence, no stale/repeated animation or false lane assertion.
- [ ] **Checkpoint 35: Verified road-surface lane markings** (App + Map; Q16).
  - Implementation: Render verified painted arrows/dividers and selected corridor at important junctions; no invented lane geometry; simple panel fallback.
  - Pass checks: Road-photo fixtures for geometry/count/direction and missing data; screenshots show map/route unobstructed, correct marking and GPU impact.
- [ ] **Checkpoint 38: Verified UK motorway gantries** (App + Map; Q20).
  - Implementation: Use verified signed destinations, junction numbers and lane mapping; display relevant gantry at suitable approach; simpler fallback.
  - Pass checks: Actual sign/photo ground truth, splits, exit numbers, direction/route contrast, no fabricated lane/destination; approach timing and phone/AA supported representation.

### Stage 13 — Navigation voice timing and THEN guidance

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 39: Intelligent voice timing and THEN countdown** (App; Q22, Q56).
  - Implementation: Keep adaptive speech suppression/chaining and THEN logic; refine timing for speed/junction/BT delay; distance depletion bar and following step pill, confidence-aware progress.
  - Pass checks: Replay adjacent turns, motorway slip roads, wrong turn, GPS uncertainty, high speed and stopping; no stale/late/duplicate voice, correct UK units, no unsafe braking cue.

### Stage 14 — Bluetooth, audio management and universal music dock

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 40: Four Bluetooth modes and per-car delay** (App; Q06, Q07).
  - Implementation: Restore automatic, phone speaker, A2DP media, HFP/SCO where supported; per-car settings, configurable pre-roll/tail and stale prompt cancellation.
  - Pass checks: At least 10 head units where feasible; disconnect/reconnect, unsupported HFP, real call focus, stale reroute prompt, first syllable, radio restoration. KPI 16; never force unsupported modes.
- [ ] **Checkpoint 41: Audio ducking, podcast pausing and calls** (App; Q05, Q08).
  - Implementation: Intelligent music duck/spoken-word pause, manual controls, selectable call behaviour (visual/haptic or supported voice), resume only own interruption.
  - Pass checks: Music/podcast varied apps, actual calls, denial/lost focus, silence/stop, disconnection, restore focus promptly. KPI 17; no forced volume/control of unsupported apps.
- [ ] **Checkpoint 42: Universal collapsible music dock** (App; Q04).
  - Implementation: Permission-aware Android MediaSession controls with artwork/metadata, play/pause/skip; auto hide for manoeuvres and restore when appropriate.
  - Pass checks: App/session switching, podcast, paused/no artwork, permission denial, multiple sessions, near manoeuvre, accessibility, portrait/landscape; no obstructed instructions or notifications leaked.

### Stage 15 — Offline voice, parking, walking and intelligent arrival

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 43: Fully offline voice commands** (App; Q62).
  - Implementation: On-device recogniser and licensed local fallback; push-to-talk/host supported control, core commands, confirmation for ambiguity/significant actions, no cloud audio.
  - Pass checks: Airplane-mode Go home/find petrol/parking, avoid road, report, repeat, mute, ETA, end with confirmation; varied accents, 65dB cabin noise, feedback/passenger false actions, permission denied. KPI 28.
- [ ] **Checkpoint 44: Native pedestrian routing and park/walk/back** (App + Map; Q42, Q58).
  - Implementation: Native pedestrian graph/costing, verified suitable parking, confirmed park handoff, local pin and level/bay, walk to destination and back. Bluetooth disconnect one signal only.
  - Pass checks: Legal mapped parking/footways, underground, parked pin correction, disconnect while moving, offline walking return, accessibility/unknown capacity, persistence/deletion and no external dependency.
- [ ] **Checkpoint 45: Building-aware arrival and parking guidance** (App + Map; Q61).
  - Implementation: Retain known left/right announcement; adaptive final camera, verified building/entrance highlight, suitable parking and walk link; approximate location flagged.
  - Pass checks: Adjacent roads, opposite side, dual carriageway, large venue and ambiguous entrance; no premature arrival or wrong building, no assumed legal roadside stopping.

### Stage 16 — Adaptive layouts, Android Auto and instrument clusters

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 46: Mount-side ergonomics and responsive widescreen** (App; Q51, Q52).
  - Implementation: Per-car left/centre/right preferences, driver-side controls, responsive ~32/68 landscape split and mirrorable sidebar, foldable/tablet and existing fallback.
  - Pass checks: RHD/LHD, portrait/landscape, safe insets, fold states, font sizes and reachable controls; voice alternatives, stable camera and media/then/lanes/ETA not occluded.
- [ ] **Checkpoint 47: Android Auto parity and dynamic safe areas** (App; Q27, Q53).
  - Implementation: Shared guidance and permitted routing/vehicle/alert capabilities, host template constraints; both stable/visible callbacks and smooth native viewport adaptation.
  - Pass checks: DHU, actual head units, locked phone, disconnect/reconnect and host overlay/taskbar sizes; verify safe labels, routing cards/gestures, audio and supported actions; no noncompliant UI.
- [ ] **Checkpoint 48: Maximum supported instrument cluster** (App; Q54).
  - Implementation: Enhance trip/step/lane metadata; supported API-level cluster map and route, separate session lifecycle; no unsupported app-drawn custom controls.
  - Pass checks: DHU cluster plus compatible vehicles, multiple displays, start/loading/end, reconnection; no stale steps; fallback for older/no cluster hosts, policy conformance.

### Stage 17 — HUD and optional dashcam-lite

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 49: Normal and mirrored minimal HUD** (App; Q32).
  - Implementation: Opt-in normal/mirrored HUD with speed, known limit, next manoeuvre, distance, adjustable brightness; shared navigation and no dependency.
  - Pass checks: Normal/mirrored previews, daylight/night, settings and screen constraints, unknown limit/signal, no stale or excessive information; explicit off/default.
- [ ] **Checkpoint 50: Later optional dashcam-lite** (App; Q33).
  - Implementation: Default off rolling clip buffer (~2 min), local clip preservation/storage limits and explicit camera permission; suspend before guidance is degraded.
  - Pass checks: Permission/lifecycle, storage cap/eviction, clip preservation, privacy/no upload, hot phone and simultaneous navigation; repeat KPIs 8–10,19,26 before enabling.

### Stage 18 — Comprehensive qualification and release

Status: NOT STARTED (existing capabilities may already exist).

- [ ] **Checkpoint 51: Whole-system audit and release qualification** (App + Map; Q01, Q02, Q39, Q40, Q63).
  - Implementation: Close every decision and subrequirement using stage evidence; run whole integrated trip suite with original engine invariants, all enabled functionality, compatibility and rollback. Publish versioned 28-metric scoreboard and remaining limitations.
  - Pass checks: All 63 decision IDs traced to successful evidence, all 28 applicable minimum gates pass and all safety/privacy/correctness tests pass; stretch gaps recorded. Device road tests, AA, fault injection and no-key core; no release while mandatory evidence unresolved.

## Decision traceability

| Decision | Approved scope | Stage/checkpoint |
|---|---|---|
| Q01 | Independent routing engine | 01/01, 18/51 |
| Q02 | Independent map renderer | 01/01, 18/51 |
| Q03 | Independent live traffic; optional TomTom | 09/22 |
| Q04 | Universal music dock | 14/42 |
| Q05 | Intelligent ducking/podcast pause | 14/41 |
| Q06 | Four Bluetooth modes | 14/40 |
| Q07 | Per-car Bluetooth delay and stale cancellation | 14/40 |
| Q08 | Navigation during calls | 14/41 |
| Q09 | Speed and road-aware zoom | 11/30 |
| Q10 | Dynamic 3D pitch | 11/30 |
| Q11 | Camera smoothing | 11/30 |
| Q12 | Predictive curves | 08/31 |
| Q13 | Verified spiral lane guidance | 12/33 |
| Q14 | Progressive lane animation | 12/34 |
| Q15 | AI-assisted human lane verification | 12/32 |
| Q16 | Verified surface markings | 12/35 |
| Q17 | Optimised 3D/multilevel roads | 11/36 |
| Q18 | Map hierarchy/AMOLED | 11/37 |
| Q19 | Retain traffic colours; dashed closures | 09/23 |
| Q20 | UK motorway gantries | 12/38 |
| Q21 | Average-speed zones/manual measurement | 10/27 |
| Q22 | Adaptive voice timing | 13/39 |
| Q23 | Adaptive hazard and camera warnings | 10/28 |
| Q24 | Intelligent off-route detection | 05/13 |
| Q25 | Sensor fusion and optional OBD-II | 05/12 |
| Q26 | Adaptive frame pacing/thermal management | 03/07 |
| Q27 | Android Auto parity | 16/47 |
| Q28 | Verified local correction and upstream review | 09/24 |
| Q29 | Six vehicle profiles | 06/14 |
| Q30 | Road suitability/rat-run prevention | 06/17 |
| Q31 | 50+ stops and optional optimisation | 07/18 |
| Q32 | Normal/mirrored HUD | 17/49 |
| Q33 | Optional later dashcam | 17/50 |
| Q34 | Local diagnostics/replay | 01/02 |
| Q35 | Real-device performance benchmarks | 01/04 |
| Q36 | Independent offline search | 07/19 |
| Q37 | ETA separate offline/online benchmarks | 10/26 |
| Q38 | Offline pack and mobile data efficiency | 04/09 |
| Q39 | Measurable release gates | 01/01, 18/51 |
| Q40 | Seven permanent privacy/independence/cost rules | 01/01, 18/51 |
| Q41 | MLT v2 within independent renderer | 04/10 |
| Q42 | Five native advanced routing capabilities | 04/09, 06/15, 08/20, 08/21, 15/44 |
| Q43 | Adaptive dual-frequency GNSS/multipath | 05/11 |
| Q44 | Native HMM/Viterbi matcher | 05/13 |
| Q45 | Dual-rate zero-allocation critical rendering | 03/06 |
| Q46 | Proactive system-wide thermal management | 03/07 |
| Q47 | Storage-efficient atomic A/B updates | 02/08 |
| Q48 | Automatic journey saving/recovery | 02/05 |
| Q49 | ART Baseline Profiles | 01/04 |
| Q50 | Accelerated CI journey replay | 01/03 |
| Q51 | Mount-side layout and per-car memory | 16/46 |
| Q52 | Adaptive widescreen/mirrorable sidebar | 16/46 |
| Q53 | Android Auto dynamic safe areas | 16/47 |
| Q54 | Supported instrument cluster | 16/48 |
| Q55 | Adaptive sunlight mode | 11/37 |
| Q56 | THEN and distance-depletion bar | 13/39 |
| Q57 | Offline Block Ahead and detours | 09/25 |
| Q58 | Parking, walking, return to car | 15/44 |
| Q59 | Conditional access and charging zones | 06/15, 06/16 |
| Q60 | Vehicle-aware severe-weather advisories | 10/29 |
| Q61 | Building-aware arrival and parking | 15/45 |
| Q62 | Fully offline voice control | 15/43 |
| Q63 | Eight additional KPI gates | 01/01, 18/51 |

Q42 includes regional builds, time-dependent restrictions, curvature, complex-junction topology and pedestrian routing. Q59 includes access and charges. Stage 18 applies to every decision.

## 28 performance and release targets

Establish reproducible measurement conditions, actual device/OS, sample sizes, p50/p95/p99 and before/after data. These are targets, not current measured results. Frame targets apply to active guidance rather than lower-FPS cruise. Separate offline and online ETA; distinguish route computation from deviation detection, installed and rollback storage, and API vs hosting cost. MLT is conditional on demonstrated benefit. Controlled thermal tests must remain within device limits.

| KPI | Minimum | Stretch | Original checkpoint(s) |
|---|---|---|---|
| 1. Cold startup | <1.5 s | <0.8 s interactive | 4 |
| 2. Offline 100-mile route | <1.5 s | <0.5 s | 4, 14–18 |
| 3. Off-route reroute | <2.0 s | <0.8 s | 4, 13 |
| 4. Offline postcode search | <250 ms | <80 ms | 4, 19 |
| 5. Roundabout lane accuracy | ≥92% | ≥97% | 32–35 |
| 6. Online traffic ETA error | ≤8% MAE | ≤4.5% MAE | 26 |
| 7. Tunnel drift per km | <40 m/km | <15 m/km; <5 m with OBD | 12 |
| 8. Curve/UI frame pacing | ≥45 FPS; p95 <22 ms | 60 FPS; p99 <16.6 ms | 6–7, 30, 36 |
| 9. Battery drain/hour | ≤12% | ≤8.5% | 7, 50 |
| 10. Sustained device temperature | ≤41°C | ≤37°C | 7, 50 |
| 11. Full UK offline pack | ≤1.8 GB | ≤1.3 GB | 9–10 |
| 12. Online data use | ≤2 MB/h | ≤0.8 MB/h | 9, 22, 29 |
| 13. Rat-run rejection | ≥95% | ≥99% | 17 |
| 14. Average-speed accuracy | ±0.5 mph | ±0.2 mph | 27 |
| 15. Confirmed local override | <60 s active | <1 s; aim 24h submission | 24 |
| 16. Bluetooth clipped prompts | <2% | 0% observed | 40 |
| 17. Music focus release | <1.0 s | <0.6 s; zero stuck | 41–42 |
| 18. Privacy/tracking | 0 ad/analytics SDKs | 0 trackers; no account | All stages |
| 19. Crash-free drives | ≥99.8% | ≥99.95% | 5, 50–51 |
| 20. API cost/active user/month | <$0.002 | $0 aspiration | 1, 22, 29, 51 |
| 21. MLT tile decode vs MVT | ≤70% | ≤45% | 10 |
| 22. Render-loop GC pauses | <2/min | Zero avoidable per-frame allocations | 6 |
| 23. Urban GPS RMS error | ≤3.5 m | ≤2.2 m | 11 |
| 24. Parallel-road false snaps | <1% drive time | <0.1% | 13 |
| 25. Trip crash recovery | <2.5 s | <1 s | 5 |
| 26. Thermal events, controlled soak | 0 severe | 0 moderate | 7 |
| 27. Map update safety | Verified checksums | 100% atomic activation/rollback | 8 |
| 28. Offline voice accuracy | ≥90% | ≥96% at 65 dB noise | 43 |

## Closure evidence template

- Stage / checkpoints / decisions / status
- Exact app/map/improvements commits and compatible data releases; PR/build/APK IDs
- Change summary, test commands and pass/fail counts, CI/artifact links, real-device or road evidence
- Security/privacy/licenses, regressions, performance (before/after), rollback, unsupported hardware and unresolved gates
- Next action for every failed or unavailable check
