# Check

`tools/check/check.sh` runs every test and says PASS or FAIL for each. On GitHub: Actions, **Check**, Run workflow. It also runs by itself early each Sunday. It only reads: nothing is published or changed.

| What | Needs the UK map |
|---|---|
| Engine tests, each against an answer worked out by hand; 15 recorded drives with a phone's faults | no |
| App tests: every card, button and setting drawn and pressed, with the real engine | no |
| The whole app (`whole/`): from the GPS chip to the speaker, the notification and the car's screen; signal lost, location off, a wrong turn, a drive cut off and carried on; every spoken command | no |
| Every sound and every notification: which, when, how loud, in which order, in a phone call, with notifications off | no |
| Facts from outside (`facts.tsv`): as they were looked up, and which are due again | no (`check.sh quick` stops here) |
| 205 drives across the UK; the same with crashes and closed roads; the same with no GPS for 40 seconds | yes |
| What is said on 167 drives: in time, once, in plain English, and how much there is to listen to | yes |
| Roundabouts with bad GPS, stops half way round and missed exits; motorway exits missed and taken; lanes from online | yes |
| Every fault of a real drive still mended (`reference/learned.tsv`) | yes |
| About 250 new drives, others each week (`FRESH=number`) | yes |
| Every card on 60 hard drives, and every move on 265, against OpenStreetMap itself (`ROADS=uk.osm.pbf` or `fetch`) | yes |
| To the letter as in another version (`SAME=main`) | yes |

## Before moving code about: same.sh
`tools/check/same.sh main` drives 265 journeys with main and with the code as it is now, and compares every card, lane, word, sound and second. Moved code must give THE SAME. For any other change it shows exactly what a driver will notice.

## The tests are tested: faults.py
- `faults.py planted`: 35 mistakes picked by hand, at least one for each kind of check, each with the check that has to notice it. One that gets by is an error. A new check gets a mistake of its own here.
- `faults.py random 20`: small mistakes anywhere in what is said and shown. Says which nobody noticed: each is an idea for a test.
- 23 more are put into the results themselves: 9 in what is said, 11 in the cards, 3 in what is lawful.

## Learning from a fault on the road
1. Find it: `dm_record_dump CORE WAYS DRIVE.csv ROADSIDE OUT --trace LAT LON` drives a recorded drive again, as the phone wrote it down. Such a file stays off GitHub: it says where somebody lives.
2. Add a line to `reference/learned.tsv`, from public road to public road, and see it fail.
3. Mend it. The line stays for good.
4. A new weekly drive that fails goes into `reference/journeys.tsv` or `learned.tsv` in the same way.

## Figures
`baseline.json` and `baseline-roads.json` hold the last figures and how far each may move. After a change that was looked at:
`python3 tools/check/check_metrics.py build/check-logs/figures-in.txt tools/check/baseline.json --update`. The map is the newest one that phones have, so a figure can move a little when the map does.

`reference/`: the journeys. Places and roads only, nobody's own drives. The drives are simulated. They do not replace one with a real phone, in a real car, with the radio on.
