# The 20 approved decisions: what is in the app

The owner's document "DriveMate Approved Improvements and Outcomes" (26 December 2026), decision by decision. **Built** means written, wired in
and compiled. It does not mean tried: nothing here has been run on a phone, in a car or on a road, and its tests were not run when it was
written. The twenty separate papers it refers to were not at hand; where it leaves a number open, the number here is ours.

| # | Decision | State | What was there, and what was added |
|---|---|---|---|
| 1 | Our own architecture | Kept | No outside engine. New logic is in `engine/`; the bridge holds none |
| 2 | Colours with one meaning | Built before | `Brand.kt`, `Theme.kt`, `style.cpp`: four looks, one set of roles. New screens use the same roles |
| 3 | Home docked at the bottom | Built | Was there. Added: "Just drive", "Food and more", how long ago and how surely the car was left |
| 4 | Route preview | Built | Added: any number of stops, moved, removed and put in the quickest order; what is on the way; "be there at"; GO grey until the way asked for is ready; an answer to an old question is thrown away |
| 5 | Driving screen | Built | Added: distance only counts down, "Now" at the turn, "?" where the limit is not known, weather out of the way near a turn |
| 6 | Settings | Built | Five parts, search by any word, Advanced in each part, only when parked or for a passenger. Miles or kilometres by one formatter (`uk_distance.hpp`) for screen, voice and car |
| 7 | Routes for the vehicle | Built, part | Added: says so when a vehicle's limits cannot be looked up; shortest of the ways found; when to leave. **Not built:** eco, and a true shortest route: the map's search is built on time |
| 8 | Lanes | Built, part | Added: no lanes while the place is not sure. The checked-lane list is there but nobody has checked any yet |
| 9 | Voice | Built | All, Brief, Mute. Each line has a priority and is dropped when its turn is passed or the route has changed. The log has when the phone began to play it, or why not |
| 10 | GPS states | Built | Acquiring, tracked, estimated, held, recovering; age of the last fix and of the last believed one; no moving on after 4 minutes without a fix |
| 11 | Safety | Built | Added: over the limit only after 2 seconds of a sure position, or by a lot; typing and Settings locked while moving |
| 12 | Free Drive | Built, part | `free_drive.cpp`: the road, its limit and its cameras, with no route. GPX. **Not built:** sharing reports with others (needs a server and rules against abuse); camera-assisted driving is research only, by the document |
| 13 | Arrival and the parked car | Built, part | A pin for each car, kept until that car is driven; by Bluetooth only when asked for. **Not built:** verified entrances: there is no data |
| 14 | Search on the way, electric range | Built, part | Fuel, food, chargers along the way with the extra minutes by our own router; range from the driver's own figures. **Not built:** a full charging plan: the map has no speeds or plugs |
| 15 | The car | Built | Output chosen for each car, with what to do when it has gone and where it plays now; asks when a chosen car connects; "Just drive" on the car's screen |
| 16 | Camera | Built | Seven modes with one order (`cameraMode`), in the drive log; less movement by choice or with Android's animations off. The eighth, quality, is `Heat.kt` as before |
| 17 | 3D map | Part, before | Heights where OpenStreetMap has them, bridges and tunnels. **Not built:** terrain: no height data has been chosen or licensed |
| 18 | Safe map downloads | Built | Signed lists (`ListTrust.kt`), nothing older than what is there. Works once the key is in Drivemate-map's Actions secrets |
| 19 | Privacy | Built, part | Offline only; a yes for each online use; everything kept, with Delete; a file without keys or places; arrival time sent as words. **Not built:** a live link: needs a server, which the document does not approve |
| 20 | In stages, with evidence | Open | This list. Phones, cars, roads, battery and sunlight are still to be tried |

## Taking one back
Miles, Brief, Offline only, parking by Bluetooth, shortest first and less movement are settings; as installed they are as before, but for the
distances (yards now only below a tenth of a mile) and the shape of Settings. Free Drive, electric range and stops on the way do nothing until used. Signed lists:
see Drivemate-map's `tools/updates/README.md` before setting or removing the key.
