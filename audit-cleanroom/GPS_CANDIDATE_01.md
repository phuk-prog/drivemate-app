# DM-GPS-001 — experimental short-gap compound fault guard

Candidate only; not ready for release. Baseline parent `0f927989b339712f78d9f48e6f1e137529e201f0` (unchanged production code from `454bb46f7b2bd9cf07c7cc8b687fb9507f53c9b6`). The baseline GPS test and recorded output are preserved unchanged.

## Change
When a settled track receives a rejected position within two seconds of a believed fix, ignore a Doppler sample only when its velocity vector change exceeds a provisional 15 m/s per second envelope (with one-second floor). Scalar magnitudes used if heading is absent. The guard leaves ordinary Doppler on rejected positions available, including useful acceleration or braking; it does not change position acceptance, acquisition, or long-gap recovery. The implementation adds code; it removes no feature or file.

## Fresh before/after evidence
Both compiled with identical g++ 14.2.0 C++20 flags and pinned sources except the additive change to gps_filter.cpp. Same independent synthetic reference as the recorded baseline and an additional eight freshly authored protective cases.

| Suite | Baseline | Candidate |
|---|---:|---:|
| Frozen first GPS probe (23) | 21 PASS / 2 FAIL | 23 PASS / 0 FAIL |
| Protective cases (8) | 5 PASS / 3 FAIL | 8 PASS / 0 FAIL |
| Total (31 assertions, not 31 unique road journeys) | 26 PASS / 5 FAIL | 31 PASS / 0 FAIL |

Single compound fault: baseline 77.6296 m/s estimated speed and 133.6404 m next-position error; candidate 10.0000 m/s and approximately 0.000054 m error relative to the ideal mathematical motion. These tiny residuals are synthetic-model agreement, not real GPS accuracy.
Two consecutive compound faults, good sample after compound fault also improved. Good Doppler on positional rejection, normal acceleration, braking, plausible course change, and recovery after an outage passed on both versions.

## Reproduce
From the candidate branch root:
```sh
for probe in gps_probe gps_candidate_holdout; do
  g++ -std=c++20 -O2 -Wall -Wextra -I engine/include "audit-cleanroom/$probe.cpp" engine/src/{gps_filter,geo,gnss_quality,motion_sensors}.cpp -o "/tmp/$probe" || exit 1
  "/tmp/$probe" || exit 1
done
```
To reproduce the baseline with the new protective cases, use the exact same source for the probe, but compile/link the four pinned original native production source files and headers from the baseline revision. Nonzero exit is an expected detection in baseline, not disabled or hidden.

## Uncertainty / release gates
This is not a statutory acceleration bound or a field-calibrated threshold. The guard covers only short gaps and already-rejected position fixes, not all GPS faults. No proof of behaviour for accepted-position velocity corruption, high dynamics, true relocation, longer intervals, GNSS chipset specifics, Android permissions, navigation map matching, phone or car display. The previous filter's reset branch and broader trust-state logic are deliberately untouched. Run blinded independent trajectories, receiver corruption, real sample rates, long false sequences and genuine recovery; run user-facing Android navigation and map tests and examine unintended suppression of valid Doppler. Retain failed cases. Do not merge/deploy before broader gates are satisfied.
