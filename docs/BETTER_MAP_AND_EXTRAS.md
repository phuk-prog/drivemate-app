# Better map, better 3D and extras (29 December 2026)

Written and compiled for a phone. **Nothing here has been tested or tried on a phone or in a car** (the owner's wish).

| Part | What is new | Where |
|---|---|---|
| 3D | Houses have pitched roofs, buildings have windows, and buildings are firmer on a plain stretch. Trees stand in woods beside the road, never on a road. Speed cameras stand at the roadside as yellow boxes. The far map ends in a sky. Near a turn everything still goes faint | `heights.cpp`, `scene.cpp`, `map_view.cpp` |
| Map | Street names close up, motorway junction numbers, a sign on the route where the limit changes | `labels.cpp`, `tile_geometry.cpp`, `nativeRouteMarkers` |
| Home's map | Fuel (with its price), charging, parking and services. A tap shows the way there | `PlacesRound.kt` |
| Fuel prices | Along the route and nearby, with the cheapest marked. For the fuel in Your vehicle | `FuelPrices.kt`; made by `fuel.yml` in Drivemate-map |
| Services | How far to the next ones, up to 155 miles on | `OnTheWayList` |
| That was wrong | Keeps the last two minutes of a drive: on the Report page, and as Wrong under the large button of the Simple screen. Until then they are only in memory | `DriveLog.keep` |
| Remember to pay | A notification after a drive, and on the last day | `PayLater.kt` |
| Another phone | Settings and places in a file and back, never the keys | `Backup.kt` |
| Small print | Bigger in Settings and in the lists | |

Everything on the map has a switch under Map layers.

## What it does not know

- **3D:** roofs, windows, trees and heights that the map does not have are a guess for the look of a street. They are never used for directions.
- **Fuel prices:** as each station last reported them. Older than two days: not shown. A station is matched to the map's within 160 metres; one that does not match has no price.
- **Remember to pay:** only on a drive with a route, and only for the zones and tolls in `tools/rules/build_rules.py`. It cannot see an account or a payment. The last days were looked up on 29 December 2026: Dartford, Mersey Gateway and Tyne Tunnels the day after; London three days after; clean air zones and Oxford six days after.
- **Speed limit signs:** from our map, as on the driving screen.
