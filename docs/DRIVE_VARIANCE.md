# The same drive again and again, the arrow, new routes, and the route itself

Four tests on the real UK roads, all in CI with pass marks (24 Dec 2026).

| Test | Question |
|---|---|
| `dm_track_eval` | One journey, 16 kinds of GPS receiver, another driver and other traffic each time. Is the arrow where the car is, and is the guidance the same? |
| `dm_reroute_eval` | About 780 wrong turns. Does the new route start where the car is, go its way, and leave time for its first turn? |
| `dm_steady_eval` | Does the route change when the start or the end moves 8 m? Does it loop, turn round, or stop short? |
| `tools/guidance/route_times.py` | Do OSRM and Valhalla say our route is the way to go? (By hand: it needs their UK graphs.) |

## New routes after a wrong turn
Before is the first run, before any routing fix (776 or so wrong turns; the test's own rules were tightened a little since). New roads are
300 journeys never used while fixing.

| | Before | After | New roads | Mark |
|---|---|---|---|---|
| New routes that start on another road | 131 of 1,112 | 3 of 803 | 0 of 823 | 1.5%, |
| ... that set off against the car without a word | 182 | 3 | 4 | together |
| First turn under 4 s away | 56 | 39 | 47 | 7% |
| Three or more new routes for one mistake | 63 | 2 | 5 | 1% of mistakes |
| New route after (95%) | 14 s | 17 s | 16 s | 20 s |
| Cost of the mistake (95%) | 147 s | 76 s | 71 s | 120 s |

What was wrong:
- **A route began at the nearest point drawn on a road.** A straight road has few, so one on a side street could be nearer. It now begins
  (and ends) at the nearest place on the road itself. On the 15 recorded drives the route now ends about 6 to 25 m from where the car
  stopped (tunnel drive 62 m), where it ended 35 to 110 m short.
- **The car's direction was dropped** when the road nearest the destination was cut off from the network (a gated yard). Every new route could then
  send the driver back, however far they went on. Also when the car had slowed under 7 mph.
- **A first turn a second away.** The driver goes on past it, and the route is planned from there.
- **A dead end.** The new route goes back the way the car came, and its turns were told as from the other side. Now the card and the voice say "Turn round where it is safe" first.

## The arrow (2,227 miles for each receiver; per 100 miles)
| Receiver | Runs backwards, before | after | Jumps, before | after | From the car (95%), before | after |
|---|---|---|---|---|---|---|
| usual | 42 | 0.5 | 0 | 0 | 7 m | 8 m |
| cheap | 58 | 3 | 0 | 0 | 13 m | 13 m |
| fixes 2 s old | 81 | 28 | 0.8 | 0 | 29 m | 12 m |
| a fix every 2 s | 6,317 | 0.7 | 6,098 | 0 | 17 m | 9 m |
| a fix every 5 s | 2,569 | 194 | 3,028 | 0 | 70 m | 15 m |
| reflections | 169 | 110 | 139 | 0.4 | 18 m | 16 m |
| places rounded to 11 m | 105 | 0.9 | 56 | 0 | 5 m | 6 m |

What was wrong: the app took the seconds between slow fixes for a tunnel; an update for the same moment moved the arrow at once instead of
easing; the arrow stopped 1.6 s after a fix, though a fix can be older than that when it comes; and it ran back when the car braked. It now
keeps to the road, glides, and waits for the car if up to 12 m ahead. The price is a metre on a usual phone.

## The same drive, told the same way
Of about 2,300 turns for each receiver, those said on the other drives and not on this one: at most 9 (new roads 7), told in
other words at most 3 (11), told much later than usual 2 (2). The mark is 1% each.

## The route
Moving an end by 8 m changes the time by 1 s at the median and 10 s at the 95th percentile (new roads the same). Of 282 routes timed by
OSRM and Valhalla (281 on new roads) none is a quarter and two minutes longer than their own best to both; the median is 0% longer.
Valhalla could be held to our road on under half of them.

## What this does not show
- Simulated GPS, not a phone on a road. How Android hands over late fixes is taken from its documents.
- A receiver 15 m off to one side all day, sure of itself, still gets a needless new route about every 300 miles.
- A receiver that stamps its fixes late puts the arrow about 10 m behind; the app cannot know.
- A fix every 5 s still makes the arrow step back about twice a mile.
- `medium-100`: a driver who turns onto a road the map joins to nothing (near Scunthorpe) gets routes from the nearest road it can use.
