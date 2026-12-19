# Map display (step 5, in progress)

The first slice adds an offline map to the test screen and behind the driving
cards. It reads existing **PMTiles v3 / MVT** archives from Drivemate-map,
without a map SDK or a live tile service. The C++ engine decodes Shortbread and
OpenMapTiles layers and projects geometry through a heading-up perspective
camera. Android's hardware Canvas draws the resulting paths, roofs, labels,
route and vehicle. The routing engine remains independent of display tiles.

## Data and appearance

- Pinned release: `tiles-20261215T1034Z`. Nation packs (England, Wales, Scotland,
  Northern Ireland) and a separate world overview. A location-based suggestion
  helps choose the initial region. A journey across borders needs both regions.
- Streaming downloads use unmetered, validated connections and resume after an
  interruption. Every file's exact size and SHA-256 are checked before install.
  Reading installed maps needs no network, keys or catalogue.
- Reads raw/gzip root and leaf directories, MVT raw/gzip tiles, line parts and
  polygon holes. Unsupported compression and damaged data fail explicitly.
- Native camera: 45-degree pitch and heading up while driving; north-up flat
  preview. Day/Night palettes follow the existing app theme and screen concepts.
- Following eases position corrections and the shortest heading change in C++.
  Pan, pinch/double-tap zoom, accessible zoom buttons and re-centre are available.
- Buildings with supplied heights have raised roofs. Courtyards remain holes.
  Route coordinates come directly from the navigator and refresh on reroutes.
- Tile IO and decoding stay off the main thread. Decoded tiles have bounded
  caches; dense views request a lower-detail level instead of dropping roads.
- Missing coverage is labelled. A world overview is not street-detail coverage.
- Attribution remains visible: © OpenStreetMap contributors, ODbL.

## Verification and remaining acceptance

Native unit tests cover the camera's heading, projection/inverse, height,
date-line wrap, smoothing, invalid inputs, MVT parts/holes and malformed input.
The real Bristol fixture exercises the published tile schema. A standalone Java
test covers PMTiles directory addressing, gzip, Hilbert IDs, corrupt section
pointers and real-tile readback. Android CI loads the fixture with networking
disabled, captures Day/Night flat and perspective maps, and exercises zoom and
re-centre. The debug-only perspective screen uses a display-test line, not a
planned journey. Existing routing and guidance regressions also run.

This does **not** mark Stage 5 complete. Before acceptance:

- Extend the single-tile Android check to full installed regions, cross-border
  driving and download interruption/resume.
- Validate smooth following and pan/zoom/recentre on long drives; add route overview.
- Measure frame time, peak memory and heat on the Pixel 8; decide whether to move
  the drawing backend to native OpenGL based on those measurements.
- Check scene clipping and tile coverage at junctions, high pitch, landscape,
  water boundaries and courtyards. Measure route/display alignment against real
  data; the formats come from different releases and are not assumed identical.
- Check rotation/background/resume and long-route/reroute behaviour on a device.

Design source: the owner's rebuild brief and
[screen concepts](https://claude.ai/artifact/QvKDxabEBHQZRbew8weDXm).
Stage 6 owns the remaining Home/preview/arrival/settings flows; live traffic,
camera rail and optional providers are later work.
