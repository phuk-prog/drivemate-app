# Next steps for every section (29 December 2026)

Written and compiled for a phone. **Nothing here has been tested or tried on a phone or in a car** (the owner's wish).

| Section | What is new | Where |
|---|---|---|
| Home | One tap to where the driver usually goes at this time of the week. Needs "Remember where I drove" (Trips), and three such drives in eight weeks | `UsualDrive.kt` |
| Route preview | About what the fuel costs, for each way, with the charges that have one price. Needs "Miles to the gallon" in Your vehicle; the price is the middle one within some ten miles | `JourneyCost.kt` |
| Maps | The preview names the detailed maps that the way needs and the phone lacks, and fetches them on Wi-Fi | `MapPacks.missing` |
| Voice | "Cheapest petrol", "I'm hungry", "How far to the next services?", "What is the speed limit?", "Take me to ...", "Stop at ...". What changes the trip is asked first. Understood on the phone | `Commands.kt`, `VoiceControl.kt` |
| Driving | "Low sun ahead", when the route runs into it for about a mile or more. From the time and the road; clouds, hills and houses are not known | `SunGlare.kt` |
| Turns | "After the traffic lights, turn left". Only what nobody can mistake (the owner's rule, 29 December 2026): traffic lights first, then a level crossing, a petrol station or a church, by what it is and **never by name or brand**. Only one that is just before the turn, the only one of its kind there, with no side road after it, and only while it is still ahead of the car. A place of worship is called a church only when its own name says so | `landmarks.cpp`, `Landmarks.kt` |
| Trips | A driving record for the last thirty days: miles, time over the limit, hard braking. Off until turned on, no places, on the phone only | `DrivingRecord.kt` |
| Dashcam | A hard knock keeps the last minutes of video by itself. It calls nobody | `Knock.kt` |
| Android Auto | A Fuel button (chargers for an electric car) with prices, along the way or round about; the fuel cost of each route | `CarFuelScreen.kt` |

The limits are guesses that a real drive has to settle: 2.5 g for a knock, 3.5 m/s2 for hard braking, 22 degrees either side for the sun.
