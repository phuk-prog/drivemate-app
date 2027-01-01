# S01.01 — product discovery and coverage ledger

All **910 tracked blobs** from three source-pinned, non-truncated recursive trees are accounted for by path and blob identity. The ledger includes **687** source, runtime asset, config, pipeline or relevant documentation candidates, retains the 626 initial fresh inventory candidates, and records 61 additional candidates. The other 223 legacy test/developer-tool paths, existing workflows, or non-runtime metadata are counted only, excluded from fresh test inputs, untouched. No content of historical suites or fixture expected values was read or exercised. The alternate implementation is a source/comparison lead, never independent truth or a substitute app under test.

scope-ledger.tsv records repo, class, primary stage, cross-stage dependencies, path, blob SHA and byte size; IDENTIFIED_ONLY means a source candidate, not tested or proven reachable. scope-summary.json accounts for each pinned tree. scope-verification.json is the fresh exact accounting check. Initial manifest declarations remain in ../source-inventory.json: primary main manifest 21 permission declarations and 10 declared components; release manifest one declaration; alternate manifest 10 permissions and six declared components. These are declarations, not effective merged permissions or reachable runtime components. Effective build and behavior verified in owner stages. Debug keystore is a path identity only, no key or credential contents accessed.

Candidate feature owner below provides a human-readable entry point. The full file ledger owns every in-scope candidate; later stages refine reachability and test coverage without treating initial names as proof. Each stage must map its files and features to fresh tests, justified not-applicable, or explicitly blocked. Do not start those tests during S01.

