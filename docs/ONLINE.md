# Online extras (step 7)

All optional. Nothing here is needed to drive: routing, guidance, search and
the map work offline. The driver pastes their own keys in **Settings → Online
extras** (Paste, Test, Remove); keys stay on the phone and are never in this
repo or the APK.

| With | What it adds |
|---|---|
| TomTom key | Live traffic: the route line turns orange (slow) or dark red (stopped, closed) where TomTom reports delays; arrival times and route-preview times include the delay ("Traffic +6 min"). Refreshed every 3 minutes while driving and right after a new route; with no answer, again after 45 seconds. Online search results under the offline ones. Nearby fuel/parking/EV from TomTom, with how many EV chargers are free now. |
| TomTom key | Other roads around the car are coloured the same way, only where there is trouble. Crashes, breakdowns, closures, roadworks and queues ahead on the route: one warning on the screen and said once. |
| HERE key | Online search and nearby places (if there is no TomTom key). |

## How traffic stays on our route
TomTom is asked to rebuild **our** route through points every ~150 m
(`calculateRoute` with `supportingPoints`, `sectionType=traffic`), so it does
not swap in its own way. Its slow pieces are between its own points; the engine
(`dm::layTraffic`) projects them onto our route and returns stretches in metres;
points that left our route by more than 60 m are dropped. Level: closures,
major delays (magnitude 3+) or under 12 km/h → stopped; the rest slow.


## The delay in the arrival time
The whole delay is TomTom's time for our route less its time with clear roads (`noTrafficTravelTimeInSeconds`), because
`trafficDelayInSeconds` may leave out ordinary busy roads. `dm::layDelays` puts each queue's part where the queue is and
spreads the rest, so the delay counts down as the car gets through it, not at the next refresh. With no answer the last figures
are used for 10 minutes, then the usual delay for the time of day.

## Looking after the key
`KeyUse` counts requests by the month (shown in Settings) and holds back after trouble, each service apart:

| Answer | Wait, doubling up to |
|---|---|
| 403, key refused or free requests used up | 10 minutes, 1 hour |
| 429, too many at once | 1 minute, 15 minutes |
| No signal, or the service is in trouble | 15 seconds, 3 minutes |

TomTom's price page (23 Dec 2026) lists free requests by the **month**: 20,000 for routes, 2,500 for traffic incidents, 2,500 for
search, 200,000 for traffic tiles. Its older page still says 2,500 a day in all. At 75% of the monthly figures routine checks
come half as often, at 95% a quarter as often. They never stop, as the driver may have a bigger plan.
About 20 route checks, 24 to 50 incident checks and 220 or more tiles are used for each hour of driving.

## Roads around the car
`RoadTraffic` keeps nine vector flow tiles (zoom 13, about 5 miles across), each fetched when missing or
2.5 minutes old, only on a drive or with the app on screen. After 10 minutes with no news a colour is taken off.
The engine (`dm::readFlowTile`) keeps slow (under 65% of the clear-road speed), stopped (under 35%) and closed
roads; one direction of a two-way road is drawn on its own side.

## Trouble ahead
Incident details for the next 15 miles or so are asked for with the route traffic. `dm::layIncidents` keeps those
on our road **going our way**, joins a queue to what causes it, and drops roadworks and queues costing under 2
minutes. Shown from 2 miles away on fast roads (1 mile elsewhere); said once, never just before a turn.
Checked by `dm_drive_eval ... synthetic ... --trouble` on the 205 UK journeys. TomTom's km/h and metres become
mph, yards and miles in the app.

## Choosing the route
Owner decision (24 Dec 2026), replacing "traffic never reroutes": anything live that affects the route counts when
planning and rerouting.
- **Planning:** the usual routes show at once, then the crashes, closures and queues along the trip are fetched
  (`LiveTrouble`, areas from `dm::tripBoxes`) and the routes planned again round them. The quickest with live traffic is
  picked, unless the driver has already picked one. A way with a closed road says so and comes last.
- **Leaving the route:** the new route goes round the trouble already known, offline.
- **On the route:** checked every 3 minutes. A quicker way is **offered, never taken by itself**: "Take it" or "Stay",
  gone after 30 s, not asked again for 10 minutes or close to a turn. It must save 3 minutes and 5% of the time left by
  TomTom's times for both ways, or get round a closed road.
- **How:** `RoutingCore::liveRoads` puts the delays on the core's own roads, each direction apart, and an exact search
  uses the hierarchy's usual costs as its guide. A closed road is used only when nothing else gets there. `dm_route_eval CORE live`
  proves it against a plain search of every road.

## Speed limits and lanes
Asked for once per route (`sectionType=speedLimit&sectionType=lanes`, through our own points). TomTom's come before
the map's on the screen, in the voice and in the over-limit warning; with no key, no signal or a key that lacks them,
the map's are used. km/h becomes the UK sign's mph (`dm::ukLimitMph`); a figure that is no UK limit is ignored. A key that
refuses one of the two is still used for the other.

## Roads to check
Where the two disagree on a road the car went along, the place is kept (`dm::useProvider`, `RoadReviews`) and asked
about after the drive, at most 30 a drive, disagreements before gaps: what our map says and what TomTom says, side by side, and the
driver taps the right one, or neither (the owner's wish, 26 Dec 2026). Only that drive, and only the part that was driven: a route
that was looked at and not driven asks nothing. What TomTom says is on the phone until the question is answered, and then goes. The answer beats both maps on this phone from the next drive, and that place is not asked about again.
Nothing is sent anywhere. Sending to OpenStreetMap waits for TomTom's agreement (their terms bar using the data to help
make a map database) and, whatever they say, would only ever carry the driver's own answer.

## Testing a key
**Settings → Online extras → Test** tries each service once and lists what the key can and cannot do.
None of this has been run against the real service with a key in CI: tests use a stand-in that answers in the documented formats.

## Nearby
Fuel, Parking and EV charging buttons on Home (near you) and "Parking near
here" on arrival (near the destination). Offline from the search file's
OpenStreetMap places; online adds what the map lacks, and for EV uses TomTom's
list so each charger can show what is free.

## Not yet
`sectionType=lanes` is not in the public list of section types any more (Dec 2026): Settings → Test shows whether a key still gives them.
Google and Mapbox keys (can be added the same way if wanted); community reports
(needs a DriveMate server, after v1).

## Where TomTom's map differs from ours
On a drive with a TomTom key, once for each route: speed limits and lanes (`useProvider`), and tolls, unpaved roads and road numbers (`roadDifferences`, one request more). Every stretch where the two disagree is violet on the route with a round violet sign, comes up as a warning, and is listed under the arrival bar. After the drive the driver says which is right, for the roads really driven. For limits and lanes TomTom's is the one in use; the rest is only compared.

**Not compared: cameras.** TomTom's speed and red-light cameras are not part of an ordinary key: access is by request to its sales team (docs.tomtom.com, "Horizon safety locations", read 27 Dec 2026). Nor does it give bumps, crossings, fords and the like in the routing answer.

## Satellite pictures and shared reports
- **Satellite pictures** (`map/Pictures.kt`, `MapView::setPictures`): TomTom's satellite squares with the driver's key, off until turned on, on the phone's map only and never on a drive. Nothing is kept on the phone.
- **Shared reports** (`online/SharedReports.kt`, `server/reports/`): off, and there is no server until an address is put in Settings. How to set one up, and what to settle first: `server/reports/README.md`.
