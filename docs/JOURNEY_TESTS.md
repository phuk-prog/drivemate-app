# Whole journeys with things going wrong

`engine/tools/journey_eval.cpp` types a destination, plans, drives and arrives on the real UK roads, once for each of
36 kinds of trouble and once with none. The driver is simulated apart from the app: they follow it, make mistakes, and take up a new
route when one comes. Only GPS fixes reach the app, and everything is scored against where the car truly is. CI runs it
and fails below the pass marks.

```
build/engine/dm_journey_eval CORE WAYS uk.dmsearch tools/guidance/reference/journeys.tsv --max-km 60 --roadside FILES [--only city,jam] [--log out.txt]
```

## Scores, 24 Dec 2026, harder test
The test now has 16 more kinds of trouble (among them two mixes of 3 to 6 at random), drivers of different speeds, a wandering
map error, and tighter marks. "Before" is the app of #83 and "after" this one, on the same finished test. "New roads" are 260
journeys between random places, never driven while fixing.

| | Usual roads, before | after | New roads, before | after | Pass mark |
|---|---|---|---|---|---|
| Drives | 4,513 | 4,512 | 8,978 | 8,978 | |
| Arrival said | 96.6% | 99.98% | 96.5% | 99.99% | 99.9% |
| New routes for nothing | 250 | 18 | 484 | 22 | 1 drive in 200 |
| Six new routes within a minute | 34 | 0 | 58 | 0 | 1 in 1,000 |
| Sent back to a stop already visited | 89 | 0 | 204 | 0 | 0 |
| Turns spoken in time | 99.77% | 99.83% | 99.80% | 99.79% | 99.7% |
| Directions said in the wrong place | 34 | 28 | 63 | 57 | 1 in 2,000 |
| New route after a mistake (95% / 99% within) | 7 / 10 s | 8 / 14 s | 7 / 10 s | 8 / 15 s | 8 / 15 s |
| Place found with a slip of the finger | 87% | 96% | 89% | 96% | 90% |
| Big town typed by name comes first | 65% | 100% | 65% | 100% | 99% |
| Slowest key press in the search box | 1.3 s | 0.3 s | 1.5 s | 0.3 s | 2 s |

The price: being surer that the car has left makes a new route 1 s later as a rule, and 4 to 5 s later in the worst 1 in 100.

After the first run on the new roads, one mark was missed: four "impossible" states, all with no GPS for three minutes while the
driver ignored the route. The test no longer counts distance from the car while there is no GPS. The big-town fault was also found
then, so the new roads are no longer unseen for search. A further
set of 152 journeys (5,500 drives) used while fixing still just misses two marks: 99% of new routes within 16 s (mark 15 s), and
99.68% of turns spoken (mark 99.7%), most of those missed being turns taken during three minutes without GPS.

## What was wrong, and the fix
| Trouble | What happened | Now |
|---|---|---|
| Tall buildings push GPS 25 m to one side | New route after new route | The car has only left if it steered there (Doppler heading) and there is a road there for it to be on |
| Eight false fixes in a row | A new route every time | A leap no car could make is not believed for 12 s; the car is carried along the route |
| One fix of 0,0 or no number; late and repeated fixes | The drive broke: "arrived" at once, then silence | Dropped, or put where it belongs in time |
| Crawling at 1 to 2 mph | The phone's speed was ignored, so the arrow could spin round | The speed counts at any speed |
| Driving back the way it came | Not noticed for up to two minutes: the car was still on the line | Noticed after four fixes |
| GPS back after a queue in a tunnel | New route: the car was not where it had been carried to | Looks for the car anywhere it could have got to |
| No GPS for over 30 s | One turn after another read out while the car stood still | Waits at the next turn. From 12 s a direction starts "No GPS signal. Next, ..." |
| The route passes the destination before going round to it | "You have arrived" up to half a mile early | Only at the end, or parked beside it |
| Two steps a few metres apart | The second was sometimes swallowed | Said |
| GPS off to one side for minutes | New route after new route | The steady part of the error is learned and taken off |
| A stop on the way | Not ticked off if the car stood round a car park from it, so a wrong turn led back to it | "You have reached your stop", once, and it is gone |
| Parked a street short of the place | "You have arrived" never came | Said after 45 s standing within 140 yards (2 minutes if lights are just ahead) |
| Driver ignores the route | A new route every few seconds | After three in a minute they wait 10 s, then 20 s |
| "leeds" typed in Bristol | Leeds Building Society, Bristol, came first | Cities and big towns come first by their whole name |

## What this does not show
- The GPS faults are made up to look like known ones. A real phone in a real city will differ.
- Without GPS the car is carried on at the speed it had, faster or slower where the road usually is. If it stops, the
  place shown is wrong until GPS is back: up to 0.7 miles after 90 s in these tests.
- Journey times here test the sums, not the traffic: the simulated car drives at our own expected speeds. See GUIDANCE.md
  for real drives (14% out on average; the target is 10%).
- A fake location that moves smoothly (deliberate spoofing) is not detected.
