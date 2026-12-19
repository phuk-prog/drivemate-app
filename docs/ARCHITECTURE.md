# Architecture and build order

```
Android app (Kotlin, Compose)          screens, settings, Android Auto, voice output
        │ JNI (app/src/main/cpp)
C++ engine (engine/)                    GPS filter · routing · guidance · map display
        │ reads
Offline data                            UK routing core (format 4) · regional map packs
        ┆ optional, with a key
Online providers                        TomTom, HERE, Google, Mapbox · parking · EV
```

## Build order
Each step is finished and tested before the next one starts.

1. **Skeleton** (done, PR #1): repo, engine library and tests, app shell, JNI bridge, CI that builds a test APK and opens it on an emulator.
2. **GPS** (done, see `GPS.md`): own filter on raw GPS, route matching, tunnel coasting, quick off-route without false alarms. Scored on the scorecard's 15 recorded drives in CI.
3. **Routing** (done, see `ROUTING.md`): own C++ planner on the UK routing core; all 1,000 test routes identical to the old app's, about 2x faster; download in the app.
4. **Guidance** (done, see `GUIDANCE.md`): UK instructions, lanes, roundabout exits, voice prompts, quiet instant rerouting; first test build for a real drive.
5. **Map display** (in progress, see `MAPS.md`): own perspective camera and vector-tile decoder, offline nation packs, Day/Night map on the test and driving screens, smooth following and map gestures. Device acceptance remains.
6. **Screens:** Home, route preview, driving, arrival and settings, as in the design concepts.
7. **Online extras:** TomTom first, then other providers; parking and EV charging.
8. **Android Auto.**

## Rules
- The engine has no Android or third-party dependencies, so it builds and tests on any machine.
- The app never needs the network to drive.
