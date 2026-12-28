# Map display (step 5)

DriveMate draws its own map: OpenGL ES 3 code in `engine/src/map/`, no map
library. Same map data as before (Drivemate-map), new renderer.

## Data
- **UK overview** (`uk-base.pmtiles`, zoom 0–10, 74 MB) is built into the APK,
  stored uncompressed and memory-mapped in place. Gradle fetches it, pinned by
  SHA-256 (`fetchMapBase` in `app/build.gradle.kts`); it is not in git.
- **Detailed regions** (zoom 14, every street and building) download from the
  `map-packs-latest` catalogue on the Start screen (Wi-Fi only unless the driver
  says otherwise; resumes; SHA-256 checked). Stored in `files/maps/`.
- Optional world outline (`world-z0-6.pmtiles`, Protomaps schema) is supported
  by the renderer but not shipped.

Files are PMTiles v3 with Mapbox Vector Tiles. UK files use the Shortbread
schema, the world outline Protomaps; `style.cpp` reads both.

## Pipeline
| Part | File | What it does |
|---|---|---|
| File reader | `pmtiles.cpp` | Hilbert tile ids, directories, leaf cache, zlib |
| Tile decoder | `mvt.cpp` | Own protobuf reader, lines/polygons/properties |
| Triangles | `tessellate.cpp` | Ear clipping with holes (earcut method), line quads with joins and square caps |
| Style | `style.cpp` | Draw order buckets, Day / Night Blue colours, widths by zoom |
| Tile build | `tile_geometry.cpp` | One tile → triangles per bucket + label candidates (background thread) |
| Camera | `camera.cpp` | Web Mercator, 3D heading-up, car low on screen, tile cover (near tiles detailed, far tiles coarse) |
| Renderer | `map_view.cpp` | GL buffers, stencil clipping per tile, parent tile stands in while loading, route line (cobalt with a light edge by day; cyan with a glow and arrow heads by night; driven part greyed; amber where slow, coral where stopped), car arrow with a cyan halo, horizon haze |
| Labels | `labels.cpp` | Picks road names, road numbers and places without overlaps; the app draws the text (Android fonts) |
| Follow | `follow.cpp` | Glides the car along the route between GPS fixes; zoom and tilt by speed (45 to 55 degrees driving along, rising to 34 to 39 as the car slows below 20 mph and at turns), closer in as a turn comes up (from 300 m, or ~14 s at speed); on the route the arrow points along the road even when stopped, off it the car's own direction; eases corrections, never lags |
| Turn arrow | `map_view.cpp` | The next turn drawn on the route in white (30 m before to 22 m after it), from 1 km out |

Choosing a file for a tile: the deepest data wins (region z14, else UK overview
overzoomed); the world outline wins at its own zooms (0–6). A tile missing from a
region falls back to the next file.

## Checks
- `dm_engine_tests`: file reading, decoding, triangle areas, style, camera
  round trips, tile cover, labels, follow camera.
- `dm_map_snapshot`: draws a picture without a screen (Mesa EGL), e.g. a route in
  Bristol by night and day. CI uploads them with the routing report.
- Start check on the emulator: screenshot must show the map.

Measured: tiles build in ~1–3 ms each (London z14), ~1.5 MB per detailed tile on
the GPU; CPU copies are dropped after upload.

## Known gaps
- Outside downloaded regions the street detail is the UK overview's (main roads only).
- Zoomed right out, the sea is only drawn inside the UK file's outline.
- Labels: straight road names (no curved text yet); no motorway junction numbers.

## Immersive 3D
A switch in Map layers, on as installed. It takes away what stands when the phone is warm (`Heat.level`), and draws nothing while the map is moved by hand or shows the whole route.
- **Every building has a height** (`usualHeightM` in `heights.cpp`): from OpenStreetMap where it says, else a usual one for its size on the ground. A guess, for the look of a street. Near a turn they stay, but faint.
- **Traffic lights, zebra and signal crossings, stop lines** (`scene.cpp`, `Guidance::props`), on the route only. Bigger than life, clear of the route's line, some 30 dp high. All three lamps are lit alike: the app does not know which is on. Only a crossing that the map calls a zebra gets stripes.
- **One road surface** (`nearPaint`, `RoadView`, `FollowCamera::setClose`): the view stays close and low all the way. From zoom 16.3 to 17.3 every road blends from its colour on the map to one grey, with a kerb and a usual width in metres for its class. The route's road is as wide as its lanes where the map has them and widens smoothly; its lanes, arrows and the tint on the lanes to use are painted on it. The route's line and the car keep to the left lane, or the lane to use, eased over 90 m. Drawn between the other roads (`drawRoad`), so side roads open into it.
- **Whose lanes**: the map's; TomTom's, with a key, where it has them (`useProvider` adds them to `Guidance::decks`, and `MapFeed.setLanes` sends them on).
- **Bridges over the route are raised**, see-through; one the route is on gets low walls. A bridge that only touches the route, or runs beside it, stays flat. The ground is flat, so a raised bridge has no ramps.

To look at it without a phone: `dm_map_snapshot --immersive` with `--core`, `--ways` and `--to`.
