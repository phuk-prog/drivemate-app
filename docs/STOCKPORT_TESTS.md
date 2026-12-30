# Build 1016: what the Stockport tests found (30 December 2026)

Peter: fix the three faults of the Stockport test, show no lanes where every lane the driver can be in goes on, and make the test harder.

## Changed in the app
- **No lanes past a lane that was only added for a turning** (`addedToLeave`, `guidance_ctx.hpp`; `stay` in `guidance.cpp`). Lanes show, and are
  said, only where a lane that people have been in for a while leaves the road, or for a driver who has just joined on it.
- **Wrong way** (`wrong_way.cpp`): told on slip roads, one-way streets and carriageways far enough apart. Where the two sides are 12 to 14 m
  apart (much of the A34) a phone's GPS cannot tell them apart, and nothing is said.
- **Shorter lines**: a lower limit is added to a direction only when there is time to say both. "Then turn right" instead of the last
  direction over again. A camera or the like waits for the line being said.
- **"Go past this exit"** and "not the one before it" are no longer both said.
- **A new route made without GPS** (a closure while in a tunnel) stays a guess: "You have arrived" was said up to 0.9 miles early.
- **The start of a drive** beside a later part of the route: the first turns are no longer skipped.
- **A receiver that gives no direction** is no longer proof that the car has left the route.

## The harder test
`dm_journey_eval ... --hard 1`: 6 m of wandering GPS and one fix in 33 missing on every drive, two faults at a time, mixes of five to eight,
and four new faults (six wrong turns, four GPS losses each at a turn, GPS 20 m off at every turn, every place two seconds old). Tighter
marks: five seconds' notice, lines that run into each other, false warnings of the wrong way.
`dm_wrong_way_eval`: every one-way road of an area, driven both ways, and properly with the GPS 25 m off.

## Results, on 140 routes not used while fixing (5,740 harder drives)
| | 1015 | 1016 |
|---|---|---|
| Arrived | 5,740 | 5,740 |
| Mistakes noticed | 1,924 of 1,930 | 1,915 of 1,919 |
| Turns spoken | 99.66% | 99.67% (mark 99.7%) |
| New routes for nothing | 141 | 114 (mark 29) |
| Lines that run into each other | 836 | 378 (mark 462) |
| False warnings of the wrong way | 231 | 1 (mark 0) |
| "Arrived" too early | 4 | 1 |

The ordinary test (one fault at a time, 45 Greater Manchester routes, 1,643 drives): every mark met. The harder one still misses the marks
for needless new routes, turns spoken and false wrong-way warnings. Most needless new routes come with a GPS that is badly wrong for a while.
