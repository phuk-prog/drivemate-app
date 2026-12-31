# DriveMate

A driving navigation app for the UK. Routes, directions, the map and search work on the phone with no signal.

- `app/`: the Android app (Kotlin, Jetpack Compose, Android 14 and newer). `app/src/main/cpp/` is the bridge to the engine.
- `engine/`: the engine (C++20): GPS, routing, directions, the map and search.
- `engine/tools/`, `tools/`: what the build, the offline search file and the tests need.
- `data-versions.json`: which published map, route and search files the app starts with.

## Build
Needs the Android SDK (platform 37.2), NDK 30.0.16248370, CMake and Ninja.

```
cmake -S engine -B build/tools -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/tools --target dm_data_delta
./gradlew -PdmSlimMap=build/tools/dm_data_delta -PdmSplit=true assemblePhone
```

On GitHub: Actions, **Build the app**, Run workflow. `search-data.yml` renews the offline search file each month. Maps and routes come from
[Drivemate-map](https://github.com/phuk-prog/Drivemate-map).

## Check
`tools/check/check.sh` runs every test; `tools/check/check.sh quick` those that need no map. On GitHub: Actions, **Check**, Run workflow.
What it covers: [tools/check](tools/check/README.md).

## Data
Map data (c) OpenStreetMap contributors, ODbL 1.0. Postcodes contain OS data (c) Crown copyright and database right. Lanes read from street
photos: KartaView contributors, CC BY-SA 4.0. Fuel prices: Open Government Licence v3.0.
