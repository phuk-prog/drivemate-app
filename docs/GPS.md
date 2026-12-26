# GPS (step 2)

## What it does
- **Reads the phone's GPS chip directly** (Android `LocationManager` GPS provider, 1 Hz), not Google's fused location. `app/.../location/GpsSource.kt`
- **Filters each fix** with DriveMate's own Kalman filter (position and velocity, in metres). It uses the phone's Doppler speed and bearing, rejects jumps it can't believe (more than 5 sigma), and resets if the receiver keeps insisting. `engine/src/gps_filter.cpp`
- **Trusts a fix less where signals bounce off walls.** Only on phones that hear two bands (L1 and L5) and give raw signals. The chip's own word on reflections, and the two bands' travel times no longer agreeing, make a fix weigh up to 2 times its accuracy; many clear signals on both bands, down to 0.85. It never moves a position, and never makes a jump easier to believe. Weak signals or missing L5 are no proof by themselves. `engine/src/gnss_quality.cpp`, `app/.../location/SignalSource.kt`
  - Only while driving; off when the phone is hot, on battery saver or under 20% (not charging), and when 2 minutes of signals said nothing (asked again after 10). Full tracking only for a minute after signs of reflections, on a cool phone that is charging or at 50% or more.
  - With one band, no raw signals, or a refusal, everything is as without it. Settings, Advanced, GPS says which.
  - **Not tested** on a real phone: accuracy, battery, heat. The limits are reasoned, not measured.
- **Keeps going with no signal.** Between fixes the filter predicts, and says it is coasting and how unsure it is.
- **Places the car on the route.** `engine/src/route_matcher.cpp` snaps the estimate to the planned route, weighing distance, direction and expected progress. In tunnels it follows the route's curves at the average speed of the last ~8 s, or that of the last 2 s where that is nearer to what is usual on the road ahead (a car that joined just before the tunnel is still speeding up). `gps_check --tunnels` drives the UK's real tunnels of 300 m or more: 75 m out at worst (95%) after 30 s at a steady speed, was 277. A car that slows or stops in there cannot be seen: 200 to 300 m out is usual then.
- **Trouble on the way** (false fixes, tall buildings, queues in tunnels, turning back): see JOURNEY_TESTS.md.
- **Off route, without false alarms.** There are three ways to be judged off route:
  - Turned off: more than 20 m away (more if accuracy is poor) and heading more than 35° off the route, for 2 fixes.
  - Drifted off: more than 35 m away, for 3 fixes.
  - Steadily alongside: more than 15 m away (3× accuracy if worse), for 5 fixes. This catches slip roads that run next to the route.

## Scores
`engine/tools/trace_eval.cpp` replays the scorecard's 15 drives (simulated phone GPS on other routers' paths) (from `drivemate-improvements`, map `uk-map-20261202T105716Z-7d3fb1d7c0d7`) against the true path. It runs in CI and fails if a target is missed. Each drive also runs a second time as a "rough" phone: heading off by 6–20°, speed noise, 1% of fixes jumping 60–150 m, and 3% of fixes missing.

Departure is the last moment the true path was within 5 m of the route before it went more than 20 m away. The old rule is the previous app's off-route test (80 m).

| Drive | Raw GPS (median) | On route (median) | Tunnel (worst) | Wrong turn found | Old rule |
|---|---|---|---|---|---|
| City, Bristol | 7.5 m | 3.1 m | | 2 s, 5 s | 13 s, 8 s |
| Motorway, M4 | 3.6 m | 1.8 m | | 13 s (slip road alongside), 3 s | missed, 6 s |
| Rural, Wells–Cheddar | 3.6 m | 1.9 m | | 4 s, 3 s | 16 s, 12 s |
| Roundabouts, Milton Keynes | 4.6 m | 2.5 m | | 3 s, 2 s | 7 s, 28 s |
| Tunnel, A3 Hindhead | 3.4 m | 1.7 m | 15.8 m (73 s, curved) | 6 s, 4 s | 14 s, 12 s |

There were no false off-route alarms in any of the 30 replays, clean or rough.

## Targets (checked in CI)
- No false off-route alarms, in normal or rough replays.
- Position on the route is better than raw GPS (median) on every drive.
- Wrong turns are found within 15 s (20 s rough), and never later than the old rule.
- Through the tunnel, the position stays within 40 m of the truth.

## Limits, and what comes next
- The recorded drives are simulated phone GPS (slowly wandering error, as real receivers show). A real drive on the Pixel 8 is the next test; the test build shows live filtered speed, accuracy and satellites.
- With the road network (step 3), the matcher can see that the car is on the slip road itself and flag it sooner than 13 s.
