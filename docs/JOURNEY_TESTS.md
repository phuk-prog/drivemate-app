# Whole journeys with things going wrong

`engine/tools/journey_eval.cpp` types a destination, plans, drives and arrives on the real UK roads, once for each of
20 kinds of trouble and once with none. The driver is simulated apart from the app: they follow it, make mistakes, and take up a new
route when one comes. Only GPS fixes reach the app, and everything is scored against where the car truly is. CI runs it
and fails below the pass marks.

```
build/engine/dm_journey_eval CORE WAYS uk.dmsearch tools/guidance/reference/journeys.tsv --max-km 60 --roadside FILES [--only city,jam] [--log out.txt]
```

## Scores, 24 Dec 2026
"Before" and "after" are the same drives, on the two sets of journeys used while fixing. "New roads" is a third set, run once at the end.

| | Before | After | New roads | Pass mark |
|---|---|---|---|---|
| Faulty drives | 5,963 | 5,963 | 4,756 | |
| New routes for nothing | 2,476 | 23 | 21 | 1 drive in 100 |
| "You have arrived" when not there | 319 | 1 | 1 | 1 in 1,000 |
| Turns spoken in time | 95.9% | 99.8% | 99.7% | 99.5% |
| Directions said in the wrong place | 298 | 29 | 23 | 1 in 1,000 |
| New route after a mistake (95% within) | 9 to 12 s | 6 to 7 s | 6 s | 8 s |
| Place found with two letters swapped | 16% | 88 to 93% | 94% | 85% |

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

## What this does not show
- The GPS faults are made up to look like known ones. A real phone in a real city will differ.
- Without GPS the car is carried on at the speed it had, faster or slower where the road usually is. If it stops, the
  place shown is wrong until GPS is back: up to 0.7 miles after 90 s in these tests.
- Journey times here test the sums, not the traffic: the simulated car drives at our own expected speeds. See GUIDANCE.md
  for real drives (14% out on average; the target is 10%).
- A fake location that moves smoothly (deliberate spoofing) is not detected.
