# Check

`tools/check/check.sh` runs every test and says PASS or FAIL for each. On GitHub: Actions, **Check**, Run workflow. It never starts by itself.

| What | Needs the UK map |
|---|---|
| Engine tests, 15 recorded drives with a phone's faults | no |
| App tests: every card, button and setting drawn and pressed, with the real engine | no (`check.sh quick` stops here) |
| 205 drives across the UK: every turn said, cameras and lower limits said, no needless new route | yes |
| What is said on 167 drives: in time, once, in plain English | yes |
| Roundabouts with bad GPS, stops half way round and missed exits | yes |
| Motorway exits missed and taken | yes |
| Lanes from online, right and wrong ones, before 390 exits | yes |
| Cards on 60 hard drives against OpenStreetMap itself (`ROADS=uk-latest.osm.pbf`; not on GitHub) | yes |

- **The tests are tested.** 20 kinds of mistake are put in on purpose (9 in what is said, 11 in the cards), and each has to be noticed.
- **Nothing may get worse.** `baseline.json` holds the last figures and how far each may move. After a change that was looked at:
  `python3 tools/check/check_metrics.py build/check-logs/all-drives.txt tools/check/baseline.json --update`.
- The map is the newest one that phones have, so a figure can move a little when the map does.
- `reference/`: the journeys. Places and roads only, nobody's own drives.
- The drives are simulated. They do not replace one with a real phone.
