# DriveMate app: working rules

- New here? Read `HANDOVER.md` first (what we are doing and where we are up to). Update it after each merge.

- This repo is the full rebuild of DriveMate, a UK driving navigation app. All of the navigation code (GPS, routing, guidance, map display) is DriveMate's own.
- The owner (Peter) reads replies on a phone: keep replies short and plain. Make decisions yourself and keep going. Stop only when a step can't be undone and could reasonably go either way.
- Never push to `main`. Create a branch, push it, open a pull request, and merge it once CI passes.
- No release signing keys or other secrets in GitHub. `app/debug.keystore` is a public test-only key, so every test APK installs over the previous one.
- Online services (TomTom, HERE, Google, Mapbox, parking, EV charging) stay optional. With no keys, the app must still plan routes, give directions and search offline.
- Decisions and design: the Project doc `claude/drivemate-rebuild-brief.md` and the screen concepts linked there. Units are yards and miles.

## Layout
- `engine/`: C++20 engine, no third-party code. `cmake -S engine -B build/engine -G Ninja && cmake --build build/engine && ctest --test-dir build/engine`.
- `app/`: Android app (Kotlin, Jetpack Compose, minSdk 34). `app/src/main/cpp/` is the JNI bridge only; keep logic in `engine/`.
- `tools/ci/`: CI helper scripts.

## Data
- Map and routing data come from `phuk-prog/Drivemate-map`, plus the routing core (format 4) built in `phuk-prog/drivemate-improvements/tools/routing_core`. Reuse those formats; do not invent new ones without a reason.
