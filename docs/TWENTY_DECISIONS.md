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
| 7 | Routes for the vehicle | Built | Says so when a vehicle's limits cannot be looked up; when to leave. The quickest, the shortest or the least fuel: the last two by a search of their own, road by road (`lessOf` in `routing_core.cpp`), among ways no more than two fifths and ten minutes longer. Fuel is a model (`energy.hpp`) to compare by, never told in litres. Too long a trip to look at: the quickest, and it says so |
| 8 | Lanes | Built, part | Added: no lanes while the place is not sure. The checked-lane list is there but nobody has checked any yet |
| 9 | Voice | Built | All, Brief, Mute. Each line has a priority and is dropped when its turn is passed or the route has changed. The log has when the phone began to play it, or why not |
| 10 | GPS states | Built | Acquiring, tracked, estimated, held, recovering; age of the last fix and of the last believed one; no moving on after 4 minutes without a fix |
| 11 | Safety | Built | Added: over the limit only after 2 seconds of a sure position, or by a lot; typing and Settings locked while moving |
| 12 | Free Drive | Built, part | `free_drive.cpp`: the road, its limit and its cameras, with no route. GPX. Hazards shared without a server: as a message that DriveMate reads back (`SharedHazards.kt`); it only warns, and never changes a route. **Not built:** camera-assisted driving: the document wants a separate yes. In its place a break reminder every two hours (`BreakClock.kt`) |
| 13 | Arrival and the parked car | Built | A pin for each car, kept until that car is driven; by Bluetooth only when asked for. Ways in from OpenStreetMap for some 42,000 places (`doors.cpp`), and where the driver left the car the last time. Nobody has verified them, and most places have none |
| 14 | Search on the way, electric range | Built | Fuel, food, chargers along the way with the extra minutes by our own router; a charging plan (`charging.cpp`) with stops, minutes and what is left, from the driver's own figures. It plans only with chargers whose plug and power OpenStreetMap has: 1,601 of 7,443, 634 of them rapid. Often it will find no plan, and says so |
| 15 | The car | Built | Output chosen for each car, with what to do when it has gone and where it plays now; asks when a chosen car connects; "Just drive" on the car's screen |
| 16 | Camera | Built | Seven modes with one order (`cameraMode`), in the drive log; less movement by choice or with Android's animations off. The eighth, quality, is `Heat.kt` as before |
| 17 | 3D map | Built, part | Heights of buildings where OpenStreetMap has them, bridges and tunnels. Hills are shaded from OS Terrain 50 (free, Great Britain only); the ground itself stays flat. The file comes with the map updates |
| 18 | Safe map downloads | Built | Signed lists (`ListTrust.kt`), nothing older than what is there. Works once the key is in Drivemate-map's Actions secrets |
| 19 | Privacy | Built | Offline only; a yes for each online use; everything kept, with Delete; a file without keys or places. Live trip sharing without a server: text messages to one person, asked for on each trip, five at the most, with the arrival time and never the place (`TripTexts.kt`) |
| 20 | In stages, with evidence | Open | This list. Phones, cars, roads, battery and sunlight are still to be tried |

## Taking one back
Miles, Brief, Offline only, parking by Bluetooth, the shortest or least fuel, break reminders and less movement are settings; as installed they are as before, but for the
distances (yards now only below a tenth of a mile), the shape of Settings, the break reminder (on) and going to a main door where one is known. Free Drive, electric range and stops on the way do nothing until used. Signed lists:
see Drivemate-map's `tools/updates/README.md` before setting or removing the key.
