# DriveMate

A UK driving navigation app, rebuilt from scratch. Everything runs offline on the phone, on DriveMate's own engine. Online extras such as live traffic are optional add-ons that use your own keys.

- **Android app:** Kotlin and Jetpack Compose, Android 14 and newer.
- **Engine:** C++ that the app calls (and an iPhone version could reuse later). It handles GPS, routing, guidance and UK-style directions ("In 300 yards…").

## Test builds
Each pull request builds a test APK. Open the CI run, go to Artifacts, and download `drivemate-phone-apk` (small, for phones; `drivemate-test-apk` is the larger one the emulator tests use). It installs next to the old DriveMate (`com.drivemate.app` vs `com.drivemate.android`), and every test build has the same signature, so it installs over the previous one.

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
| Change anything | Branch, pull request, merge when CI passes. Every pull request makes a test APK |
| Update maps and routes on phones | Nothing: Drivemate-map builds them about weekly |
| Update the data the app starts with | `python3 tools/update_data.py routing_core RELEASE` (or `overview_map`, `search`) |
| Compare with other services | `python3 tools/routing/fetch_core.py core`, then `python3 tools/compare.py core` |
