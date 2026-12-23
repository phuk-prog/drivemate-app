package com.drivemate.app.engine

import java.io.IOException

/** What a journey time allows for: the usual delay for the time of day, and this driver's own pace. */
data class TripConditions(val busyness: Double = 1.0, val pace: Double = 1.0) {
    companion object {
        /** Clear roads: for adding a live traffic delay to. */
        const val QUIET = 0.44

        /** Now, on this phone's clock, to the nearest ten minutes. */
        fun now(pace: Double, at: java.time.LocalDateTime = java.time.LocalDateTime.now()) =
            TripConditions(Engine.typicalBusyness(at.dayOfWeek.value - 1, (at.hour * 6 + at.minute / 10) / 6.0), pace)
    }
}

/** Up to three routes for the route preview, quickest first, kept until one is picked to drive. */
class Planner private constructor(internal var handle: Long, val toLat: Double, val toLon: Double) : AutoCloseable {
    data class Option(
        val index: Int,
        val metres: Double,
        val seconds: Double,
        val motorwayM: Double,
        val toll: Boolean,
        val ferry: Boolean,
        /** The main roads, in driving order: "M5", "A38". */
        val via: List<String>,
        /** lat, lon, lat, lon, ... for the map. */
        val points: DoubleArray,
        val firstAction: String = "",
        /** On clear roads: what a live traffic delay is added to. */
        val quietSeconds: Double = seconds,
        /** Speed cameras and average-speed zones on the route. */
        val cameras: Int = 0,
        /** Traffic lights on the route. */
        val signals: Int = 0,
        /** Speed humps, cushions and tables on the route. */
        val humps: Int = 0,
    ) {
        /** The journey time: with the live delay when there is one, else with the usual delay for the time of day. */
        fun secondsWith(liveDelayS: Double?): Double = if (liveDelayS == null) seconds else quietSeconds + liveDelayS
    }

    val options: List<Option> = (0 until nativeCount(handle)).map { i ->
        val v = nativeInfo(handle, i)
        Option(i, v[0], v[1], v[2], v[3] != 0.0, v[4] != 0.0, nativeVia(handle, i).toList(), nativePoints(handle, i), nativeFirstAction(handle, i), v[5], v[6].toInt(), v[7].toInt(), v[8].toInt())
    }

    override fun close() {
        if (handle != 0L) {
            nativeFree(handle)
            handle = 0L
        }
    }

    companion object {
        /** Avoid flags: 1 motorways, 2 tolls, 4 ferries. Throws IOException when there is no route. */
        @Throws(IOException::class)
        fun plan(
            core: RoutingCore, ways: WayDetails, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double,
            headingDeg: Double, avoid: Int, conditions: TripConditions = TripConditions(),
        ): Planner = Planner(
            nativePlan(core.nativeHandle, ways.nativeHandle, fromLat, fromLon, toLat, toLon, headingDeg, avoid,
                conditions.busyness, conditions.pace), toLat, toLon,
        )

        @JvmStatic private external fun nativePlan(
            core: Long, ways: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, heading: Double, avoid: Int,
            busyness: Double, pace: Double,
        ): Long
        @JvmStatic private external fun nativeFree(h: Long)
        @JvmStatic private external fun nativeCount(h: Long): Int
        @JvmStatic private external fun nativeInfo(h: Long, i: Int): DoubleArray
        @JvmStatic private external fun nativeFirstAction(h: Long, i: Int): String
        @JvmStatic private external fun nativeVia(h: Long, i: Int): Array<String>
        @JvmStatic private external fun nativePoints(h: Long, i: Int): DoubleArray
    }
}
