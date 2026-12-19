package com.drivemate.app.engine

import java.io.IOException

/** The engine's offline route planner over the UK routing core file. */
class RoutingCore private constructor(private var handle: Long) : AutoCloseable {
    internal val nativeHandle: Long get() = handle

    data class Options(
        val avoidMotorways: Boolean = false,
        val avoidTolls: Boolean = false,
        val avoidFerries: Boolean = false,
        val avoidUnpaved: Boolean = false,
        /** The way the car points, or NaN: the route then sets off that way if it can. */
        val headingDeg: Double = Double.NaN,
        val wanted: Int = 1,
    )

    data class Route(
        val metres: Double,
        val seconds: Double,
        val settled: Int,
        val startShortM: Double,
        val endShortM: Double,
        val lats: DoubleArray,
        val lons: DoubleArray,
    )

    /** The best route first, then alternatives. Throws IOException when there is no route. */
    @Throws(IOException::class)
    fun routes(fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, options: Options = Options()): List<Route> {
        check(handle != 0L) { "Routing core is closed" }
        val avoid = (if (options.avoidMotorways) 1 else 0) or (if (options.avoidTolls) 2 else 0) or
            (if (options.avoidFerries) 4 else 0) or (if (options.avoidUnpaved) 8 else 0)
        val raw = nativeRoutes(handle, fromLat, fromLon, toLat, toLon, avoid, options.headingDeg, options.wanted)
        return raw.map { v ->
            val n = v[5].toInt()
            Route(
                metres = v[0], seconds = v[1], settled = v[2].toInt(), startShortM = v[3], endShortM = v[4],
                lats = DoubleArray(n) { v[6 + 2 * it] }, lons = DoubleArray(n) { v[7 + 2 * it] },
            )
        }
    }

    override fun close() {
        if (handle != 0L) {
            nativeClose(handle)
            handle = 0L
        }
    }

    companion object {
        /** Maps the core file. Throws IOException if it is missing or damaged. */
        @Throws(IOException::class)
        fun open(path: String): RoutingCore = RoutingCore(Engine.openRoutingCore(path))
    }

    private external fun nativeClose(handle: Long)
    private external fun nativeRoutes(
        handle: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double, avoid: Int, heading: Double, wanted: Int,
    ): Array<DoubleArray>
}
