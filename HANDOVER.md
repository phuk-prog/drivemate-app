# DriveMate: handover for the next AI

Read this first. It says what DriveMate is, how the owner wants you to work, and where things stand. Update the "Where we are" and "Open items" sections whenever a pull request is merged.

Updated 20 December 2026 for PR #20.

## The project

- DriveMate is a UK driving navigation app for Android, being fully rebuilt from scratch in this public repo, **`phuk-prog/drivemate-app`**. All navigation code (GPS, routing, guidance, map drawing) is DriveMate's own.
- The owner is Peter (GitHub `phuk-prog`). He is in the UK, reads replies on his phone, and his test phone is a Pixel 8.
- Read `CLAUDE.md` (rules), `docs/ARCHITECTURE.md` (build order) and the step docs in `docs/`: `GPS.md`, `ROUTING.md`, `GUIDANCE.md`, `MAP.md`, `SCREENS.md`, `ONLINE.md`, `ANDROID_AUTO.md`, `DRIVE_FIXES.md`.
- If you can see Peter's claude.ai Project "Drivemate", two more sources apply. The doc `claude/drivemate-rebuild-brief.md` holds owner decisions and a progress log. The design canvas https://claude.ai/artifact/QvKDxabEBHQZRbew8weDXm holds the screen concepts, plus a "Round 3" row of mockups for the step 9 fixes. They are not in this repo.

## Owner decisions (summary)

- **Stack:** Kotlin and Jetpack Compose for the app; a shared C++ engine (so iOS could reuse it).
- **Data and map:** the Drivemate-map data and routing core, drawn by our own map renderer.
- **Themes:** Day, Night Blue, and Auto (by sunrise and sunset).
- **Car and platform:** cars only. Android Auto in v1. Android 14 and newer.
- **Units and voice:** yards and miles. The phone's built-in voice with UK wording.
- **Speed:** speed cameras from OpenStreetMap. Over the limit, the speed turns red and one chime sounds.
- **Online extras** (TomTom traffic, search, EV charging, parking; HERE search) are optional and work with the owner's own keys.
- **Traffic** colours the route line only; it does not reroute.
- **Driving view:** 3D, heading up.
- **Junctions:** a close-up at motorway and dual-carriageway exits.
- **Missed turns:** an instant, quiet reroute.
- **Arrival:** shows which side the destination is on.
- **Coverage:** routing for the whole UK; display maps by region.

## How to work with Peter

- Keep replies short and plain.
- Make the decisions yourself and keep going. Stop only when a step can't be undone and could reasonably go either way.
- His standing rule is "If there is a better way, do that." Choose the better approach even if it overrides an earlier decision, and say so with the evidence.
- When he sends screenshots and asks you only to analyse them, don't change anything until he says so.
- He writes quickly, by voice or phone typing. Read for the meaning, and ignore sentences clearly meant for someone else.

## Hard rules

- **Never push to `main`.** Make a branch, push it, open a pull request, and merge it once CI passes. If `gh` GraphQL is blocked, use REST: `gh api repos/phuk-prog/drivemate-app/pulls -f title=... -f head=... -f base=main`, then merge with `gh api -X PUT repos/phuk-prog/drivemate-app/pulls/N/merge -f merge_method=squash`.
- **No secrets in GitHub or the APK.** `app/debug.keystore` is a public test-only key, so every test APK installs over the last one. There is no release key.
- **API keys** (TomTom, HERE): Peter pastes them into Settings on the phone (Paste, Test, Remove). Never take keys in chat, and never put them in the repo or the APK.
- **Online services stay optional.** With no keys, the app must still plan routes, guide and search fully offline.
- **Engine:** `engine/` is C++20 with no third-party code (system zlib is OK). `app/src/main/cpp/` is the JNI bridge only; keep the logic in `engine/`.
- **Data:** map and routing data come from `phuk-prog/Drivemate-map`, which is read-only for us. Don't run its builds or workflows, or publish releases, without Peter's go-ahead. Reuse the existing formats.
- Units are yards and miles; wording is UK English.

## Tech facts

