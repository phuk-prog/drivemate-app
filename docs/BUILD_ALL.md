# Build 1015: the rest of the list (29 December 2026)

Peter: "Let's build all". Compiled only, as he asked: no tests were run, and none of this has been driven.

## Guidance
- **"Take the second left"** (`engine/src/turn_count.cpp`). Counted from where the car is when it is said, up to the third, within 410 m.
  Every road that is there counts, also those a car may not enter. Where not everybody would count the same (a no-entry road, a service
  road, two openings that look like one, a corner) it stays "Turn left". Lights or a landmark at the turn come before a count.
- **"Go past this exit, then take the next one"** on fast roads (`Navigator::goPast`), and "not the one before it" in earlier calls.
- **Wrong way** (`engine/src/wrong_way.cpp`): right on a road that is one-way against the car (7 m), no road near that goes its way
  (20 m), over 11 mph, for 4 seconds and 50 m. On a route, off it and with no destination. Said again every 12 s while it lasts.
- **Lanes for two turns** (`guidance_finish.cpp`): lanes are chosen from the last turn back, so each fits the lanes that the next one
  needs for the turn after it.

## One order for warnings
`data/Danger.kt` is the only list. The phone, the voice and the car screen go by it: wrong way, closed road, size limit, crash or queue
close by, bend, level crossing or ford, camera, lower limit, average speed, other spots, trouble further on, bumps, small things. The
engine asks for its own spoken warnings in the same order (`Navigator::update`). New on the car's screen: sharp bends and wrong way.

## Driving screen
- **Three stages** (`ui/DriveStage.kt`): far (small card, more map), near, at the turn (large arrow and distance; side line, road buttons
  and small messages go). Setting: Display, "Bigger and simpler at a turn", on by default. A car that waits gets its buttons back.
- **Still picture of a hard junction** (`ui/JunctionPicture.kt`): lanes leaving, a road that parts in three or more, or a roundabout with
  five arms or more. Upright on a tall phone, from 500 m, and the same all the way in.
- **Street names follow bends** (`ScreenLabel::curve`, `map/CurvedName.kt`); on a very tight bend the curve is held back.

## Faster start
The roadside spots (nine tenths of 12 MB of text) are read once, and kept as a file that is used where it lies on the phone
(`Roadside::useSpots`, `spots.bin`). It is made again when the app or the road data changes.

## Files split
- `DriveScreen.kt` (1,505 lines) into eight; `map_view.cpp` (2,170) into shaders, squares, scene, route and frame;
  `guidance.cpp` (1,632) into four; `jni_bridge.cpp` (1,497) into five.
- `MainActivity.kt`: the settings cards and the words moved out (1,032 to 921). The rest is one long piece that keeps the app's state;
  taking that apart without tests or a phone is not worth the risk.
