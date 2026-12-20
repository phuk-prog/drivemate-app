package com.drivemate.app.engine

import java.io.IOException

/** Up to three routes for the route preview, kept until one is picked to drive. */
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
    )

    val options: List<Option> = (0 until nativeCount(handle)).map { i ->
        val v = nativeInfo(handle, i)
        Option(i, v[0], v[1], v[2], v[3] != 0.0, v[4] != 0.0, nativeVia(handle, i).toList(), nativePoints(handle, i), nativeFirstAction(handle, i))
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
            headingDeg: Double, avoid: Int,
        ): Planner = Planner(
            nativePlan(core.nativeHandle, ways.nativeHandle, fromLat, fromLon, toLat, toLon, headingDeg, avoid), toLat, toLon,
        )

        @JvmStatic private external fun nativePlan(
            core: Long, ways: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, heading: Double, avoid: Int,
        ): Long
        @JvmStatic private external fun nativeFree(h: Long)
        @JvmStatic private external fun nativeCount(h: Long): Int
        @JvmStatic private external fun nativeInfo(h: Long, i: Int): DoubleArray
        @JvmStatic private external fun nativeFirstAction(h: Long, i: Int): String
        @JvmStatic private external fun nativeVia(h: Long, i: Int): Array<String>
        @JvmStatic private external fun nativePoints(h: Long, i: Int): DoubleArray
    }
}
