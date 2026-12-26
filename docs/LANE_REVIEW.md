# Lanes: a computer looks, a person decides

Lane arrows come from OpenStreetMap. Some are wrong and many are missing. Rules find the likely ones; only a person can change what a driver sees.

1. **Find.** `tools/roadside/lane_suspects.py` reads the week's roads and lists: arrows for another number of lanes than the road has,
   arrows no exit matches, arrows that stop before the junction or change where nothing joins, lane counts that change for a few
   yards, and big junctions with no arrows. Most important first: bigger road, more lanes, lights or a roundabout, wrong before missing.
   A guess, where there is one, says that it is one and where it is from.
2. **Look.** `lane_review.py page LIST.tsv OUT.html` makes a page to answer on, on a phone. It links to the place on OpenStreetMap,
   KartaView and Mapillary, and sends nothing. The answers are saved as `lane-answers.tsv`.
3. **Put in.** `lane_review.py apply LIST.tsv lane-answers.tsv` adds them to `app/src/main/assets/roadside/uk-lanes-reviewed.tsv` (put
   right) or `tools/roadside/lanes-rejected.tsv` (the map is right, do not ask again until it changes). Then a pull request.

## What keeps guesses away from drivers
- The app does not read the list, only `uk-lanes-reviewed.tsv`. It starts with no roads in it.
- Every line has its source, the day of the photo, who looked and when. `apply` and CI (`lane_review.py check`) refuse a line without them, a
  reviewer that is a program, and a source that may not be used. The engine skips a line with a part missing.
- They cannot tell whether a named person truly looked. Never fill in answers for somebody.
- A line is used only while OpenStreetMap still says what it said when the person looked. After that the map wins.
- Sources: KartaView and Mapillary photos (CC BY-SA 4.0), your own photo, seen on the road, National Highways open data (OGL). Not
  Google, Bing, Apple, Waze, TomTom or HERE.

## Older lines
`uk-lanes-checked.tsv` holds ten lines Claude read from KartaView photos, with no record of a person checking them. `lane_suspects.py --unchecked` puts them
at the top of the list. When a person has answered one, take its line out of that file: `check` says so.

## How right is the map?
`--holdout` picks 200 junction approaches by chance, half at roundabouts, the same ones each week. Answer them the same way, then
`lane_review.py mark HOLDOUT.tsv ANSWERS.tsv` counts right, wrong, missing and shown but not there. `apply` refuses these places, so the
measure stays fair. Nobody has answered them yet, so there is no score. It marks the map's arrows, not what the app shows.

No program that reads photos (such as YOLO) is used: none has been tried here. One could fill in `guess` and `guess_by`; the rest stays the same.
