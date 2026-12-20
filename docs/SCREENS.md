# Screens and search (step 6)

## Screens
| Screen | What it does |
|---|---|
| Home | The map following you. "Where to?", Home and Work, the last 3 places. Until the offline data is on the phone, a card to download it (routing 860 MB + search 40 MB, Wi-Fi unless you say otherwise). |
| Search | Offline, as you type: places, streets, postcodes, named places to go (shops, stations, attractions, fuel …). Nearest first. Also used to set Home and Work. |
| Route preview | Up to 3 routes on the map (the picked one blue, others grey). Each card: time, extra minutes, distance, the main roads ("via M5, A38"), why ("Fastest", "Less motorway", "Shortest, 2 mi less"), tolls/ferries, arrival time. Go starts the drive on exactly that route. |
| Driving | Turn card, lanes, next step, speed and limit, arrival time; the 3D map behind. "You have arrived" with the side. End goes Home. |
| Settings | Day / Night / Auto, spoken directions, avoid motorways / tolls / ferries (used for the preview and every reroute), Home / Work / recent places, offline data, detailed maps, a GPS check, attributions. |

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

## Gaps
- No house numbers yet (postcodes get you to the street).
- No pan/zoom gestures on the map yet.
- Search along the route, parking and EV charging are step 7.
