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
        /** It uses a road that is closed now: there was no other way, or this is not the one to take. */
        val closed: Boolean = false,
        /** What it costs in zones and at tolls, and the limits on it that this vehicle is over. */
        val charges: List<com.drivemate.app.data.RouteCharge> = emptyList(),
        val limits: List<com.drivemate.app.data.RouteLimit> = emptyList(),
    ) {
        /** The journey time: with the live delay when there is one, else with the usual delay for the time of day. */
        fun secondsWith(liveDelayS: Double?): Double = if (liveDelayS == null) seconds else quietSeconds + liveDelayS
    }

    private val at = java.time.LocalDateTime.now()
    private fun rules(i: Int) = nativeRules(handle, i, RoadRules.minute(at), RoadRules.day(at))

    val options: List<Option> = (0 until nativeCount(handle)).map { i ->
        val v = nativeInfo(handle, i)
        Option(i, v[0], v[1], v[2], v[3] != 0.0, v[4] != 0.0, nativeVia(handle, i).toList(), nativePoints(handle, i), nativeFirstAction(handle, i), v[5], v[6] != 0.0,
            RoadRules.charges(rules(i)), RoadRules.limits(rules(i)))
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
            /** A stop on the way: then one route, through it. */
            stopLat: Double = Double.NaN, stopLon: Double = Double.NaN,
        ): Planner = Planner(
            nativePlan(core.nativeHandle, ways.nativeHandle, fromLat, fromLon, toLat, toLon, headingDeg, avoid,
                conditions.busyness, conditions.pace, stopLat, stopLon, RoadRules.minute(java.time.LocalDateTime.now())), toLat, toLon,
        )

        /** [order]: the stops' places in the quickest order; driving time in the order given and in that one. */
        class Order(val order: List<Int>, val wasS: Double, val nowS: Double)

        /** The quickest order for [stops] (lat, lon, ...) between here and the end. Thousands of short routes for a long list: off the main thread. */
        fun bestOrder(core: RoutingCore, fromLat: Double, fromLon: Double, stops: DoubleArray, toLat: Double, toLon: Double, avoid: Int): Order {
            val v = nativeBestOrder(core.nativeHandle, fromLat, fromLon, stops, toLat, toLon, avoid)
            return Order(v.dropLast(2).map { it.toInt() }, v[v.size - 2], v[v.size - 1])
        }

        @JvmStatic private external fun nativeBestOrder(core: Long, fromLat: Double, fromLon: Double, stops: DoubleArray, toLat: Double, toLon: Double, avoid: Int): DoubleArray
        @JvmStatic private external fun nativePlan(
            core: Long, ways: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, heading: Double, avoid: Int,
            busyness: Double, pace: Double, stopLat: Double, stopLon: Double, minute: Int,
        ): Long
        @JvmStatic private external fun nativeRules(h: Long, i: Int, minute: Int, day: Int): Array<String>
        @JvmStatic private external fun nativeFree(h: Long)
        @JvmStatic private external fun nativeCount(h: Long): Int
        @JvmStatic private external fun nativeInfo(h: Long, i: Int): DoubleArray
        @JvmStatic private external fun nativeFirstAction(h: Long, i: Int): String
        @JvmStatic private external fun nativeVia(h: Long, i: Int): Array<String>
        @JvmStatic private external fun nativePoints(h: Long, i: Int): DoubleArray
    }
}
