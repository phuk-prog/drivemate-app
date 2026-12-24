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
| Lanes late | From 300 yards in town | From 30 s away (440 to 660 yards), 1,100 yards at 50 mph and over, a mile on motorways |
| Which lane is best | All that would do looked alike, and every arrow in a shared lane was lit | The ones that suit the next turn too are on a bright tile; only the arrow to follow is lit |
| Main road turns a corner, nothing said | Same road number on both sides | "Turn left to stay on the A57" |
| Roundabout exit one too low | Ways into retail parks and services were not counted | Counted |

## The rules
- **A card is something to do.** Straight on past an exit or a side road is not. If lanes leave the road there, the strip
  shows the ones that stay with "Straight on", and the card below keeps the next real turn. It is said only when the
  left lane itself leaves ("In 200 yards, use the right two lanes to stay on the A34").
- **"Keep left/right"**: two fast roads part, the exit takes lanes with it, or the road divides.
- **"Turn"** from about 50 degrees, or 30 where the road left carries straight on. **"Bear"** where a road divides.
- **Words**: lane first, then the turn ("use the left lane to turn left onto Mill Road"); one road and one place from a
  sign; "half a mile", never "980 yards"; "Continue on the M4 for 30 miles" when the next turn is over 5 miles away.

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
