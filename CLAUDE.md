# DriveMate app: working rules

- This repo is the full rebuild of DriveMate, a UK driving navigation app. All of the navigation code (GPS, routing, guidance, map display) is DriveMate's own.
- The owner (Peter) reads replies on a phone: keep replies short and plain. Make decisions yourself and keep going. Stop only when a step can't be undone and could reasonably go either way.
- Never push to `main`. Create a branch, push it, open a pull request, and merge it. There are no automatic tests on GitHub (removed by the owner, 27 Dec 2026).
- No release signing keys in GitHub, and no key in any file, log or pull request. One exception, by the owner's choice (25 Dec 2026): the TomTom key as the encrypted Actions secret `TOMTOM_KEY`, used only by `compare.yml`. `app/debug.keystore` is a public test-only key, so every test APK installs over the previous one.
- Online services (TomTom, HERE, Google, Mapbox, parking, EV charging) stay optional. With no keys, the app must still plan routes, give directions and search offline.
- Decisions and design: the Project docs `claude/drivemate-driving-screen-plan.md` (screen) and `claude/drivemate-targets.md` (targets). Units are miles, with yards below a tenth of a mile; kilometres are a setting. One formatter: `engine/include/dm/uk_distance.hpp`.
- What was asked for on 26 December 2026 and what became of it: `docs/TWENTY_DECISIONS.md`.

## Layout
- `engine/`: C++20 engine, no third-party code. `cmake -S engine -B build/engine -G Ninja && cmake --build build/engine && ctest --test-dir build/engine`.
- `app/`: Android app (Kotlin, Jetpack Compose, minSdk 34). `app/src/main/cpp/` is the JNI bridge only (`jni_*.cpp`); keep logic in `engine/`. The order of warnings is `data/Danger.kt`.
- `tools/ci/`: CI helper scripts.

## Data
- Map and routing data come from `phuk-prog/Drivemate-map`, plus the routing core (format 4) built in `tools/routing_core` there. Reuse those formats; do not invent new ones without a reason.