- **Android:** Kotlin 2.5.0, Jetpack Compose (BOM 2026.12.00), AGP 9.5.3, Gradle 9.9.4, compileSdk 37.2, targetSdk 36, minSdk 34, NDK 30.0.16248370. The app id is `com.drivemate.app`.
- **Local build:** `./gradlew assembleDebug lintDebug` (with `ANDROID_HOME` set).
- **Engine build:** `cmake -S engine -B build/engine -G Ninja && cmake --build build/engine && ctest --test-dir build/engine`. See the latest CI run for the current test count.
- **Engine tools** (in `engine/tools/`):
  - `dm_map_snapshot`: draws map pictures, with options including `--core`, `--to`, `--drive`, `--arrow-at` and `--arrow-len`;
  - `dm_guide_eval`: lists turn-by-turn steps for test journeys;
  - `dm_search` and `dm_search_eval`: search queries, and the search checks in `tools/search/checks.tsv`.
- **CI** (`.github/workflows/ci.yml`) has three jobs:
  - engine tests, plus an ASAN build;
  - routing and guidance checks on the real UK core: map pictures, and 17 known searches that must pass;
  - an Android build and emulator start check (`tools/ci/start_check.sh`).
- **CI artifacts:** `drivemate-test-apk` is the APK sent to Peter. `phone-screen` and `routing-report` hold the emulator screenshot and the routing results.
- **Routing:** the UK routing core is release 5, format 3 (`uk.dmcore`, 2.14 GB, plus the road details file `uk.dmcore.ways`). It downloads in the app, with Wi-Fi preferred but not required.
- **Search:** own index format (DMSRCH01), built by the "Search data" workflow (`.github/workflows/search-data.yml`). The app pins release `search-uk-20261220T073839Z` by SHA-256.
- **Map:** own OpenGL ES 3 renderer drawing PMTiles/MVT data (Shortbread UK region packs, UK overview `uk-base.pmtiles` fetched by Gradle and built into the APK).
  - It follows the car in 3D, heading up, with Day and Night Blue themes.
  - Labels are placed in the engine and drawn with Android fonts.
  - The phone and car maps are both fed through `MapFeed`.
- **App structure:** app-wide state lives in `DriveMateApp`. A location foreground service (`NavigationService`) keeps guidance running with the phone locked. Android Auto uses the Car App Library (`app/src/main/java/com/drivemate/app/car/`).

## Where we are

