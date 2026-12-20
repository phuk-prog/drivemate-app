# Online extras (step 7)

All optional. Nothing here is needed to drive: routing, guidance, search and
the map work offline. The driver pastes their own keys in **Settings → Online
extras** (Paste, Test, Remove); keys stay on the phone and are never in this
repo or the APK.

| With | What it adds |
|---|---|
| TomTom key | Live traffic: the route line turns amber (slow) or dark red (stopped, closed) where TomTom reports delays; arrival times and route-preview times include the delay ("Traffic +6 min"). Refreshed every 3 minutes while driving and right after a new route. Online search results under the offline ones. Nearby fuel/parking/EV from TomTom, with how many EV chargers are free now. |
| HERE key | Online search and nearby places (if there is no TomTom key). |

## How traffic stays on our route
TomTom is asked to rebuild **our** route through points every ~150 m
(`calculateRoute` with `supportingPoints`, `sectionType=traffic`), so it does
not swap in its own way. Its slow pieces are between its own points; the engine
(`dm::layTraffic`) projects them onto our route and returns stretches in metres;
points that left our route by more than 60 m are dropped. Level: closures,
major delays (magnitude 3+) or under 12 km/h → stopped; the rest slow.
Owner decision kept: traffic colours the line and the times, it does not reroute.

## Nearby
Fuel, Parking and EV charging buttons on Home (near you) and "Parking near
here" on arrival (near the destination). Offline from the search file's
OpenStreetMap places; online adds what the map lacks, and for EV uses TomTom's
list so each charger can show what is free.

## Not yet
Google and Mapbox keys (can be added the same way if wanted); community reports
(needs a DriveMate server, after v1).
