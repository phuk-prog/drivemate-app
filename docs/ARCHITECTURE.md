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
5. **Map display:** new 3D, heading-up renderer for the existing map data, with Day and Night themes. ✅ See MAP.md.
6. **Screens:** Home, search, route preview, driving, arrival and settings. ✅ See SCREENS.md.
7. **Online extras:** TomTom traffic, search and EV availability; HERE search; nearby fuel, parking, EV. ✅ See ONLINE.md.
8. **Android Auto:** car screen map, turn card, search, places, route choice, cluster. ✅ See ANDROID_AUTO.md.
9. **Fixes from the first real drive:** motorway exits, roundabout pictures, Then timing, map arrow and look, Home, Auto theme by sunset. ✅ See DRIVE_FIXES.md.

## Rules
- The engine has no Android or third-party dependencies, so it builds and tests on any machine.
- The app never needs the network to drive.
