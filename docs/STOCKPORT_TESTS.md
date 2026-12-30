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
