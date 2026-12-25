# Guidance audit: cards, arrows, lanes and words

From the owner's drive in December 2026: lanes came late or did not show the best one, small bends were drawn as big
turns, "continue" was drawn as a right bend, and an exit looked like another lane. All of it was real. This is what was
found on 205 UK journeys (12,139 miles), what the rules are now, and how CI checks them.

`tools/guidance/audit.py` measures the arrows against the road's own geometry, and exit numbers, sides and lanes against
Valhalla (an open-source engine) driven along the very same roads. Its answers are kept in
`tools/guidance/reference/valhalla.tsv`; `valhalla_reference.py` makes them.

## Scores

| | Before | Now | 260 random journeys, not looked at while fixing | Mark |
|---|---|---|---|---|
| Cards | 6,968 | 4,166 | 3,912 | |
| Cards with nothing to do | 3,080 (44%) | 16 | 19 | 1% |
| Arrows within 30 degrees of the road | 91.4% | 97.5% | 96.3% | 95% |
| Corners at a junction not announced | 69 | 34 | 17 (4,312 miles) | 1 in 250 miles |
| Roundabout exit number the same | 89.2% | 97.2% | 96.8% | 96% |
| Lanes shown where marked and it matters | 70.6% | 93.6% | 92.1% | 92% |
| Lanes the same | 97.2% | 97.8% | 96.4% | 95% |
| Instructions too long to take in | 56 | 3 | 1 | 0.5% |

The random journeys passed the first time they were run. Three small faults seen on roads around Stockport were fixed
after that, and the figures here are from after. The arrow figure for "before" leaves out the worst of it: 2,501 of the
3,080 "continue" cards were drawn as a fork, typically bending 15 degrees on a straight road.

## What was wrong

| Seen | Cause | Now |
|---|---|---|
| A right bend for "continue" | Near an exit the card drew a fork with its arms spread evenly, so the road going on always leaned away from the exit | Going straight on is no card. Forks draw the way to take at its own angle |
| An exit looks like a lane | The same fork | The same |
| A big turn for a little bend | Every "keep" was drawn at 40 degrees and every "turn" at 90 | Drawn at the road's angle, within what the words say |
| A hairpin for an ordinary turn | Two turns made into one had their angles added, though they share the metres between them | Measured from the way in to the way out |
| Lanes missing | One lane without an arrow hid them all; a central gap or two arrows for one turn did too | A lane with no arrow goes ahead. Arrows are matched to the roads that leave, in order from the left |
| Lanes late | From 300 yards in town | From 30 s away (440 to 660 yards), 1,100 yards at 50 mph and over, a mile on motorways. From 25 Dec 2026 as Waze: 1,100 yards on both, 550 yards elsewhere |
| Which lane is best | All that would do looked alike, and every arrow in a shared lane was lit | The ones that suit the next turn too are on a bright tile; only the arrow to follow is lit |
| Main road turns a corner, nothing said | Same road number on both sides | "Turn left to stay on the A57" |
| Roundabout exit one too low | Ways into retail parks and services were not counted | Counted |

## The rules
- **Nothing is shown twice.** From lane range on, the lanes are the card: big, with one line under them for what they do
  not say (how far, which road, the exit number at a roundabout). No second arrow and no "turn right" in words, except
  where bare lanes do not show the way.
- **A card is something to do.** Straight on past an exit or a side road is not. If lanes leave the road there, they take
  the card's place for that junction with "Straight on", and the next real turn waits on the line below. It is said only when the
  left lane itself leaves ("In 200 yards, use the right two lanes to stay on the A34").
- **Staying on a motorway past a lane that leaves** (four lanes, the left one goes to the exit, three go on). Never a "keep right"
  arrow: the road does not turn. The lanes come up 1,100 yards before with "Stay on the M6", and the voice says once "In half a mile, use
  the right three lanes to stay on the M6". Android Auto shows the same.
  - Where the map has no painted arrows but has the number of lanes (4, then 3 after the exit), the lanes come from that, staying on
    or leaving. Where the arrows and the number differ, the arrows count.
  - **Only the lanes that are on the road here.** On three lanes the screen shows three, and the fourth appears where it opens. The same
    when taking the exit: the left of three lanes first, then the new one. Where the number of lanes earlier on cannot be
    explained (a lane ends, or the car is still on the slip road), the turn card shows until the lanes match. `dm_screen_eval`
    compares the screen with the road: on motorways it was wrong 28% of the time, now 0.4% (new roads 0.1%, mark 2%).
  - A lane that opens only for the exit has nobody in it: shown (from a quarter of a mile before), not said.
    One open for half a mile, or that the driver joined on, counts as a lane people are in, and is said.
  - An exit that shares the left lane (it goes both ways) needs nothing.
- **"Keep left/right"**: two fast roads part, or the road divides.
- **"Turn"** from about 50 degrees, or 30 where the road left carries straight on. **"Bear"** where a road divides.
- **Words**: lane first, then the turn ("use the left lane to turn left onto Mill Road"); one road and one place from a
  sign; "half a mile", never "980 yards"; "Continue on the M4 for 30 miles" when the next turn is over 5 miles away.

## Three engines and longer drives (24 Dec 2026)
Valhalla, OSRM and GraphHopper were each built for the whole UK and run along DriveMate's own routes: 60 drives of 80 to
700 miles, 160 across 40 towns and cities, 80 in the country (`dm_make_journeys`, `ask_engines.py`, `vote.py`). Where two
or more of them agree:

