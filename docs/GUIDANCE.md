# Guidance (step 4)

## Latest driving changes

- What a card, an arrow, a lane picture and a spoken line must be, and how it is checked, is in [GUIDANCE_AUDIT.md](GUIDANCE_AUDIT.md).
- The phone and car use the same base ETA for preview and guidance. This is separate from the router's traversal clock. Arrival reports elapsed and planned duration and flags reroutes.
- Check the CI prompt review lines for steps with no action prompt before a junction. The check measures generated instructions, not when a speech synthesiser finishes playing them.

## What it does
- **Journey times** (`engine/src/trip_time.cpp`): the speed people drive each road when it is clear, plus the usual delay: lights (15 s a junction), roundabouts, turns, crossings, bumps and traffic by road type, scaled by the time of day. Set so the averages match the Department for Transport's for Great Britain, year to March 2026 (urban A roads 17.6 mph, rural 34.4, motorways and trunk 56.6); `dm_eta_eval` checks that in CI. The time-of-day pattern is theirs for weekdays; the weekend one is an estimate. With a TomTom key the live delay is added to clear roads instead. The app also learns the driver's own pace from finished drives (from the eighth on; the last 20 ratios, on the phone only; Settings can clear them). Routes in the preview are ordered by these times.
- **Speed cameras and average-speed zones** (`engine/src/roadside.cpp`): most cameras are mapped beside the road, so the road details file has only a third of them. `app/src/main/assets/roadside/uk-cameras.tsv` has them all (3,558 cameras, 42 zones, 109 KB), each pinned to its road and, where OpenStreetMap says so, to one direction. Rebuild it from a UK extract (the `uk-map-*` release in Drivemate-map): `tools/roadside/extract.py uk.osm.pbf cams.tsv`, then `dm_roadside_build uk.dmcore uk.dmcore.ways cams.tsv app/src/main/assets/roadside/uk-cameras.tsv`. (c) OpenStreetMap contributors, ODbL.
- **Turn lanes on two-way roads** (`Roadside::lanesTowards`): the road details file has `turn:lanes:forward/backward` but not which way a road was drawn, so it cannot say which arrows face the driver. `app/src/main/assets/roadside/uk-lanes.tsv` (13,071 roads) gives the node at each end. It also has 269 one-way roads whose arrows differ for a car: a bus lane is written `bus`, drawn as a grey BUS and never one to use; cycle lanes are left out. Rebuild with `tools/roadside/lanes.py uk.osm.pbf app/src/main/assets/roadside/uk-lanes.tsv`. Lanes are never guessed: where OpenStreetMap has none, none are shown. (c) OpenStreetMap contributors, ODbL.
- **Lanes checked from photos** (`roadside/uk-lanes-checked.tsv`): arrows Claude read from open street photos (KartaView), with no record of a person checking them, where OpenStreetMap has none. Only added when the lane count in OpenStreetMap agrees with the photo, because photos can be years old. An `O` line is for a one-way road. OpenStreetMap's own arrows always win.
- **Lanes a person has checked** (`roadside/uk-lanes-reviewed.tsv`): how they are found, looked at and put right is in [LANE_REVIEW.md](LANE_REVIEW.md).
- **Road details** (`engine/src/way_tags.cpp`): reads `uk.dmcore.ways` (formats 1 and 2), which holds names, road numbers, lanes and speed limits per road, plus traffic lights, cameras and mini-roundabouts per point. Memory-mapped, with its own small JSON reader.
- **Instructions** (`engine/src/guidance.cpp`), UK wording:
  - **Only where there's something to do.** Bends, name changes and side roads peeling off get no instruction when you simply follow the road. Nor does passing a motorway exit; if some lanes leave the road there, the screen shows which stay on it.
  - **Roundabouts** are one instruction: "At the roundabout, take the 3rd exit onto the A509". Exits are counted clockwise as a driver sees them, the way into a retail park or services included; private drives and tracks are not counted. If an exit can't be classified, or the number disagrees with the turn, no number is given. There's no separate "exit the roundabout" step, and the screen shows an exit counter.
  - **Mini-roundabouts**: "At the mini-roundabout, turn right".
  - **Motorways and dual carriageways**: "Take the exit towards A429 Chippenham, Malmesbury" using the signposted destinations, "Join the M4", and "Keep left" where the carriageway splits.
  - **Two turns a few metres apart** (crossing a central reservation) become one instruction.
  - **"At the lights, turn right"** (voice only): when traffic lights are within 30 m before the turn. Not when another set comes in the 120 m before those, because the driver could turn at the wrong ones.
  - **Lanes**, from the map's `turn:lanes` on one-way approaches, and from the lane file above on two-way ones. The arrows also count when they were painted up to 100 m back with no junction in between. At a roundabout with no lane marked "right", the "ahead" lanes serve the exits past the first (up to 110 degrees round). They are shown only when they actually narrow the choice.
  - **Arrival**: "Your destination is on the left/right".
  - **Road numbers** are drawn in UK sign colours: motorway blue, primary route green, other roads white.
