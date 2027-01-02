# One small drive

One simulated drive of 5.6 miles (Wells to Glastonbury: town, two roundabouts, a 60 mph road), with one missed turn, by the app's own engine. No phone, no emulator.

1. `one_drive.cpp` drives it and writes down what happened.
2. `check.py` checks every road, junction and turn of it against the rules in `laws.tsv`, by raw OpenStreetMap (`judge.py`), and then the targets in `targets.tsv`.
3. The report says OK or BROKEN for each law, and PASS, FAIL or nothing for each target. What one drive cannot show is not called a pass.

On GitHub: Actions, **One small drive**, Run workflow; another start and end can be given. It also runs when this branch changes.
Lawful means by OpenStreetMap: a sign the map has wrong, or not yet, is not seen. Map data (c) OpenStreetMap contributors, ODbL 1.0.
