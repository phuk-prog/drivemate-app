# DriveMate

A UK driving navigation app, rebuilt from scratch. Everything runs offline on the phone, on DriveMate's own engine. Online extras such as live traffic are optional add-ons that use your own keys.

- **Android app:** Kotlin and Jetpack Compose, Android 14 and newer.
- **Engine:** C++ that the app calls (and an iPhone version could reuse later). It handles GPS, routing, guidance and UK-style directions ("In 300 yards…").

## Test builds
Test APKs are built on GitHub when asked: Actions, **Build the app**, Run workflow. The APK is at the bottom of the finished run. It runs no tests and nothing starts by itself. By hand: `./gradlew :app:assemblePhone`. A test APK installs next to the old DriveMate (`com.drivemate.app` vs `com.drivemate.android`), and every one has the same signature, so it installs over the previous one.

## Build
```
# engine tests
cmake -S engine -B build/engine -G Ninja && cmake --build build/engine && ctest --test-dir build/engine
# Android (needs the Android SDK with platform 37.2 and NDK 30.0.16248370)
./gradlew assembleDebug
```

See `docs/ARCHITECTURE.md` for the plan.

## Keeping it up to date
| To | Do |
|---|---|
| Change anything | Branch, pull request, merge. No automatic tests run on GitHub (removed 27 Dec 2026) |
| Update maps and routes on phones | Nothing: Drivemate-map builds them about weekly |
| Update the data the app starts with | `python3 tools/update_data.py routing_core RELEASE` (or `overview_map`, `search`) |
| Compare with other services | `python3 tools/routing/fetch_core.py core`, then `python3 tools/compare.py core` |
