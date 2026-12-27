# Routing (step 3)

## What it does
- **Plans routes offline** on the UK routing core (`uk.dmcore`, release 5), in `engine/src/routing_core.cpp`. It's DriveMate's own C++ port of the previous app's `DmCoreEngine.java`, reading the same file: format 3, and format 4 for when that is published.
- **Contraction hierarchy**, bidirectional search with stall-on-demand. Turn bans and no-U-turn rules hold exactly, because each state is one direction of one road segment.
- **Avoid options**: motorways, tolls, ferries, unpaved. Changed in the route preview they hold for that trip only (`TripOptions.kt`); Settings has the usual ones. Gated and private roads are used only to reach a place on them.
- **Heading-aware starts**: the route sets off the way the car is pointing when it can.
- **Up to 2 alternatives**: clearly different (at most 70% shared). Improvement over the previous app: they are also at most 25% slower in real driving time, plus a minute's slack on short trips. Before, the 25% applied only to the search's internal cost, so the driver could be offered a route 29–34% slower.
- **Junction details** for guidance (step 4): the other ways out at each junction and how many legal choices there were.
- **App**: downloads the routing core on Wi-Fi (pinned manifest SHA-256; every part and file checked; resumes after a stop), and the test screen plans real routes offline.

## Scores
1,000 UK journeys from the scorecard: short 1–12 km, medium 12–50 km, long 50–150 km, and very long 300–650 km straight line. CI runs `tools/routing/compare.py` on every change.

**Same routes as the previous app:** all 1,000 are identical, every road node the same. None failed. CI fails on any difference.

**Correctness:** the fast search equals a plain search over every legal move. This was checked on 280 searches here, and 400 run in CI: 100 journeys with no avoid options, avoiding motorways, avoiding unpaved roads, and avoiding everything. There were 0 mismatches, and no unpacked route used an illegal move or an avoided road.

**Against OSRM, GraphHopper and Valhalla** on the same map (median ratio, DriveMate ÷ theirs):

| Band | Distance vs OSRM | vs GraphHopper | vs Valhalla | Time vs OSRM | vs GraphHopper | vs Valhalla |
|---|---|---|---|---|---|---|
| short | 1.00 | 1.01 | 1.00 | 0.75 | 0.89 | 0.94 |
| medium | 1.00 | 1.04 | 1.00 | 0.78 | 0.87 | 0.96 |
| long | 1.00 | 1.04 | 1.00 | 0.79 | 0.88 | 0.98 |
| very long | 1.00 | 1.03 | 1.00 | 0.80 | 0.88 | 0.99 |

The roads chosen match OSRM and Valhalla (distance ratio 1.00).

**Speed:** median planning time on a warm cache is 0.8–2.6 ms, against 2.2–3.9 ms for the previous Java engine on the same machine.

## Finding to act on later: arrival times
DriveMate's journey times match Valhalla's, but are 20–25% shorter than OSRM's and about 12% shorter than GraphHopper's. For short journeys the median average speed is 40 mph for DriveMate, against 30 mph for OSRM. That may be optimistic for UK towns. The speeds come from the routing core's build (map repo), not from this code. Arrival times should be checked against real drives in step 4, and against live traffic in step 7.

## Roads that are shut only at set times
School streets, bus gates, market streets, and turns banned at rush hour. The routing file leaves such roads out, so an app that
does not know their hours never uses one. `uk-timed.tsv` (Drivemate-map, `tools/routing_core/timed_roads.py`) has them with their
hours, under "optional" in `routing.json`: apps from before it never fetch it, and without it nothing changes.

- `engine/src/timed_roads.cpp`: UK clock (summer time included, whatever the phone is set to), bank holidays, hours, the file.
- `RoutingCore::timedRoute`: after the usual search, whether going over such roads near the way is quicker, or the trip starts or
  ends on one. A road counts only if it is open from the earliest to the latest the car could be there: 0.9 of the plain driving
  time less a minute, to twice that time and five minutes.
- `Navigator`: looks again with the real arrival times when the route is made and every 20 seconds, and goes another way in time.
- School holidays are not known, so school streets are shut on school-day mornings all year. A holiday that only a part of the
  country has counts as either, whichever keeps the road shut. After a stop on the way they are not used: nobody knows how long it takes.
- Hours that cannot be read, "sunrise", dates of one year, private roads and pedestrian streets are left out: shut.
- Checked by `dm_timed_eval`: every use against the hours, and short trips against a plain search of every road.

## Files
- `engine/include/dm/routing_core.hpp`: the API and the file layout.
- `engine/tools/route_eval.cpp`: `route`, `check` and `extras` modes.
- `tools/routing/fetch_core.py`: the pinned download, also used by CI (cached).
- `tools/routing/reference/`: the journeys, the previous app's routes (SHA-256 of node ids) and the open-source routers' answers.
- `app/.../routing/CoreDownloader.kt`, `RoutingController.kt`, `engine/RoutingCore.kt`.
