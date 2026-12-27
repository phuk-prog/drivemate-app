package com.drivemate.app.engine

import java.io.IOException

/** What a journey time allows for: the usual delay for the time of day, and this driver's own pace. */
data class TripConditions(
    val busyness: Double = 1.0, val pace: Double = 1.0,
    /** The minute of the week it is, Monday 00:00 being 0: the roads get busier and quieter on the way. Below 0: as busy all the way as [busyness] says. */
    val minute: Double = -1.0,
) {
    companion object {
        /** Clear roads: for adding a live traffic delay to. */
        const val QUIET = 0.44

        /** Now, on this phone's clock, to the nearest ten minutes. */
        fun now(pace: Double, at: java.time.LocalDateTime = java.time.LocalDateTime.now()) =
            (if (bankHoliday(at.toLocalDate())) SUNDAY else at.dayOfWeek.value - 1).let { day ->
                TripConditions(Engine.typicalBusyness(day, (at.hour * 6 + at.minute / 10) / 6.0), pace, day * 1440.0 + at.hour * 60 + at.minute / 10 * 10)
            }

        /** On clear roads the whole way, for a live delay to be added. */
        fun quiet(pace: Double) = TripConditions(QUIET, pace)

        private const val SUNDAY = 6

        /** A bank holiday in England and Wales: the roads are as on a Sunday. Scotland and Northern Ireland share most of them. */
        fun bankHoliday(d: java.time.LocalDate): Boolean {
            val y = d.year
            fun day(m: Int, n: Int) = java.time.LocalDate.of(y, m, n)
            fun monday(from: java.time.LocalDate) = from.plusDays(((8 - from.dayOfWeek.value) % 7).toLong())
            // Easter Sunday (Butcher).
            val a = y % 19; val b = y / 100; val c = y % 100
            val h = (19 * a + b - b / 4 - (b - (b + 8) / 25 + 1) / 3 + 15) % 30
            val l = (32 + 2 * (b % 4) + 2 * (c / 4) - h - c % 4) % 7
            val m = (a + 11 * h + 22 * l) / 451
            val easter = day((h + l - 7 * m + 114) / 31, (h + l - 7 * m + 114) % 31 + 1)
            // At a weekend the day off is the next working day; after Christmas on a Saturday or a Sunday both move on.
            fun off(x: java.time.LocalDate) = when (x.dayOfWeek.value) { 6 -> x.plusDays(2); 7 -> x.plusDays(1); else -> x }
            val christmas = off(day(12, 25))
            val boxing = day(12, 26).let { if (it.dayOfWeek.value >= 6) it.plusDays(2) else if (it.dayOfWeek.value == 1) it.plusDays(1) else it }
            return d == day(12, 25) || d == day(12, 26) || d == day(1, 1) || d in setOf(
                off(day(1, 1)), easter.minusDays(2), easter.plusDays(1), monday(day(5, 1)), monday(day(5, 25)), monday(day(8, 25)), christmas, boxing,
            )
        }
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
        /** What it was chosen for, when that was not the time. */
        val goal: com.drivemate.app.data.RouteGoal = com.drivemate.app.data.RouteGoal.Quickest,
        /** Speed cameras and average-speed sections, humps and traffic lights on the way. */
        val cameras: Int = 0,
        val humps: Int = 0,
        val lights: Int = 0,
        /** Right turns on to or off a main road without traffic lights, and turning round. */
        val hard: Int = 0,
    ) {
        /** The journey time: with the live delay when there is one, else with the usual delay for the time of day. */
        fun secondsWith(liveDelayS: Double?): Double = if (liveDelayS == null) seconds else quietSeconds + liveDelayS
    }

    private val at = java.time.LocalDateTime.now()
    private fun rules(i: Int) = nativeRules(handle, i, RoadRules.minute(at), RoadRules.day(at))

    val options: List<Option> = (0 until nativeCount(handle)).map { i ->
        val v = nativeInfo(handle, i)
        Option(i, v[0], v[1], v[2], v[3] != 0.0, v[4] != 0.0, nativeVia(handle, i).toList(), nativePoints(handle, i), nativeFirstAction(handle, i), v[5], v[6] != 0.0,
            RoadRules.charges(rules(i)), RoadRules.limits(rules(i)), com.drivemate.app.data.RouteGoal.entries[v[7].toInt()], v[8].toInt(), v[9].toInt(), v[10].toInt(), v[11].toInt())
    }

    /** Every step of one of the routes, for reading before setting off; empty once this is closed. */
    @Synchronized
    fun steps(index: Int, core: RoutingCore, ways: WayDetails, avoid: Int): List<Navigation.Step> =
        if (handle == 0L) emptyList() else Navigation(core, ways).use { it.startWith(this, index, avoid); it.steps }

    @Synchronized
    override fun close() {
        if (handle != 0L) {
            nativeFree(handle)
            handle = 0L
        }
    }

    companion object {
        /** Avoid flags: 1 motorways, 2 tolls, 4 ferries; and what it is to be chosen for ([com.drivemate.app.data.RouteGoal.bit]). Throws IOException when there is no route. */
        @Throws(IOException::class)
        fun plan(
            core: RoutingCore, ways: WayDetails, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double,
            headingDeg: Double, avoid: Int, conditions: TripConditions = TripConditions(),
            /** Stops on the way, in this order (lat, lon, ...): then one route, through them all. */
            stops: DoubleArray = DoubleArray(0),
        ): Planner = Planner(
            nativePlan(core.nativeHandle, ways.nativeHandle, fromLat, fromLon, toLat, toLon, headingDeg, avoid,
                conditions.busyness, conditions.pace, stops, RoadRules.minute(java.time.LocalDateTime.now()), conditions.minute), toLat, toLon,
        )

        /** The heights of the ground, for what a climb costs. Kept until there is a newer one. */
        fun terrain(file: java.io.File) {
            Engine.version // loads the native library
            if (file.exists()) nativeTerrain(file.path)
        }

        @JvmStatic private external fun nativeTerrain(path: String): Boolean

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
            busyness: Double, pace: Double, stops: DoubleArray, minute: Int, weekMinute: Double,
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
