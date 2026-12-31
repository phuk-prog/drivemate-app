package com.drivemate.app.data

import kotlin.math.roundToInt

/** From what speed on the driver is told of being too fast. */
enum class SpeedWarning(val label: String) {
    AtLimit("Just over the limit"), FivePercent("5% over"), TenPercent("10% over"), FiveMph("5 mph over"), Off("No warning");

    /** The fastest that brings no warning yet, where the limit is [limit]. One mile an hour is always left for the GPS. */
    fun allowed(limit: Int): Int = when (this) {
        AtLimit -> limit + 1
        FivePercent -> limit + maxOf(1, (limit * 0.05).roundToInt())
        TenPercent -> limit + maxOf(1, (limit * 0.10).roundToInt())
        FiveMph -> limit + 5
        Off -> 1000
    }
}

/** How the map lies on a drive. The order is the engine's (dm::map::FollowView). */
enum class MapView(val label: String) {
    Tilted("3D, the way you drive"), Flat("2D, the way you drive"), North("2D, north at the top");

    /** The one after it, for the compass. */
    val next: MapView get() = entries[(ordinal + 1) % entries.size]
}

/** How much time the driver wants for a turn: every call, sound and picture before it comes sooner or later together. */
enum class Reaction(val label: String, /** Of the usual time. */ val more: Double) { More("More", 1.35), Usual("As usual", 1.0), Less("Less", 0.8) }

/** When DriveMate changes the route. */
enum class Rerouting(val label: String) {
    Auto("By itself, faster ways too"), Ask("By itself, but ask before a faster way"), Manual("Only when I ask");
}

/** How much is on the driving screen. A choice sets the voice and the warnings that go with it; each can be changed afterwards. */
enum class ScreenStyle(val label: String, val about: String) {
    Simple("Simple", "The turn, your speed and the arrival. Short directions, and only the warnings that matter most."),
    Standard("Standard", "As simple to look at, with all directions and warnings."),
    Everything("Everything", "All the buttons, the compass and the line of the whole drive.");

    fun on(v: Settings.Values): Settings.Values = if (this == Simple) v.copy(screenStyle = this, brief = true, quiet = v.quiet + EXTRA)
        // Back from Simple: what it left out comes back. What the driver left out otherwise stays out.
        else if (v.screenStyle == Simple) v.copy(screenStyle = this, brief = false, quiet = v.quiet - EXTRA) else v.copy(screenStyle = this)

    private companion object {
        val EXTRA = setOf(Alert.Bump, Alert.Pedestrian, Alert.CattleGrid, Alert.Steep, Alert.Calming, Alert.HumpBridge, Alert.MapsDiffer)
    }
}

/** Warnings that can be left out one by one. Closed roads always come through; cameras and bends have switches of their own. */
enum class Alert(val label: String) {
    LowerLimit("A lower speed limit ahead"), Trouble("Queues, crashes and roadworks"), Bump("Speed bumps"),
    LevelCrossing("Level crossings"), RedLight("Red-light cameras"), School("Schools, at school times"), MobileCamera("Mobile cameras that drivers report"),
    Calming("Narrowed roads, chicanes and rumble strips"), Pedestrian("Pedestrian crossings"), Ford("Fords"), CattleGrid("Cattle grids"), Steep("Steep hills"),
    HumpBridge("Hump bridges"), Animals("Animals on the road"), Size("Height, width and weight limits your vehicle may not fit"), MapsDiffer("Where TomTom's map differs from ours")
}

/** When children are on their way to or from school: weekdays, in the morning and in the afternoon. Holidays are not known. */
fun schoolTime(at: java.time.LocalDateTime): Boolean =
    at.dayOfWeek < java.time.DayOfWeek.SATURDAY && (at.hour * 60 + at.minute).let { it in 8 * 60..9 * 60 + 15 || it in 14 * 60 + 45..16 * 60 + 15 }

/** What stands for the car on the map. The order is the engine's. */
enum class CarIcon(val label: String) { Arrow("Arrow"), Car("Car"), Van("Van"), Motorbike("Motorbike") }

/** What the map shows over the roads. */
data class MapLayers(val traffic: Boolean = true, val buildings: Boolean = true, val hills: Boolean = true, val cameras: Boolean = true,
    /** Pictures from above: online, with a TomTom key, on the phone and not on a drive. */ val satellite: Boolean = false,
    /** Where TomTom's map says something else than ours. */ val differs: Boolean = true,
    /** Traffic lights, crossings and bridges in 3D, and a height for every building. */ val immersive: Boolean = true,
    /** The names of streets, close up. */ val streets: Boolean = true,
    /** Fuel, parking, charging and services on the map before setting off. */ val places: Boolean = true,
    /** A sign on the route where the speed limit changes. */ val limits: Boolean = true)