| | Set used while fixing, 17,036 miles | Unseen set, 15,892 miles, first run |
|---|---|---|
| Roundabout exit number the same as the majority | 97.9% of 1,550 | 98.0% of 1,562 |
| Left and right the same | 99.6% of 2,040 | 99.5% of 2,025 |
| Lanes the same (Valhalla and OSRM) | 99.2% of 795 | 99.9% of 695 |
| Turns two or more give and we do not | 19 of 1,875 | 21 of 1,836 |

About 1 drive in 20 is left out: that engine would not follow the same road. The disputed sides are kinks of a few metres
in the map; the arrow follows the road there. What it found:

| Found | Now |
|---|---|
| A road that goes straight on under its own name while the route curves off it (St James' Boulevard, Newcastle), or a corner that starts some metres after the roads part (Knightsbridge): silence | Measured where the corner is done; said |
| An exit that is there but banned from this road was not counted | Counted: the driver sees it |
| Paint for a junction read at the side street before it: "straight on" with the wrong lanes | Belongs to the junction it is for |
| A staggered crossroads: "turn left", "turn right" within 5 yards | "Go straight over the crossroads" |

## The screen, second by second
`dm_screen_eval` (in CI) drives the same 300 journeys and watches the panel twice a second for flicker, lanes that go up
too late, a voice that names other lanes than the screen, a distance that goes up, a jumping arrival time and a blinking
speed limit. It found: the last turn's card coming back for a second, lanes that vanished when the car slowed down, the
voice giving the turn's lanes while the screen showed the junction before it, and the limit sign going blank at gaps of a
few metres in the map. All fixed; both sets pass every mark.

## What others do (public documents, December 2026)
- Waze: under about 45 degrees is "keep", over is "turn"; the best continuation gets no instruction, and a lane reminder
  there can be shown without words.
- Mapbox and Valhalla tell lanes that will do from the ones that also suit what follows, and name the arrow to follow.
- OsmAnd speaks about 22 s and 7 s before a turn, close to our 25 s and 7 s.

## What this does not show
- Lanes are only as good as OpenStreetMap: most junctions have none, and then none are shown. A TomTom key may add some.
- Agreeing with another engine is not the same as being right: both read OpenStreetMap.
- The voice and the screen have not been checked on a phone on the road since these changes.
- Android Auto shows the lanes for a turn, not those for going straight on.

## Lanes that open for an exit: what others do (25 Dec 2026, public pages)
- Waze: "all lanes on the road" at the top, on motorways from about 1 km (Waze Help; press). A map editor reports that it can show the
  next stretch's lanes before the car is on it, and that this confuses.
- TomTom GO: a banner with all the lanes and the one to use, then a drawing of the junction close to it (press).
- HERE's kit for app makers gives both: the lanes for the next turn, and the lanes where the car is.
- Google's newest version, in one car model, uses its camera to see the car's own lane (press). A phone app cannot.
- None says publicly what it does in the last few hundred yards where a lane opens. This was read, not driven.

## Marked against photos of the road, 25 December 2026

Everything above compares DriveMate with the map, or with engines that use the same map. This compares it with the road.
`tools/guidance/reference/road-key.tsv` holds 117 junctions, read by eye from KartaView street photos before looking at the
app's answer. `tools/guidance/road_key.py` marks a guidance dump against it, and CI runs it.

| | Right | Wrong lanes | Missing | Shown, not needed |
|---|---|---|---|---|
| Build 211 | 103 (88.0%) | 8 | 6 | 0 |
| Now, without lanes taken from these photos | 105 (89.7%) | 7 | 5 | 0 |
| Now | 108 (92.3%) | 7 | 2 | 0 |

- 170 junctions were looked at; 53 were left out: road works, or the lanes could not be seen.
- As first read, 81% matched. Each miss was then looked at larger, and nine readings were wrong or against the rules (listed
  in the file). Matches were not looked at again, so the score may be a little kind.
- One fault was the app's: arrows on the map for fewer lanes than the road has (M6 junction 21A) hid the lanes. Now the
  number of lanes counts. It changed 7 places on 1,165 journeys. It was found on the first 73; the 44 read afterwards did not gain.
- The nine left come from the map: a lane too few or too many (M74, M60 twice, M27, A1(M), M1), arrows that differ (M25), or
  none (A5, A92).
- Three junctions were put right from their own photos (`uk-lanes-checked.tsv`), so they no longer test anything.
- Lanes painted with a road number ("A5 E", Weeford Island) cannot be written as arrows. Trying it lit the wrong lane, so it was
  taken out.

## What else to compare with, 25 December 2026

| Source | Lanes | Use |
|---|---|---|
| Street photos (`road_key.py`) | What is painted | The answer key. Runs in CI |
| TomTom (Settings > Compare lanes, or `tomtom_lanes.py`) | Its own map, with the lane to follow | Best other map to mark. Needs a key that gives lanes. Its terms (11.6.10) ban comparing with competitors without written approval; the owner says he has it (25 Dec 2026). Only the marks are kept |
| National Highways (`national_highways.py`) | Number of lanes, England's motorways and main A roads, updated daily, open licence | Places to look at |
| HERE | Its web routing gives no lanes; only the paid Navigate kit does. Its terms ban using it to improve a competing product | Not used |
| Valhalla, OSRM, GraphHopper | The same OpenStreetMap as ours | Tests our rules, not the map |

National Highways against our map, on 5,277 miles of road from 1,165 journeys: the same number of lanes on 92% of motorway
and 96% of A road. Where they differ between exits, 18 photos could be read: 10 backed National Highways, 7 our map, 1
neither. Near exits (39 junctions of the road key) photos backed our map 34 times and National Highways 21, as it leaves
out most lanes that open for an exit. So it is not copied into the app.