| Family ID | Scope and example production entry points (pinned primary repo) | Owner |
|---|---|---|
| FAM-01 | Build variants, runtime start, onboarding capability and package/manifest identity; MainActivity, DriveMateApp, MainScreens, Gradle/native build | S01 / S07 / S08 |
| FAM-02 | Offline UK map releases, regional map packs, overview, tiles, catalogue, format/geometry decoding, compression; MapPacks, MapUpdates, pmtiles, mvt | S02 |
| FAM-03 | Data imports, map generation/compiler, OSM/boundary provenance, download integrity, data pins, regional coverage/seams and update/recovery; map tools and release pins, CoreDownloader | S02 |
| FAM-04 | Routing core graph topology / turn attributes, timed roads, roadside/camera/lane/parking/charger/door/spot/rule packaged assets and indexing (not independent ground truth) | S02 / S03 / S05 |
| FAM-05 | Search index and address/geocoding corpus/format, place/road data, houses and landmarks; SearchData, Search, search_index, houses | S02 / S07 |
| FAM-06 | Route planner, directed graph, snapping, endpoints, via points, alternatives, vehicle/goals and avoidance settings; Planner, RoutingCore, RouteGoal, DrivingChoices | S03 |
| FAM-07 | Access, time/weather/vehicle context rules, turn bans, legal routes; RoadRules, timed_roads, routing_core | S03 |
| FAM-08 | Route ETA/distance, traffic cost, journey costs and energy goal model; trip_time, energy, RoadTraffic, JourneyCost | S03 / S07 |
| FAM-09 | GPS, GNSS, motion/sensors, stale fixes and accuracy, background source delivery and mock/replay trace; GpsSource, SignalSource, MotionSource, gps_filter, gnss_quality | S04 |
| FAM-10 | Map matching, heading, parallel roads, wrong-way, tunnels, re-acquisition and route progress; route_matcher, blind_tracker, road_tracker, wrong_way | S04 / S05 |
| FAM-11 | Journey lifecycle: start, preview, pause/resume/stop, progress, waypoint and destination arrival; MainPreview, MainDrive, NavigationService, DriveController, TripKeeper | S05 |
| FAM-12 | Re-route triggers and alternatives, trip continuity, free driving, off-route/rejoin; RoutingController, RoadBlocks, Corridor, FreeDriveController, free_drive, navigator | S05 |
| FAM-13 | Maneuvers/turn instructions, lanes, signs, exits, roundabouts, junction images, route progress semantics; guidance_*, lane_signs, lanes, turn_count, navigator_say | S05 / S06 |
| FAM-14 | Map render, camera, follow, gestures, layers, markers, overlays, tile graphics, names, heights, junctions, label collision/readability; MapEngine, MapSurface, drive_map, camera, labels | S06 |
| FAM-15 | Driver cards/display layout, route rails, trip info, speed warning, road names/codes, HUD, day/night and accessibility; TurnCard, DriveScreen, DriveText, SpeedAndTrip, HudScreen, Sunlight, Theme | S06 |
| FAM-16 | Spoken guidance and tone timing, voice settings, listener and music interactions; Voice, navigator_say, VoiceControl, Tones, Commands, MusicStrip, MusicAccess | S05 / S06 / S07 |
| FAM-17 | Android Auto/car navigation, map, search, preview, places, fuel and menu, connection; DriveMateCarService, NavScreen, CarMap, Car*Screen, CarConnectedReceiver | S06 / S07 |
| FAM-18 | Search UI, saved destinations, favourites, home/work, contacts, offline search; SearchScreen, MainPlaces, Contacts, NavAsk, Landmarks | S07 |
| FAM-19 | Trip planning, history, GPX/import/export, saved routes, records, travel costs, alarms and reminders; TripsScreen, TripBook, Gpx, GpxRoute, DrivingRecord, TripAlarm | S07 |
| FAM-20 | Nearby parking, pay-later workflow, fuel, prices, EV/charging, range, vehicle and costs; NearbyScreen, CarParks, Charging, FuelPrices, EvRange, PayLater, ParkedCars, Vehicle | S07 |
| FAM-21 | Traffic/live hazards, provider integrations, road reports and road review, weather/sun glare; Online, Here, TomTom, Tfl, NationalHighways, LiveTrouble, SharedReports, Weather, RoadReviewScreen | S07 / S03 / S08 |
| FAM-22 | Walking, doors/access paths, pedestrian directions and off-car; WalkScreen, WalkPaths, walking, Doors | S07 |
| FAM-23 | Dashcam service, knocks, recordings/files, camera and microphone consent; Dashcam, DashcamFiles, DashcamService, Knock, DashcamCard | S07 / S08 |
| FAM-24 | Settings/onboarding options, display modes, notification/widget/shortcuts, quiet drive, leave widget, arrival/exit logs, voice control; Settings, SettingsScreen, SettingsCards, Notices, LeaveWidget, Shortcuts | S07 / S08 |
| FAM-25 | In-app diagnostics, replay and built-in TestDrive product surface (not historical audit oracle); DriveLog, ReplayScreen, TestDrive, TraceRecorder | S07 / S04 / S08 |
| FAM-26 | Privacy, secrets, backup/restore, data retention and permissions, provider keys, file sharing; PrivacyReport, SecretBox, Backup, Http, KeyUse, manifest FileProvider and services | S08 |
| FAM-27 | Background/foreground/lifecycle, crash and state recovery, offline resilience, network/timeouts, device fragmentation and display/energy performance; CrashLog, Ready, MainWatch, NavigationService, app and native build config | S08 |
| FAM-28 | Cross-feature integrated journeys, independent held-out scenarios and release identity/signature, traceability/coverage closure | S09 |

Required scope review at each stage: confirm file/manifest entry point and whether actually reachable under pinned build/permission/profile/state; discover unlisted dynamic features and dependencies; append explicit test or disposition for every feature and variant. Current inventory does not assert complete runtime feature discovery. Excluded developer tools are never reused as test helpers, even if their output would be convenient. No removal is implied by exclusion.

## Reproduce provenance accounting
Obtain the three recursive tree JSON responses for exact tree SHAs in pinned-baselines.json using authorized GitHub access, normalize each to a JSON object with repo, sha, tree, truncated and blobs array (path, sha, size of blob only). Do not fetch excluded file contents. Run catalog_scope.py with --trees the three normalized responses, --initial audit-cleanroom/source-inventory.json, --folder a new scratch output directory. Compare deterministic ledger/summary and run verify_catalog.py. Only fresh catalogued source path evidence persisted; excluded historical test paths not copied into new ledger. Source code not necessarily all inspected in S01; deeper work locked.