- **Distances** use yards below one mile, then miles. This includes Android Auto and speech.
- **Navigator** (`engine/src/navigator.cpp`): GPS filter → route matcher → next instruction and distance → voice prompts:
  - **Fast roads:** at about 1 mile, half a mile, then about 7 s before the junction (9 s for a slip road).
  - **Elsewhere:** about 25 s ahead ("In 300 yards, …"), then about 7 s before.
  - **In town, at a turn:** once more about 25 yards before, in two words ("Turn left"), unless another street comes first, another turn follows within 90 yards, or the call was under 4 seconds ago.
  - **After a wrong turn:** "Turn round where it is safe" when that saves 3 minutes or more, once, on a two-way street of 40 mph or less that is no main road, away from traffic lights. The map has no signs against it there, so the place is the driver's to choose.
  - **Close together:** instructions are chained ("…, then turn right").
  - **Never** after the junction.
  - **Rerouting** is instant, offline and quiet. If the car never joins a new route (a car park or a track the map doesn't route), it waits 8 s, then 16 s, then 30 s, instead of planning every second.
  - **The road network** catches slip roads running alongside the route: if the car fits another road going the same way much better than the route, it has left the route.
  - **Arrival** counts at the end of the route, or within 40 m of the place asked for.
- **App:** "Drive there" from the test screen. Turn card with arrow, distance, road chip, lanes or roundabout exit counter; then-line; speed limit and speed (red, plus one soft chime, when over); arrival time; End. Voice is the phone's own British English text-to-speech, as navigation audio.

## Scores (CI, on the UK core)
| Check | Result |
|---|---|
| Roundabout exit numbers vs the previous app (1,332 roundabouts, 205 routes) | 100% the same |
| Roundabout exits vs OSRM, Valhalla, GraphHopper where they enter and leave the same way (15) | 15/15 the same |
| Turn side vs the previous app (1,910 junctions) | 99.0% the same |
| Instructions per route | 21, against 45 before (mostly "Continue" with no choice) |
| Simulated drives on 205 routes, phone-like GPS: spoken before the junction | 99.7%; median 6.6 s ahead, 95% at least 5.7 s |
| Early warning where there was room | 99.4%; median 57 s ahead |
| False reroutes while driving the route | 0 |
| Arrival said | 205/205 |
| Recorded scorecard drives (15, with wrong turns, following another router's path) | all arrive; no replanning within 8 s of the last |
| Motorway slip road alongside the route (wrong turn) | new route 12 s after leaving (the old app never noticed) |

## Known gaps
- **No motorway junction numbers** ("J17") in the road details file yet: that needs the map build (`export.py`) to keep `motorway_junction` refs.
- **Speed cameras, average-speed zones and arrival-time accuracy** need real drives and DMWAYS02. Cameras on the route are already collected (`Guidance::camerasAtM`) for the "Road ahead" rail in step 6.
- **The 11 prompts under 1.5 s apart** (out of about 12,000) are final prompts that follow a chained one. They are harmless, but worth tidying.
- **What else to look out for** (`Roadside::spotsOn`, `roadside/uk-spots.tsv`, `RoadSpot.kt`): level crossings, red-light cameras, schools, pedestrian crossings, narrowed roads and chicanes, rumble strips, fords, cattle grids, steep hills (10% and more), hump bridges, animals, and height, width and weight limits this vehicle may not fit. On a route and in "Just drive", which has the bumps from here too. The file is made by the GitHub job "Roadside spots data" with `tools/roadside/spots.py`. A red-light camera is told only next to traffic lights on the route; a school only on weekdays, 8:00 to 9:15 and 14:45 to 16:15 (holidays are not known). Said aloud: limits, level crossings, fords, hump bridges, red-light cameras, narrowed roads. The rest are only shown, one at a time. Without the file nothing is said.
