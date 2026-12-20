# Step 9: fixes from the first real drive (Coppull, M61, M65)

What the owner saw on the road, and what changed.

| Seen on the drive | Fix |
|---|---|
| Motorway exit shown as a sharp left turn, naming the motorway being left (M61), no junction number | Exit icon is a slip road peeling off a straight main road. The junction number comes from the map packs' junction labels (`dm::map::TileJunctions`, Shortbread `street_labels_points`), as the routing core's road details lack it. "At junction 9, take the exit towards …". The card shows a blue (motorway) or green (primary) sign with the junction number and the signed places; a slip road numbered like the motorway being left is not named; else the road it leads to. |
| Roundabout card arrow didn't match the map | Guidance works out where each arm meets the ring (`Step::ringArmsDeg`, `ringExitDeg`: the car's heading turns as far as its place on the ring, so no centre is needed). Card, Then line and Android Auto draw the real arms and exit (Auto: `TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE`). |
| Exit counter and "Then" shown far too early, without a distance | Exit counter only within 150 m of the roundabout or on it. "Then" only when the next step is near (about 20 s) and the one after follows within about 12 s; shown as "Then in 200 yds" with a small arrow. |
| A roundabout instruction seemed to be missed | If a roundabout's instruction was never spoken (late fix, prompts close together), "Take the 2nd exit" is said on entry while there is still an exit to come. |
| Map turn arrow stopped halfway round a roundabout; jagged corners; tiny on motorways | Arrow runs round to the exit; route lines have round joins (no square-end spikes); arrow is longer when zoomed out and a little wider. Zoom stays in until the roundabout is left; slip-road exits zoom in further (close-up). |
| Road numbers on top of the turn arrow; labels under the cards | The arrow's screen box and the cards' boxes are keep-clear areas for labels. |
| Map hard to read | Night Blue: lighter roads with near-black edges, green A roads, blue motorways, building outlines, stronger parks; Day: darker road edges. Names now also on short streets. |
| Auto theme followed the phone's dark mode | Auto is Day from sunrise to sunset where the car is (`dm::sunTimes`, offline, NOAA formula), checked every 30 s. Home shows "Day map until 15:54 (sunset)". |
| Home: map too close and tilted, chips wrapping ("EV charging"), settings icon looked like a sun, big controls | Home looks around: flatter (20°) and zoomed out, with + and − buttons. One slim scrolling row: Home, Work, Fuel, Parking, Charging, with their own icons. Sliders icon for Settings. Recents live in search. A bottom strip shows the road you're on. |
| Postcode recents had no town | Postcode results carry the nearest town or village (`SearchIndex::nearestPlace`); old recents are filled in once. |

## Not in this step

- **Lane arrows on two-way roads.** OSM tags them per way direction (`turn:lanes:forward/backward`); knowing which way the car drives a way needs routing core format 4 with the "stored against the way's order" flag. The only published core (release 5) is format 3. Building and publishing a format-4 core is a separate job in drivemate-improvements / Drivemate-map.
- **Separate junction close-up panel.** The main map zooms in further at fast-road exits instead of a second map window.
