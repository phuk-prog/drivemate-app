# Fixes after the review of 29 December 2026

Written and compiled for a phone. **Nothing here has been tested or tried on a phone or in a car** (the owner's wish). The 3D map was left as it is.

| What was wrong | What is there now |
|---|---|
| One GPS place could count twice towards "the car has left the route" | The same place is taken once (`DriveController.onEstimate`, `FreeDriveController`) |
| A crash in the engine, a freeze or too little memory left no trace | Android's own record of them goes into the crash log at the next start (`ExitLog.kt`) |
| Search stopped after an app update until 74 MB had come, and was never renewed | The search file there is keeps working until the new one is whole. The Search data job runs on the 3rd of each month; phones look with the map updates and fetch it on Wi-Fi |
| A drive that Android closed ended without a word | A notification with a sound: "DriveMate stopped. Tap to carry on" |
| Warnings were told apart by their first words | The engine says which kind each is (`Navigator::Alert`) |
| Finding a new route held up the screen | A drive has its own thread (`DriveController.off`). A wrong turn plans only the way to the next stop; the ways after it are kept (`Navigator::legBetween`) |
| Google's list for the car: test drive, requests from other apps, turn notifications | `TestDrive.kt`, `NavAsk.kt` (a tap on an address in another app too), `DriveNotice.kt` (also Android 16's Live Update) |
| In the car: no mute, warnings by voice only | A Mute button, and a card for cameras, crashes, closed roads and size limits (cars from API level 5) |
| Texts sent by the app itself, which the Play Store restricts | The release build cannot; the phone test build still can |
| Too much on the driving screen | Simple, Standard (as installed) or Everything, in Settings, Display. One large button for the rest, one message or warning at a time |
| `DriveMateApp.kt` did nearly everything | Live news, the driver's care and parked cars are files of their own. `MainActivity.kt` is still large |
| A mark for cameras that could not be met | Cameras close together count as one, as they are said |

"Check the engine" in Actions runs the engine's checks, only when somebody presses it.

**Not done:** the server for traffic and roadworks, and shared reports: they need a Cloudflare account and registration with the data's owners first.
