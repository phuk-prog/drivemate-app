# Target lab

Tests DriveMate against its 122 targets (114 once the 8 duplicates are out: `targets.tsv`) with no phone and **at most five simulated drives**.
It starts afresh: no old figure, journey, recording or checker is read.

## The lanes, side by side
A push runs only those the change can touch; **Actions, Target lab, Run workflow** runs one or all.

| Lane | What | Drives |
|---|---|---|
| legal | `audit.py`: every road and every turn rule of the whole UK, put to the engine's own road network: banned moves, closed roads, one-way roads, speed limits. `official.py`: the same network against National Highways' and councils' own data | 0 |
| drives | `batch_drive.cpp`: one each of clean, missed turn, no GPS for 20 s, poor GPS; one each of local, regional, national, long. Then `judge.py` looks at every metre, junction and instruction | 4 |
| search | `search_lane.py`: 1,000 real streets, in full, half typed, with one slip | 0 |
| app | `app_lane.sh`: the real app on an emulator: starts, memory, crashes, one drive from GO to arrival | 1 |

`score.py` puts the results beside the targets: PASS, FAIL, NOT YET (too few to prove it), TO CHECK (a person looks at the places listed) or NOT TESTED.
Nothing is passed for lack of a measurement.

Why so few drives are enough here: what is lawful does not depend on driving, so it is checked on every road at once. Driving is only needed for GPS, timing and speech.
What few drives cannot do is prove 99.99%: those targets stay NOT YET.

## The law
`legal-rules.tsv`: each rule, the Act or the Highway Code rule behind it, and the check that looks for it, or that none does yet. `sources.tsv`: the official sources, and what each needs.
The judge and the audit go by raw OpenStreetMap; where official data differs the place is listed for a person, because either may be wrong. None of this is legal advice.

## Run it here
```
target-lab/build.sh
target-lab/run.sh DATA SEED results          # DATA: uk.dmcore, uk.dmcore.ways, roads.osm.pbf
python3 target-lab/audit.py build/lab/junction_audit DATA/uk.dmcore DATA/uk.dmcore.ways DATA/roads.osm.pbf audit.json
python3 target-lab/official.py build/lab/official_check DATA/uk.dmcore official.json
python3 target-lab/score.py report.md results/small results/judged audit.json official.json search.json
```
The same seed gives the same drives.

## What it cannot say
- A sign put up last week, or wrong in every source, is not seen.
- Times are a computer's, multiplied by 6 as a guess at a mid-range phone (`SLOWER`). Battery, heat and true frame rate need a phone.
- Time of arrival (9.01-9.03) needs real journeys to compare with.
- Map drawing (M), faults (F) and the rest marked NOT TESTED are still to write.

Data: (c) OpenStreetMap contributors, ODbL 1.0. National Highways and councils: see `sources.tsv`.
