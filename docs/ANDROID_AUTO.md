# Android Auto (step 8)

DriveMate runs on the car's screen as a navigation app (Car App Library,
`androidx.car.app`, navigation category).

## What it shows
- **The map:** DriveMate's own renderer drawing into the car's screen (its own GL
  thread, ~30 frames/s), heading-up 3D, Day/Night following the car, route line,
  traffic colours, turn arrow, road names and road-number chips, and the speed
  (red when over the limit) with the limit sign, in the free corner.
- **While driving:** turn icon (UK: roundabouts clockwise with the exit number,
  U-turns to the right), distance in yards then miles, the road, the next step,
  arrival time and distance left (with traffic delay when online). The same goes
  to the car's instrument cluster where it has one. "End" stops the drive.
- **Not driving:** Search (offline; the car allows typing only when parked) and
  Places (Home, Work, recent). Picking one shows up to 3 routes (time, arrival,
  via roads, why, traffic); Go drives the chosen one.
- A Mute button, and a card for cameras, crashes, closed roads and limits the vehicle may not fit.
- "Take me to…" from the assistant or another app shows the routes; Go starts the drive. Test drive: `adb shell dumpsys activity service com.drivemate.app/.car.DriveMateCarService AUTO_DRIVE`.
- Voice comes through the car speakers (the phone's voice, navigation audio).

The drive lives in the app, not a screen: a foreground service ("Driving to …"
notification) keeps GPS, directions and voice going with the phone locked or
with only the car screen in use. Phone and car each draw their own map from the
same route and car position (`MapFeed`).

## Trying it with a test build (not from the Play Store)
Android Auto hides apps not installed from the Play Store unless you allow them:
1. On the phone, open **Android Auto** settings, scroll down, tap **Version**
   ten times to turn on developer settings.
2. Menu (⋮) → **Developer settings** → turn on **Unknown sources**.
3. Connect to the car. DriveMate is in the app launcher.

## Lane pictures and map gestures

Current-step lane pictures include corresponding lane direction data for the cluster. They share the phone approach thresholds, suppress stale guidance and never show the following step's lanes. Pan and pinch use host scroll and scale events. The view returns to follow after eight seconds. The separate junction inset is on the phone.

The Android emulator tests construct a car step with shared lanes and check the recommendations and image. Check host rendering, gestures and audio on a real car or Desktop Head Unit before relying on them.
