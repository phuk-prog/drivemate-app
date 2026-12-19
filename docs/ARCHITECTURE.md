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

1. **Skeleton** (done in this PR): repo, engine library and tests, app shell, JNI bridge, CI that builds a test APK and opens it on an emulator.
2. **GPS:** filter noisy fixes, coast through tunnels, match the car to the road. Tested on the scorecard's recorded traces.
3. **Routing:** read the UK routing core and plan routes offline. Results checked against the old app's routes.
4. **Guidance:** turns, lanes, roundabout exits, UK wording, quiet instant rerouting. → First test build for a real drive (voice only).
5. **Map display:** new 3D, heading-up renderer for the existing map data, with Day and Night themes.
6. **Screens:** Home, route preview, driving, arrival and settings, as in the design concepts.
7. **Online extras:** TomTom first, then other providers; parking and EV charging.
8. **Android Auto.**

## Rules
- The engine has no Android or third-party dependencies, so it builds and tests on any machine.
- The app never needs the network to drive.
