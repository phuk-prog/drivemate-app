# Milestone 01 — fresh baseline, first native product probe

Pinned main: `454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6`.
Map main: `b13eb6fbf4336503dd440e24a9579d07f8f4f2e5`.
Alternate implementation (inventory only): `67cb0cb99fb453e365d17e4a9c4df714158e17c4`.
No historical tests, fixtures, helpers or expectations were used; no existing file removed or modified.

## Work completed
- `source-inventory.json`: 330 primary app/native/config candidate files, 27 map candidates and 269 alternate implementation candidates, each pinned by blob SHA. Manifest components and permissions are initial declarations, not merged-manifest proof or full feature coverage. All source groups remain NOT_STARTED for full audit; isolated checks below have their own evidence.
- `oracle.py`, `evaluate.py`, `fixtures-v1.json`, `test_oracle.py`: independent small-graph oracle, turn constraints, strict eligibility and candidate route judging. 14 self-test methods passed, including independent enumeration of 300 seeded graphs, metamorphic checks and deliberate faulty outputs. The oracle-only result is not a DriveMate route score. No adapter, real road truth, times, via-way restrictions, full vehicle profile, or live traffic model yet.
- `gps_probe.cpp`, `gps-probe-result.tsv`: first actual native product probe, compiled unchanged pinned production GPS filter, geometry, GNSS quality and motion sources. Nominal northbound trajectory, no fix, rejected jump, outage, time ordering, malformed samples and compound faults. The independent synthetic reference uses 111195 metres/degree, not production geodesy.

## First defect candidate DM-GPS-001
The final three checks intentionally reproduce the same compound fault. A settled 10 m/s northbound track receives an isolated 500 m positional outlier with an 80 m/s southbound reported Doppler velocity. The position gate rejects the outlier, but the estimate accepts most of the velocity and reverses, leaving approximately 77.6 m/s and a large subsequent track error. User-facing impact and reachability through Android location and navigation layers remain unverified. Provisional robustness envelope: no greater than a 15 m/s change in one second under this compound invalid input and no greater than 50 m position error around the known simulated path; not a statutory speed or acceleration standard. This is an independently reproducible native-level finding, not a real-world crash or a legal violation.

Next: check consumer-level impact, simulate legitimate Doppler despite poor position, emergency braking, recovery from true relocation and timestamp gaps; then compare a narrow consistency gate against this frozen failing case, preserving legitimate GPS recovery and measuring adverse effects. No product implementation changed in this baseline.

## Reproduce (Python 3.12.16 and g++ 14.2.0 used locally)
From root of the audit branch, with Python 3 and a C++20 compiler:
```sh
python3 -m unittest discover -s audit-cleanroom -p 'test_oracle.py' -v
python3 audit-cleanroom/evaluate.py audit-cleanroom/fixtures-v1.json
g++ -std=c++20 -O2 -Wall -Wextra -I engine/include audit-cleanroom/gps_probe.cpp engine/src/{gps_filter,geo,gnss_quality,motion_sensors}.cpp -o /tmp/dm-cleanroom-gps
/tmp/dm-cleanroom-gps
```
The GPS executable intentionally returns nonzero when detecting a failure; do not rewrite expectations to make it green.

## Next gates
1. Freeze fresh directed route adapter and independent route fixtures, run native graph and replay integration; extend oracle to complex restrictions.
2. Expand GPS cases to parallel roads, urban reflections, tunnels, stops, clock drift, recovery and deliberate joint faults; test route matcher and navigation consumers.
3. Download and hash actual map artifacts, verify decompression, tile and routing schema, region seams, route topology, then independent UK road rules.
4. Build Android with a fresh isolated test workflow and simulator where supported; test permission, lifecycle, visual/audio consistency and all app surfaces. No physical device available; emulator/host evidence cannot certify hardware behaviour.
5. Compare equivalent lawful routes against independently configured routing engines and observed competitor behaviour; record uncertainty and version/configuration, not simply majority vote.
6. Apply candidate fixes only after reproduction with before/after and holdout regressions. Ask owner before removing any functionality, layer, code, workflow, or data.