Build steps 1 to 8 are all done and merged (PRs #1–#15):

1. skeleton
2. GPS: own Kalman filter and route matcher
3. routing
4. guidance: UK wording, roundabouts, lanes, rerouting, voice
5. map display
6. screens and offline search
7. online extras: TomTom traffic on the route line, online search, nearby fuel/parking/EV, HERE
8. Android Auto

**Step 9 (PR #16, merged 20 Dec):** fixes from Peter's first real drive (Coppull, M61, M65). Details are in `docs/DRIVE_FIXES.md`:
- **Motorway exits:** a slip-road icon; junction numbers read from the map packs' junction labels (`dm::map::TileJunctions`); a blue or green sign on the card; no "onto the M61" when leaving the M61.
- **Roundabouts:** the real arms and exit drawn on the card and in Android Auto (`Step::ringArmsDeg`, `ringExitDeg`).
- **"Then" line and exit counter:** shown only when near.
- **Late roundabout prompt:** said on entry if the instruction was missed.
- **Map:** the turn arrow goes round roundabouts to the exit; smooth route joins; bigger arrow on fast roads; closer zoom at exits; labels kept off the arrow and the cards; brighter night palette; building outlines; names on short streets.
- **Auto theme:** switches by sunrise and sunset, calculated offline (`dm::sunTimes`).
- **Home:** flat, zoomed-out view with + and − buttons, slim chips, a sliders Settings icon, and a strip with the current road and the sunset time.
- **Search:** postcodes are named by their nearest town.

**Step 10 (PR #18, merged 20 December)** Peter reported taking an earlier turn when a lane panel appeared 18 miles before the decision. Screenshots are independent and may include deliberate detours. Do not infer a continuous trip or traffic delays from them.

**Normal lane guidance.** Peter wants guidance for the next decision, including when staying on the current road. Show keep-left or keep-right instructions and highlight the usable lane or lanes, including the second or third lane where mapped. A later turn must never make an earlier exit look like the one to take.

- Where lane data is available, phone lane arrows appear within 1 mile on motorways, 880 yards on other roads limited to at least 50 mph, and 300 yards elsewhere. Earlier fast splits and mapped through lanes get their own steps. Never invent lane numbers or an uncertain roundabout exit.
- All distances below one mile use yards on phone, Android Auto and in speech. Automated tests cover every whole yard below a mile and the change to miles.
- Compact motorway cards distinguish the motorway being left from the target. Improved roundabout destinations, map contrast, camera tilt and zoom, status bar, mute and temporary overview.
- Advance notice of a mapped lower limit within 200 metres. This is offline data and cannot verify a live gantry. Missing traffic is labelled unavailable.
- In-drive ETA uses a separate timeline with provisional speed and turn allowances. Do not modify the route's original elapsed times for this. Doing so caused 3 false reroutes in 205 simulations. PR #20 applies the same ETA timeline to route previews.

**Verification for PR #18.** The final run passed the engine checks, UK routing checks and Android 14 startup. All 205 simulated drives reached arrival with zero false reroutes. Of 7,017 steps, 6,996 were spoken before the junction. These results do not verify every lane diagram or spoken lane number.

**Step 11 (PR #20)**

- Normal lane guidance now includes spoken lane numbers on marked approaches and Android Auto lane images with direction metadata. Continue past earlier exits. Do not infer lane numbers for unknown markings.
- The 21 missed prompt cases in PR #18 were reviewed. Repeated through steps at a single split are combined. Passing near a destination on a different carriageway must not end guidance prematurely. A turn within 30 metres of departure is shown in the phone and car preview before Go. See the UK CI job for the prompt timings and recorded drive outcomes.
- The phone has a separate branch diagram, a road-ahead list in Overview and a planned versus elapsed time comparison at arrival. The preview and navigator now share the base ETA calculation. Traffic reports with missing delay are treated as unavailable.
- The phone and car map support pan and pinch, with automatic recentring. First launch offers location and voice setup. On Home, press and hold to save numbered addresses or the endpoints of one directional average-speed section before driving. See `docs/SCREENS.md` for coverage limits. The existing UK offline street index does not provide nationwide house-number coverage.
- The Android 14 CI job runs device tests for lane thresholds, the car lane image and direction data, and a sample traffic response. It checks first launch, Settings and GPS. It cannot validate car host layout or a live traffic key.

## Open items and next steps

None that can be done without a phone.

## Separate backlog

- Google or Mapbox integration is optional and outside the agreed work.
- **Routing data reference only.** Direction-specific lane arrows on two-way roads were an older idea. Only format 3 is published. Format 4 records way direction, but an earlier build was missing 619 roads, mostly in York city centre. The cause is unresolved. Tools are in `phuk-prog/drivemate-improvements/tools/routing_core`. Do not build or publish new routing data without Peter’s go-ahead.

## Older work (for background only)

Before the rebuild, the work was in `phuk-prog/drivemate-improvements` (old Java app, staged plan, scorecard comparing DriveMate with OSRM, GraphHopper, Valhalla, OsmAnd and Organic Maps). That repo is no longer where the app is built. Its routing-core tools and scorecard data are still useful as references.

## Review fixes (PR #21, merged 20 Dec 2026)

- Release build now uses `app/proguard-rules.pro` (keeps JNI native methods) and CI runs `assembleRelease`, so shrinking breaks fail CI.
- CI sets `versionCode` from the run number (`-PdmVersionCode`); local builds keep 1.
- Removed the per-change `Log.w` of map file paths in `MapFeed`.
- Still open from the APK review: keys stored in plain SharedPreferences; TomTom/HERE keys in query strings; `MapPacks` reads a moving `map-packs-latest` catalogue with no pinned hash; the 74 MB map asset is most of the APK.

## Bundle 1: turn guidance (started 20 Dec 2026)

Targets are in the project doc `claude/drivemate-targets-research-2026-12-20.md`.

Baseline on `main` (f5be3f5-era numbers, re-run 20 Dec):
- Guidance on 205 routes: 0 failed; roundabout exits 100% agree with the previous app; turn side 99.1%.
- Simulated drives: spoken before the junction 6937/6941 (99.9%); median lead 6.6 s; 0 false reroutes; 205/205 arrivals; 7 prompts under 1.5 s apart; 4 missed decisions.

This PR (`feature/turn-guidance`):
- Junction prompts now wait for the gap after the previous prompt, unless the junction is within 2 s. Prompts under 1.5 s apart: 7 → 1. Spoken before the junction unchanged (6937/6941). Missed decisions unchanged (4).

Open in this bundle: the four remaining missed decisions (two at the start of a route, one mid-route, one in a long route); the duplicate instruction "Turn right onto the A1307" repeated at a split (drive eval counts a skipped repeat as missed, so decide the metric first); lanes on two-way roads (needs routing format 4); junction numbers (needs map build); preferred lane (not built).

### Bundle 1, second change (`feature/turn-guidance-start`)
- A route that starts at a junction (first manoeuvre within 50 m) now says that manoeuvre as the start prompt, not "Head …", so the junction is not missed.
- Result on 205 simulated routes: spoken before the junction 6939/6941 (was 6937/6941); two of the four missed decisions gone. Prompts under 1.5 s apart still 1. 0 false reroutes; 205/205 arrivals.
- Left open on purpose: an identical instruction repeated at a split ("Turn right onto the A1307" twice, 1 in 205 routes). Skipping it would change what the eval counts as spoken, so it needs a decision on the metric first.

### Bundle 1 finished (`feature/turn-guidance-finish`)
- Chained prompts name the road in the second "then" instead of "then right again" (`Navigator::spoken`).
- An identical instruction is not repeated at the same junction (a split into two steps); not suppressed for the repeated "Stay on …" steps along a motorway.
- Simulated drives, 205 routes: spoken before the junction 6941/6941 (100%, was 6937/6941). Prompts under 1.5 s apart: 1. 0 false reroutes. 205/205 arrivals.
- Eval: a chained "then" credits each step it names; an identical repeat at the same junction counts as heard.
- Guidance comparison, recorded-trace drives and engine tests all pass.

Blocked, need Peter's go-ahead (handover rule: no new routing data without it):
- Lanes on two-way roads: needs routing core format 4 published.
- Junction numbers in the guidance road-details file: needs the map build. (The app already shows junction numbers from the map packs; step 9.)

## Bundle 1: complete (PR #25). Bundle 2: started (`feature/warnings`)

Bundle 1 is complete. Items that needed new routing data are in bundle 9, blocked until Peter's go-ahead. GPS and off-route warnings are in bundle 3.

Bundle 2 (warnings), first change: speed camera warnings.
- Each speed camera on the route is announced once, "Speed camera ahead", about 15 s ahead (150 to 400 m), and only when the prompt gap allows (`Navigator::cameras`).
- Simulated drives, 205 routes: 233 of 233 cameras warned. Junction prompts unchanged: spoken before the junction 6941/6941; 0 false reroutes; 205/205 arrivals.

Still open in bundle 2: speed limit changes (no alert when the limit drops); a status chip on the driving screen for offline or live data (only GPS-lost is shown today); a limit on alerts per drive (camera warnings average about 1 per route in the test set). Average-speed zones already show on the driving screen.

### Bundle 2 (warnings): second batch (`feature/warnings-finish`)
- Lower speed limits are announced once, "Speed limit N miles per hour ahead", 10 to 200 m before the change, for drops from 40 mph or more. A drop with a junction closer than the change plus 50 m waits for the junction prompt.
- Simulated drives, 205 routes: lower limits announced 1037 of 1527 drops (fast-to-slow, 40 mph+). Cameras still 233 of 233. Spoken before the junction 6941/6941. Prompts under 1.5 s apart: 1. 0 false reroutes; 205/205 arrivals.
- Open: about a third of the drops still have no voice, because a junction sits at the change. Fix: join the limit into the junction prompt ("…, speed limit 30").
- Driving screen: a status line says "Live traffic on" or "Offline: maps and guidance on the phone" (`DriveScreen`; the Android side is checked by CI only, no SDK here).
- Item 12 (road-ahead rail with distances to cameras and limits) is still open: the card shows the next two steps only. It needs the upcoming cameras and limits passed to the UI.
- Limit warnings average about 5 per route in the test set, all 40 mph+ drops; small urban steps (30 to 20) are on screen only.

### Bundle 2: finished (`feature/road-ahead`)
- Road-ahead: the driving screen shows the nearest speed camera ahead with its distance, and how many are ahead within 2 km ("Speed camera in 400 yds (3 ahead)"). Engine fields `nextCameraM` and `camerasAhead` are appended to the state array (indices 22 and 23).
- A lower limit just after a junction is said in the junction prompt ("…, speed limit 30 miles per hour ahead"), once.
- Simulated drives, 205 routes: lower limits announced 1331 of 1527 drops (87%, was 1037); cameras 233/233; spoken before the junction 6941/6941; prompts under 1.5 s apart: 1; 0 false reroutes; 205/205 arrivals.
- Left open (low value): the remaining 13% of drops are short approaches where the 10 to 200 m window closes before a prompt is free. Tighter gaps would cost prompt spacing.
- The Android side (road-ahead text, state fields) is checked by CI build only.

### Bundle 3 (GPS): trace recording (`feature/gps-trace`, item 24)
- Settings → Drive logs (for testing): "Record GPS while the app runs" (off by default). While on, every raw GPS fix goes to a CSV in the app's private storage (`traces/drive-<time>.csv`), with the same first seven columns as the scorecard's recorded drives (`t,lat,lon,acc,speed,bearing,fix`).
- "Share latest drive log" sends the newest file through the system share sheet (FileProvider, authority `com.drivemate.app.traces`).
- To replay a real drive: copy the file into `engine/tests/data/traces/` with an endpoint line in the scorecard table, then run `dm_drive_eval … traces`. The replay checks reroutes and arrival; it has no true path, so it cannot score position error.
- 
### Bundle 3 (GPS): off-route and GPS warnings (item 13)
- Location switched off during a drive: the driving screen shows "Location is off: turn it on to keep your place" and the app says it once (GPS source watches PROVIDERS_CHANGED and checks `isProviderEnabled` every second).
- Permission taken away during a drive: "Location permission is off: allow it in Settings", said once.
- These replace the generic "No GPS signal" line while they apply. Not yet shown on the Android Auto screen.

### Bundle 3 (GPS): item 23 and item 32 (simulated)
- Item 23: GPS updates now use the LocationRequest API with a main-thread executor (no deprecated time/distance form).
- Item 32 (battery), simulated only: the 205 simulated routes (about 204 simulated drive hours, about 1 fix per second) ran in about 4 s of CPU in total, including route planning. So the engine's share of the drain per one-hour drive is at most about 20 ms of CPU. This is an upper bound, not a battery figure.

### Bundle 4 (map and display): items 18–22 and 33
- Item 18 (frame rate): Settings → Drive logs shows the map's frames per second and slowest frame over the last 5 s. Target: no frame over 33 ms (30 fps or better) on a Pixel 8 while driving.
- Item 19 (labels readable day and night): checked by WCAG contrast, passes. Day road names 12.8:1 on land and 14.9:1 on the halo; day place labels 8.3:1 and 9.6:1. Night road names 15.4:1 and 16.7:1; night place labels 10.9:1 and 11.8:1. All above the 4.5:1 AA minimum.
- Item 20 (offline with no signal): routing and search run offline already. Outside a downloaded region the map shows only main roads. Needs map data, so it waits for bundle 9.
- Item 21 (dark mode): Night Blue theme and the sunrise/sunset Auto theme already exist.
- Item 22 (battery of the map): not changed. The GL view redraws continuously (RENDERMODE_CONTINUOUSLY). Needs a phone to measure, so it is off the open list.
- Item 33 (pan and pinch-zoom): already in the map (detectTransformGestures).

### Bundle 5 (online and traffic): items 15–17, checked
No code change needed. Checked against the targets in the research doc:
- No keys, everything offline still works: search uses the offline index first; nearby places come from the offline map and say "add a TomTom or HERE key" when there is no key; routing and guidance never call a service. The emulator start check runs without keys.
- Traffic every 3 minutes: the loop fetches when the route changes or after 180 s, and checks every 15 s (`DriveMateApp.trafficLoop`).
- Route line updates straight after a refresh (no extra delay).
- Online search: offline results show at once, online results follow after a 450 ms pause, with an 8 s network timeout. A new query cancels the old one, so stale results don't appear.

### Bundle 6 (voice and Android Auto): items 25–27
- Audio focus (fix): the voice code said other audio ducks while a direction is spoken, but it never asked for audio focus. Now it requests transient may-duck focus while any direction is speaking and releases it when the last one finishes (or is stopped, or the voice is muted). Kotlin only; CI builds it.
- Checked, no change: no animation on the driving or car screens (rule SA-1); no microphone use, so no microphone permission needed; car screens use the same label palette as the phone (contrast checked in bundle 4).

### Bundle 7 (settings, data and downloads): items 28–31
- Resume and checksums (item 28): already in routing core, search data and map packs (Range requests; SHA-256 checks).
- Free-space check (item 29): now in all three. Search data was missing it. Checked against the published search release: the index unpacks to 94,106,696 bytes; the check needs the rest of the download, that unpacked size and a 50 MB margin.
- Storage (item 30): the offline card shows what the routing and search data take, and has a delete button (two taps; refused during a drive). Map packs already had delete. Re-download is needed after delete.
- Keys encrypted (item 31): TomTom and HERE keys are now stored encrypted with an AES key in the Android Keystore (`data/SecretBox.kt`). Keys saved before this change are encrypted on the next start. A key that cannot be decrypted (for example after a restore to another phone) reads as blank, so it has to be pasted again.
- Kotlin only: CI builds and starts the app.

### Bundle 8 (quality, performance and release): items 34–36
- Routing speed (item 34): the 1 ms target is met on warm data. CI reports 1.4 ms per journey (1,000 journeys). Here the same run measured 1.7 ms after a warm-up. The first run on a cold cache was 116 ms on average (slowest 4.9 s), because the 2.14 GB routing data came off disk.
- Crash log (item 35): the last crashes are kept on the phone (`crash/last-crash.txt`, about 60 KB at most), with app version, Android version and phone model. Nothing is sent anywhere. Settings → Drive logs has "Share crash log" when there is one.
- Size budget (item 36): CI fails if the release APK is over 150 MB (prints its size). Release build already in CI (PR #21).

### Simulated tests: turn scoring against the true path (`drive_eval traces`)
- The 15 scorecard drives are simulated: one fixed GPS accuracy per drive (9, 4.5 or 6 m), one fix a second, speeds in whole tenths. They are simulated phone GPS on other routers' paths, not recorded phone drives.
- The trace replay now scores guidance against the true path in each drive: a junction counts when the true car came within 15 m of it before any reroute. On the 24 junctions on the clean drives: 100% had the instruction spoken before the car got there (median lead 7 s), and 24 of 24 turns (30 degrees or more, roundabouts left out) went the way the car went. The wrong-turn drives are left to `trace_eval`.
- Open finding (not changed): two of the five clean drives reroute. The roundabouts drive reroutes 6 s in, the city drive twice. Either DriveMate's plan starts differently from the path the car took, or the planner chooses other legal roads. Needs a look at the start and first junction.
- The 205 synthetic journeys still use a simulated car on DriveMate's own route. No real drives exist for them.

### Test metrics and baseline (`tools/ci/check_metrics.py`)
- `dm_drive_eval` (synthetic and traces) prints `METRIC name value` lines, and names the three tightest prompts (journey and step).
- CI pipes both drive runs to `drives.out` and runs `check_metrics.py` against `tools/ci/baselines/drive.json`. It prints each metric as BETTER, SAME or WORSE, and fails only on WORSE beyond the tolerance (MISSING fails too).
- After a reviewed improvement, run `python3 tools/ci/check_metrics.py drives.out tools/ci/baselines/drive.json --update` and commit the baseline.
- Current baseline: synthetic 100% of 6,941 steps spoken before the junction, 0 false reroutes, 205/205 arrivals. Traces: 24/24 junctions, 4 clean-drive reroutes, 49 reroutes on the wrong-turn drives.
- Findings from the metrics, not yet acted on:
  - The tightest synthetic prompt is 0.3 s before the junction (short route, step 1). Worth a metric of the tightest step-1 prompt and a fix to the start prompt timing.
  - Clean-drive reroutes (4) are the largest real-data issue; they are held at 4 by the baseline, not fixed.
  - Route planning time is not a CI metric. Adding one needs a tolerance, since CI runners are noisy.
