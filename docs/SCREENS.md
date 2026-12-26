# Screens and search (step 6)

## Screens
| Screen | What it does |
|---|---|
| Home | The map for looking around, "Where to?", Fuel / Parking / Charging. At the bottom: the road you are on, Home and Work with the minutes from here and arrival time (planned offline, again after two minutes or 300 m), then the last places. Zoom and back-to-me buttons. Until the offline data is on the phone, a card to download it (routing 860 MB + search 40 MB, Wi-Fi unless you say otherwise). |
| Search | Offline, as you type: places, streets, postcodes, named places to go (shops, stations, attractions, fuel …). Nearest first. Also used to set Home and Work. |
| Route preview | Up to 3 routes on the map (the picked one blue, others grey). Each card: time, extra minutes, distance, the main roads ("via M5, A38"), why ("Fastest", "Less motorway", "Shortest, 2 mi less"), tolls/ferries, arrival time. Go starts the drive on exactly that route. |
| Driving | One sapphire turn card, up to the top of the glass behind the clock: the turn, a cyan bar that runs out at it, and a dark strip with the turn after it on the left and the lanes on the right (the ones to use in cyan; from 500 m before, 1 km on a fast road; only where the map knows them). On the map: the route, a white arrow and a plate naming the next road at the turn, and icons for cameras, traffic lights, speed bumps and the destination (`RouteMarkers.kt`, placed by `engine/src/map/route_markers.cpp`). Speed with the limit, and beside it the one warning that matters most: camera, lower limit, average speed, speed bump. A dark bar down to the bottom of the glass: search, minutes in green / arrival / distance (a tap or a pull up opens the trip), end (asks first). Every button is at least 52 dp. Sideways or on a wide screen the panel sits on the left. |
| Free Drive | "Just drive" on Home or in the car: the road, the speed with its limit ("?" when not known), the next camera on this road. No route, so no turns and no arrival time. |
| Settings | Five parts (Display & Layout, Navigation & Routing, Voice & Alerts, Car & Sound, Offline Maps & System), a search over all of them, and the rare ones under Advanced in each part. Not while the car is moving, unless a passenger says so. |

Settings and places stay on the phone (`SharedPreferences`).

## Search
- File: `uk.dmsearch` (DMSRCH01, see `engine/include/dm/search/search_index.hpp`), memory-mapped.
- Built by the **Search data** workflow from: places (UK map, OSM), 500k streets
  (routing core + road details, OSM; area names from the nearest suburb/village and town),
  1.75M postcodes (OS Code-Point Open, OSGB36 → WGS84), ~550k named places to go
  (all region maps, OSM). Published as a release; the app pins it by SHA-256.
- Matching: words folded (accents, apostrophes, Street/St/Saint …), typed words must
  match whole words and the last may be the start of one; a place's kind ("station")
  and area ("bath") can complete the match. Ranked by match, nearness, kind and importance.
- Checked: `tools/search/checks.tsv` (17 known searches must find the right place and
  a route to it) before every publish, and unit tests.

## Setup, addresses and gestures

The first launch offers voice and location setup. Download routing and search files on Home, then add detailed regions in Settings. The setup can be skipped. Existing preferences are kept.

Press and hold the Home map to save a named or numbered address locally. Search for saved addresses on the phone or in Android Auto. The UK street index alone does not contain every property. On the phone a numbered query also checks the selected online provider when configured. The house itself is listed first when it is found; when only the street is, the screen says so. A street-only match has no verified house location.

Pan and pinch on the map. The view recentres after eight seconds. Overview shows the road ahead, with the next two decisions after the current one when available. The separate junction inset exaggerates the spacing of mapped branches while preserving their order. It is a diagram, not a lane count.

To measure a section, press and hold its start and end in order on Home before driving. The start and end must each match the selected route within 25 metres, at least 100 metres apart along the route. Ambiguous matches and excessive detours are ignored. Settings clears the section. The average covers matched GPS samples, resets on signal loss or rerouting and is an estimate. No camera enforcement or complete national zone coverage is implied.

## Seeing the driving screen without a phone

`dm_map_snapshot --map england.pmtiles --core uk.dmcore --ways uk.dmcore.ways --at LAT,LON --to LAT,LON --drive METRES --mph 23 --size 1082x2402 --center-y 0.72 --theme day --out carrs-d.png` draws the driver's view and prints the steps. Put pictures named as in `DriveLayoutTest` in a folder, set `DM_SHOTS` to it and run the screen tests: the real screen is drawn over the real map and saved as `screen-*.png` (the lanes and warnings in those tests are examples).
