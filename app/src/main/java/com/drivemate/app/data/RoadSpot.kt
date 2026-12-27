package com.drivemate.app.data

import com.drivemate.app.engine.Engine
import kotlin.math.abs
import kotlin.math.roundToInt

/** Something on the road to look out for, from the map, [inM] metres ahead. [value]: metres, tonnes or per cent, where it has one. */
data class RoadSpot(val kind: Kind, val inM: Double, val value: Double, val lat: Double, val lon: Double) {
    /**
     * The order is the engine's (dm::Roadside::Spot::Kind). [rank]: which is shown when there are several, the lowest first; from [LATER] on
     * they come after everything else. [say]: said aloud, or null: only shown, as there are too many of them to say.
     */
    enum class Kind(val alert: Alert, val rank: Int, val fromM: Double, val words: String, val say: String?) {
        Crossing(Alert.LevelCrossing, 1, 402.0, "Level crossing", "Level crossing ahead"),
        RedLight(Alert.RedLight, 4, 402.0, "Red-light camera", "Red-light camera ahead"),
        School(Alert.School, 6, 402.0, "School", null),
        Hump(Alert.Bump, 20, 183.0, "Speed bump", null),
        Pedestrian(Alert.Pedestrian, 22, 100.0, "Pedestrian crossing", null),
        Narrowing(Alert.Calming, 5, 200.0, "Road narrows", "Road narrows ahead"),
        Rumble(Alert.Calming, 21, 183.0, "Rumble strips", null),
        Ford(Alert.Ford, 2, 402.0, "Ford", "Ford ahead"),
        CattleGrid(Alert.CattleGrid, 7, 300.0, "Cattle grid", null),
        Steep(Alert.Steep, 8, 402.0, "Steep hill", null),
        HumpBridge(Alert.HumpBridge, 3, 300.0, "Hump bridge", "Hump bridge ahead"),
        Animals(Alert.Animals, 9, 402.0, "Animals on the road", null),
        Height(Alert.Size, 0, 800.0, "Low bridge or height limit", "Careful. Height limit ahead"),
        Width(Alert.Size, 0, 800.0, "Width limit", "Careful. Width limit ahead"),
        Weight(Alert.Size, 0, 800.0, "Weight limit", "Careful. Weight limit ahead"),
    }

    /** "Steep hill down, 14%", "Width limit 2 m (6'6")". */
    val words: String get() = when (kind) {
        Kind.Steep -> "Steep hill ${if (value < 0) "down" else "up"}, ${abs(value).roundToInt()}%"
        Kind.Height -> "Height limit ${Vehicle.metresText(value)}"
        Kind.Width -> "Width limit ${Vehicle.metresText(value)}"
        Kind.Weight -> "Weight limit ${Vehicle.tonnesText(value)}"
        else -> kind.words
    }

    /** The driver has not left it out, and a school only when children are about. */
    fun wantedBy(quiet: Set<Alert>, school: Boolean): Boolean = kind.alert !in quiet && (kind != Kind.School || school)

    companion object {
        const val LATER = 20
        private const val EACH = 5

        /** From the engine's numbers, [EACH] for one, from [at] on. */
        fun read(v: DoubleArray, at: Int): List<RoadSpot> = (at..v.size - EACH step EACH).mapNotNull { i ->
            Kind.entries.getOrNull(v[i].toInt())?.let { RoadSpot(it, v[i + 1], v[i + 2], v[i + 3], v[i + 4]) }
        }

        /** The one to show now, of those that come before the rest of the warnings ([later] false) or after them. */
        fun toShow(all: List<RoadSpot>, quiet: Set<Alert>, school: Boolean, later: Boolean): RoadSpot? =
            all.filter { (it.kind.rank >= LATER) == later && it.inM in 0.0..it.kind.fromM && it.wantedBy(quiet, school) }.minWithOrNull(compareBy({ it.kind.rank }, { it.inM }))
    }
}

/** Says each spot once, in good time. */
class SpotVoice {
    private val said = ArrayDeque<RoadSpot>()

    /** What to say now, or null. Call it only when nothing else is being said. */
    fun next(all: List<RoadSpot>, speedMps: Double, quiet: Set<Alert>): String? {
        val s = all.filter { it.kind.say != null && it.kind.alert !in quiet }.sortedBy { it.inM }.firstOrNull { s ->
            // A limit that may mean turning off comes sooner.
            val reach = if (s.kind.alert == Alert.Size) (speedMps * 30).coerceIn(250.0, 800.0) else (speedMps * 15).coerceIn(150.0, 400.0)
            s.inM in 40.0..reach && said.none { it.kind == s.kind && Engine.distanceM(it.lat, it.lon, s.lat, s.lon) < 150 }
        } ?: return null
        said += s
        if (said.size > 30) said.removeFirst()
        return s.kind.say
    }
}
