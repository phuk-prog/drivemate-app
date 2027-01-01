# DriveMate fresh single-drive benchmark — reviewed report (122 targets)

Run: [53207573372](https://github.com/phuk-prog/drivemate-app/actions/runs/53207573372) · benchmark commit `8dcf01559108ab9b1b5d09ebfb45e77c7fbec3d8` · [raw evidence artifact](https://github.com/phuk-prog/drivemate-app/actions/runs/53207573372/artifacts/18429311280).

**PASS 33 · FAIL 19 · NOT MEASURABLE 70**

The workflow failed during the sole active navigation journey because the Android emulator console connection to TCP port 5554 was refused. No extra journey was attempted. The underlying cause is not established; the available evidence does not establish an application crash. Only the new run’s evidence was used. No production app source changes were committed.

- Planned fixture: Milton Keynes, 1,883.745 m, 158 samples, two intended missed turns.
- Actual: one GO attempt; one confirmed active journey; 2 submitted GPS commands along 12.0 m of sampled fixture, but **no independent confirmation that the second coordinate was delivered**. Three raw app GPS callbacks during active navigation were all at the starting coordinates; four guidance states, zero reroute requests, no arrival.
- One planned one-second sample interval; second GPS command took 48,315.3 ms before returning. The trajectory was aborted before the third completed command. Completed drive duration is not measurable; last observed active navigation state 3.675 s after active marker.
- One initial route-snapshot event (105 points, ten steps) but route file extraction failed after disconnection. No intended missed-turn junction, GPS interruption or network interruption was reached in the active drive. Stationary offline probes verified network disconnected and subsequently restored before GO.
- Raw artifact SHA-256: `7fbffb3c10f6e4bced1e8eeaafdda7471a91bd715aff4aae2752675d389e6942`.
- Automatic artifact report: 32 PASS, 20 FAIL, 70 NOT MEASURABLE. Review changes ID 8.03 only: the first 186.658 ms cold query is not the cached/repeated query; the second identical query returned in 1.679 ms (PASS on repeat-query proxy, no explicit cache-hit marker). Clarifies unavailable ANR log and ETA measurement scope without changing their statuses.
- PASS/FAIL apply only to fresh observed samples, instrumented debug APK on emulator. Direct software probes are not additional navigation journeys, not hardware measurements or estimates of population reliability. A single partial journey cannot establish percentage reliability.

| ID | Target | Threshold | Result | Actual / observation | Evidence / reason |
|---|---|---|---|---|---|
| 1.01 | Cold start first frame | <=800 ms | FAIL | 3880.000 ms | cold-launch.txt: Android am start -W TotalTime, initial activity display measured on the instrumented debug build. |
| 1.02 | Cold start interactive | <=1200 ms | NOT MEASURABLE | — | No independently synchronized touch-ready frame; Android TotalTime measures initial display only. |
| 1.03 | Warm start | <=300 ms | FAIL | 1614.000 ms | warm-launch.txt: Android WARM startup initial display. |
| 1.04 | Hot start | <=150 ms | NOT MEASURABLE | — | No Android-reported HOT lifecycle launch. |
| 1.05 | Resume | <=200 ms | NOT MEASURABLE | — | No valid HOT/background resume timing. |
| 1.06 | Button response | <=30 ms | FAIL | 1733.533 ms | Observed button callback to resulting screen composition commit; n=2, visual presentation not directly timed. |
| 1.07 | Open search | <=100 ms | FAIL | 1733.533 ms | DM_BENCH ui_action → matching Compose screen commit (not physical display); n=1. |
| 1.08 | Open settings | <=100 ms | FAIL | 915.923 ms | DM_BENCH ui_action → matching Compose screen commit (not physical display); n=1. |
| 1.09 | Route overview | <=200 ms | PASS | 49.326 ms | DM_BENCH map request 'overview' → first completed GL rendering callback, coalesced changes; n=2, median 33.159 ms; largest observed sample, not a population percentile. |
| 1.10 | Map style switch | <=300 ms | PASS | 43.192 ms | DM_BENCH map request 'style_request' → first completed GL rendering callback, coalesced changes; n=1, median 43.192 ms; largest observed sample, not a population percentile. |
| 1.11 | State restoration | <=500 ms | NOT MEASURABLE | — | No verified restoration of previously persisted navigation/UI state across a lifecycle interruption. |
| 2.01 | Local route | <=300 ms | FAIL | 701.146 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=3; metres=2644.428721118597; points=210 / sample=2; options=3; metres=2644.428721118597; points=210 / sample=3; options=3; metres=2644.428721118597; points=210; n=3, median 20.584 ms; largest observed sample, not a population percentile. |
| 2.02 | Regional route | <=600 ms | FAIL | 2537.847 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=2; metres=71734.04985491664; points=2594; n=1, median 2537.847 ms; largest observed sample, not a population percentile. |
| 2.03 | National route | <=1000 ms | FAIL | 5975.687 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=3; metres=570349.3713590407; points=13932; n=1, median 5975.687 ms; largest observed sample, not a population percentile. |
| 2.04 | Long-distance route | <=1500 ms | FAIL | 5627.028 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=2; metres=1143377.68569328; points=25510; n=1, median 5627.028 ms; largest observed sample, not a population percentile. |
| 2.05 | Alternative routes | <=1000 ms | PASS | 702.196 ms | Direct on-device planner returned multiple route options; n=3, median 20.944 ms; largest observed sample, not a population percentile. |
| 2.06 | Add waypoint | <=500 ms | PASS | 78.571 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=1; metres=2789.1074882754433; points=222; n=1, median 78.571 ms; largest observed sample, not a population percentile. |
| 2.07 | Remove waypoint | <=300 ms | PASS | 8.027 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=3; metres=2644.428721118597; points=210; n=1, median 8.027 ms; largest observed sample, not a population percentile. |
| 2.08 | Change waypoint | <=500 ms | PASS | 36.802 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=1; metres=1713.8503859349519; points=222; n=1, median 36.802 ms; largest observed sample, not a population percentile. |
| 2.09 | Route decoding | <=20 ms | PASS | 7.188 ms | On-device Planner native-route options decoding, includes option metadata and rule decoding; n=13, median 0.440 ms; largest observed sample, not a population percentile. |
| 2.10 | Route rendering | <=100 ms | PASS | 85.355 ms | DM_BENCH map request 'route_redraw' → first completed GL rendering callback, coalesced changes; n=3, median 50.757 ms; largest observed sample, not a population percentile. |
| 2.11 | Offline local route | <=500 ms | PASS | 3.789 ms | On-device debug APK direct software-operation probe (not UI end-to-end): sample=1; options=3; metres=2644.428721118597; points=210; n=1, median 3.789 ms; largest observed sample, not a population percentile. |
| 2.12 | Valid routes | >=99.99% | NOT MEASURABLE | 10/10 routes returned valid basic geometry | Small set of fresh local/regional/national/long/waypoint probes; no statistical reliability or independent road legality inference. |
| 2.13 | Illegal route defects | 0 | NOT MEASURABLE | 10/10 route probes returned geometry | No independent restriction/one-way validation across the returned road sequences. |
| 3.01 | Missed-turn detection | <=1000 ms | NOT MEASURABLE | — | No independently timed route departure and matching off-route event. |
| 3.02 | Off-route confirmation | <=1000 ms | NOT MEASURABLE | — | No paired native off-route/due timing. |
| 3.03 | Reroute calculation | <=500 ms | NOT MEASURABLE | — | No isolated active-reroute native plan span. |
| 3.04 | Reroute rendering | <=100 ms | NOT MEASURABLE | — | No proven reroute-to-frame event pairing. |
| 3.05 | Guidance update after reroute | <=100 ms | NOT MEASURABLE | — | No paired native reroute success and guidance commit. |
| 3.06 | Complete reroute | <=2000 ms | NOT MEASURABLE | — | No independently timed complete departure-to-map/guidance sequence. |
| 3.07 | Offline reroute | <=1000 ms | NOT MEASURABLE | — | No completed reroute during a verified offline interval. |
| 3.08 | Reroute success | >=99.99% | NOT MEASURABLE | 0 native successes / 0 requests; 0 navigation-state reroutes | One fresh journey; insufficient for 99.99% population reliability. |
| 3.09 | False reroutes | <=1 per 1000 miles | NOT MEASURABLE | 0 state reroutes | No independent false-reroute classification or 1,000-mile exposure. |
| 3.10 | Repeated reroutes | 0 | NOT MEASURABLE | 0 state reroutes, 0 snapshots | No independent adjudication of necessity; identical or repeated events do not alone prove an unnecessary reroute. |
| 3.11 | Outdated instructions | 0 | NOT MEASURABLE | 1 voice events, 0 reroutes | No validated spoken-instruction oracle for outdated lines. |
| 3.12 | Contradictory instructions | 0 | NOT MEASURABLE | 4 navigation states, 1 voice requests | No independently labelled route-dependent speech and direction oracle. |
| 4.01 | Minimum supported GPS processing frequency | >=1 Hz | PASS | 60/60 at 1 Hz logical timestamps; 0.354 ms CPU/wall span | On-device synthetic reference GPS filter inputs, processing capacity only, not hardware acquisition. |
| 4.02 | Preferred GPS processing frequency | >=5 Hz | PASS | 300/300 at 5 Hz logical timestamps; 1.908 ms CPU/wall span | On-device synthetic reference GPS filter inputs, processing capacity only, not hardware acquisition. |
| 4.03 | Exceptional GPS processing frequency | >=10 Hz | PASS | 600/600 at 10 Hz logical timestamps; 3.742 ms CPU/wall span | On-device synthetic reference GPS filter inputs, processing capacity only, not hardware acquisition. |
| 4.04 | GPS fixes processed per minute | 60–600 | PASS | 60–600 outputs for 60 s logical streams | Known 1/5/10 Hz input fixtures, accelerated; actual provider cadence separate. |
| 4.05 | GPS fixes processed per hour | 3600–36000 | PASS | 3600–36000 outputs for hour-length logical streams | Accelerated hour of timestamps, software processing capacity only, not one physical hour or battery endurance. |
| 4.06 | Visual update rate | 60–120 Hz | NOT MEASURABLE | map callbacks 7.91/s; marker submissions 3 | Map callback frequency is not independent interpolated vehicle marker position frequency. |
| 4.11 | Calculated vehicle heading error | <=5 degrees | PASS | 0.000 deg | Maximum calculated heading error vs stationary-direction northbound 12 m/s synthetic reference after ten seconds; not real GNSS accuracy. |
| 4.12 | Calculated vehicle speed error | <=1 mph | PASS | 0.000 mph | Maximum calculated speed error vs known 12 m/s reference after ten seconds. |
| 4.13 | Recovery after GPS data resumes | <=1 s | NOT MEASURABLE | — | No paired GPS-enable and tracked-state recovery. |
| 4.14 | Outlier rejection | <=20 ms | PASS | 0.018 ms | Controlled on-device GPS filter rejection confirmed by reference input and resulting position; n=3, median 0.016 ms; largest observed sample, not a population percentile. |
| 4.15 | Stale GPS detection | <=3 s | PASS | 1.500 s | GPS filter predicted after input cessation, sampled every 0.5 s; coasting detection. |
| 5.01 | Map match processing | <=20 ms | PASS | 0.023 ms | Native RouteMatcher::update processing span on confirmed journey; n=4, median 0.004 ms; largest observed sample, not a population percentile. |
| 5.02 | Correct road match | >=99.9% | NOT MEASURABLE | 4/4 on-route state samples (includes deliberate deviations) | App's on-route flag is not independently validated road identity; no 99.9% inference. |
| 5.03 | Correct wrong road match | <=2 s | NOT MEASURABLE | 0 reroute successes; 4 navigation states | No independent wrong-road identification and correction oracle. |
| 6.01 | Correct maneuvers | >=99.99% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.02 | Correct turn direction | >=99.99% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.03 | Correct roundabout exit | >=99.99% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.04 | Correct lane guidance | >=99.9% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.05 | Missed instructions | <=0.01% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.06 | Duplicate instructions | <=0.01% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.07 | Wrong maneuver completion | <=0.01% | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.08 | Guidance update | <=100 ms | PASS | 43.917 ms | New GPS navigation estimate dispatched to committed guidance state; n=4, median 13.351 ms; largest observed sample, not a population percentile. |
| 6.09 | Voice playback | <=100 ms | FAIL | 1274.135 ms | Voice request to actual Android audio/TTS Started callback; n=1. |
| 6.10 | Illegal maneuvers | 0 | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 6.11 | Wrong-way maneuvers | 0 | NOT MEASURABLE | 0 route-snapshot steps (0 roundabouts), 4 navigation samples, wrong-way flags=0 | Route snapshots and state/voice logs are app-produced evidence. No complete independently adjudicated manoeuvre/lane/exit legality or sufficient opportunities for percentage reliability. |
| 7.01 | Sustained render frame rate | >=60 fps | NOT MEASURABLE | — | Matching renderer/visual stage evidence absent. |
| 7.02 | High-refresh frame rate where supported | >=120 fps | NOT MEASURABLE | observed 7.91 fps average | No independently configured and verified 120 Hz display; high-refresh target not inferable. |
| 7.03 | Frame budget 60 Hz | <=16.67 ms | FAIL | 369.709 ms | Largest successful native GL-render callback time, CPU/submit span, not a GPU presentation fence. |
| 7.04 | Frame budget 120 Hz | <=8.33 ms | NOT MEASURABLE | max callback 369.709 ms | No verified 120 Hz rendering session. |
| 7.05 | Cached map first render | <=300 ms | FAIL | 687.301 ms | DM_BENCH map request 'map_initial' → first completed GL rendering callback, coalesced changes; n=7, median 131.195 ms; largest observed sample, not a population percentile. |
| 7.06 | Online map first render | <=800 ms | NOT MEASURABLE | — | No controlled online map request with a visible rendered tile. |
| 7.07 | Cached tile | <=10 ms | FAIL | 77.128 ms | Local PMTiles retrieval/decompression; file-based cache/pack reads, not network or GPU-cache validation; n=40, median 6.672 ms; largest observed sample, not a population percentile. |
| 7.08 | Online tile | <=200 ms | NOT MEASURABLE | — | No live online tile source/configured service and isolated tile latency. |
| 7.09 | Pan response | <=20 ms | FAIL | 58.188 ms | DM_BENCH map request 'pan' → first completed GL rendering callback, coalesced changes; n=1, median 58.188 ms; largest observed sample, not a population percentile. |
| 7.10 | Zoom response | <=20 ms | PASS | 0.462 ms | DM_BENCH map request 'zoom' → first completed GL rendering callback, coalesced changes; n=1, median 0.462 ms; largest observed sample, not a population percentile. |
| 7.11 | Camera transition | <=150 ms | NOT MEASURABLE | first frame 77.001 ms | First frame following camera recenter, not independent confirmation of completed camera animation. |
| 7.12 | Route redraw | <=50 ms | FAIL | 85.355 ms | DM_BENCH map request 'route_redraw' → first completed GL rendering callback, coalesced changes; n=3, median 50.757 ms; largest observed sample, not a population percentile. |
| 7.13 | Marker redraw | <=50 ms | FAIL | 1980.567 ms | DM_BENCH map request 'marker' → first completed GL rendering callback, coalesced changes; n=86, median 37.576 ms; largest observed sample, not a population percentile. |
| 7.14 | Slow frames | <=0.1% | FAIL | 17.241 % | 5/29 render callbacks over 16.67 ms, CPU/submit timing, not frame presentation jank. |
| 7.15 | Map flicker | 0 | NOT MEASURABLE | 29 render callback observations | No continuous independent pixel-level map flicker oracle; periodic screenshots retained. |
| 7.16 | Route flicker | 0 | NOT MEASURABLE | 0 route snapshots | No continuous independent pixel-level route-overlay visibility oracle. |
| 8.01 | Search first result | <=100 ms | FAIL | 330.243 ms | Search effect start to first committed offline results (same publication as complete local list; includes debounce); n=1, median 330.243 ms; largest observed sample, not a population percentile. |
| 8.02 | Search full results | <=400 ms | PASS | 330.243 ms | Search effect to complete offline results state, includes debounce; no configured live search provider; n=1, median 330.243 ms; largest observed sample, not a population percentile. |
| 8.03 | Cached search | <=30 ms | PASS | 1.679 ms (repeat query); first uncached query 186.658 ms | bench-events.jsonl search_probe ID 8.03: measured identical second query on same Search instance with expected result. Warm/repeat-query proxy for cached search, not an explicit internal cache-hit indicator. Automated report incorrectly used the cold first sample as maximum. |
| 8.04 | Postcode search | <=150 ms | PASS | 13.774 ms | Direct on-device local Search.query controlled queries: MK9 3ES, SW1A 1AA; n=2, median 9.383 ms; largest observed sample, not a population percentile. |
| 8.05 | Address search | <=300 ms | PASS | 10.748 ms | Direct on-device local Search.query controlled queries: 10 Downing Street; n=1, median 10.748 ms; largest observed sample, not a population percentile. |
| 8.06 | Reverse geocoding | <=150 ms | PASS | 0.603 ms | On-device debug APK direct software-operation probe (not UI end-to-end): Bradwell Common; n=1, median 0.603 ms; largest observed sample, not a population percentile. |
| 8.07 | Nearby search | <=400 ms | PASS | 45.104 ms | On-device debug APK direct software-operation probe (not UI end-to-end): results=20; n=1, median 45.104 ms; largest observed sample, not a population percentile. |
| 8.08 | Search to route | <=700 ms | FAIL | 21950.846 ms | Search result selected to route-preview result state committed; excludes final map frame. |
| 8.09 | Offline search | <=100 ms | PASS | 1.137 ms | Direct on-device local Search.query controlled queries: Milton Keynes; n=1, median 1.137 ms; largest observed sample, not a population percentile. |
| 8.10 | Top-three search relevance | >=99% | NOT MEASURABLE | 3/3 labelled query matches | Small fresh query corpus; cannot establish population search correctness percentage; per-query outputs retained. |
| 8.11 | Known-address success | >=99.9% | NOT MEASURABLE | 1/1 labelled query matches | Small fresh query corpus; cannot establish population search correctness percentage; per-query outputs retained. |
| 8.12 | Typo tolerance | >=98% | NOT MEASURABLE | 3/3 labelled query matches | Small fresh query corpus; cannot establish population search correctness percentage; per-query outputs retained. |
| 9.01 | Weighted absolute ETA error against reference journeys | <=8% | NOT MEASURABLE | initial ETA 160.6 s; final ETA 160.2 s; injection duration — s | No independent reference journey arrival durations; one deliberate-detour simulation cannot establish weighted absolute ETA error. |
| 9.02 | Median ETA error 30-minute route | <=2 min | NOT MEASURABLE | — | No 30-minute reference journeys and median. |
| 9.03 | Median ETA error 60-minute route | <=4 min | NOT MEASURABLE | — | No 60-minute reference journeys and median. |
| 9.04 | ETA update | <=500 ms | PASS | 0.000375 ms native ETA arithmetic; max guidance state commit 43.917 ms | bench-events.jsonl: native remaining-distance and remaining-ETA arithmetic span plus GPS-estimate-to-guidance-state dispatch; not physical display timing. |
| 9.05 | Routine ETA update interval | <=5 s | PASS | 1.583 s | Max interval between observed guidance-state ETA computations, excluding coasting boundaries; single journey. |
| 9.06 | Arrival update | <=1 s | NOT MEASURABLE | — | No independently timestamped arrival condition. |
| 9.07 | Traffic feed refresh | <=30 s | NOT MEASURABLE | — | No configured live traffic feed and controlled refresh observation. |
| 9.08 | Traffic incident processing | <=1000 ms | PASS | 0.172 ms | On-device debug APK direct software-operation probe (not UI end-to-end): synthetic closure on route; roadClosed=true; trouble=Road closed; n=1, median 0.172 ms; largest observed sample, not a population percentile. |
| 9.09 | Incident display | <=500 ms | NOT MEASURABLE | — | No live incident plus independently timed visible map/UI indicator. |
| 9.10 | Closure response | <=1000 ms | NOT MEASURABLE | — | No verified closure avoidance with independent closed-road reference. |
| 9.11 | Alternative traffic routes refresh | <=30 s | NOT MEASURABLE | — | No controlled live traffic alternatives refresh cadence. |
| 9.12 | ETA oscillations | 0 | NOT MEASURABLE | 4 ETA observations | ETA changes can be justified by missed turns, interruptions, speed and rerouting; no adjudicated unjustified-oscillation oracle. |
| 10.01 | Crash-free simulated journeys | >=99.99% | NOT MEASURABLE | 1 active journey; arrival=not observed | One journey demonstrates only this observation, not 99.99% crash-free rate. |
| 10.03 | ANR rate | <=0.01% | NOT MEASURABLE | App logcat collection timed out; emulator disconnected | logcat.txt contains a TimeoutExpired error, not usable ANR/crash log coverage. Insufficient ANR rate denominator. |
| 10.04 | Valid route failures | <=0.01% | NOT MEASURABLE | — | Insufficient legitimate-route outcomes for 0.01% failure rate. |
| 10.05 | Navigation interruptions | <=0.01% | NOT MEASURABLE | — | Insufficient navigation exposure for interruption rate. |
| 10.06 | Recoverable errors | <=1 per 2000 miles | NOT MEASURABLE | — | Insufficient mileage and recoverable-error adjudication. |
| 10.07 | False arrivals | <=0.01% | NOT MEASURABLE | 0 arrival-state samples | No statistically adequate reference set for false-arrival rate. |
| 10.08 | Lost journeys | <=0.01% | NOT MEASURABLE | 1 active journey | No statistically adequate loss-rate exposure. |
| 10.09 | Backend availability | >=99.99% | NOT MEASURABLE | — | No backend monitoring availability window or configured provider. |
| 10.10 | Known critical bugs | 0 | NOT MEASURABLE | — | No comprehensive critical-defect adjudication; absence cannot be guaranteed. |
| 10.11 | Known severe bugs | 0 | NOT MEASURABLE | — | No comprehensive severe-defect adjudication. |
| 10.12 | Detectable non-memory resource leaks | 0 | NOT MEASURABLE | — | No non-memory resource lifecycle/leak oracle. |
| 10.13 | Known navigation safety defects | 0 | NOT MEASURABLE | — | No independent safety defect validation across representative road conditions. |
| 10.14 | Data corruption incidents | 0 | NOT MEASURABLE | — | No end-to-end integrity oracle across persisted application data. |
| 11.01 | Invalid GPS sample rejection | <=20 ms | PASS | 0.011 ms | Controlled on-device GPS filter rejection confirmed by reference input and resulting position; n=3, median 0.009 ms; largest observed sample, not a population percentile. |
| 11.02 | Road match recovery | <=2 s | NOT MEASURABLE | — | No independently verified incorrect road match/recovery. |
| 11.03 | Failed route fallback | <=500 ms | PASS | 0.855 ms | On-device debug APK direct software-operation probe (not UI end-to-end): invalid outside-map replan rejected and old route retained; n=1, median 0.855 ms; largest observed sample, not a population percentile. |
| 11.04 | Voice fallback | <=1000 ms | NOT MEASURABLE | — | No controlled unavailable voice output/fallback trigger. |
| 11.05 | Crash restoration | <=3000 ms | NOT MEASURABLE | — | No intentional crash-and-restore event in the single journey. |
| 11.06 | Network recovery | <=2000 ms | NOT MEASURABLE | — | No confirmed application-level network request recovery; OS toggle alone insufficient. |
| 12.03 | Typical memory | <=200 MB | NOT MEASURABLE | — | No active-journey process memory samples. |
| 12.04 | Peak memory | <=400 MB | NOT MEASURABLE | — | No active-journey process memory samples. |
