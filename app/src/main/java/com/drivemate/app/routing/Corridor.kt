package com.drivemate.app.routing

import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.Search

/** Places beside the way still to drive: looked for a stretch at a time, so that a long drive gives the next ones and not the nearest in a circle. */
object Corridor {
    private const val EVERY_M = 7_000.0
    private const val RADIUS_M = 4_500.0
    private const val OFF_M = 3_000.0

    /** No more than this are worked out exactly: each takes two routes. */
    const val MOST = 14

    /**
     * [look] gives the places round a point. What comes back is in the order the car meets it, with how far on that is; the first two
     * kilometres are left out only for what is already behind.
     */
    fun along(route: DoubleArray, fromM: Double, reachM: Double = 130_000.0, most: Int = MOST, look: (Double, Double, Double) -> List<Search.Result>): List<Pair<Search.Result, Double>> {
        val n = route.size / 2
        if (n < 2) return emptyList()
        val at = DoubleArray(n)
        for (i in 1 until n) at[i] = at[i - 1] + Engine.distanceM(route[2 * i - 2], route[2 * i - 1], route[2 * i], route[2 * i + 1])
        val found = LinkedHashMap<String, Pair<Search.Result, Double>>()
        var next = fromM
        for (i in 0 until n) {
            if (at[i] < next) continue
            if (at[i] > fromM + reachM || found.size >= most) break
            next = at[i] + EVERY_M
            for (p in look(route[2 * i], route[2 * i + 1], RADIUS_M)) {
                val key = "%.4f %.4f".format(java.util.Locale.ROOT, p.lat, p.lon)
                if (key in found) continue
                val (off, along) = nearest(route, at, p.lat, p.lon, at[i] - 2 * EVERY_M, at[i] + 2 * EVERY_M)
                if (off <= OFF_M && along >= fromM) found[key] = p to along - fromM
            }
        }
        return found.values.sortedBy { it.second }.take(most)
    }

    /** How far off the route a place is, and how far along it, looking only between two distances. */
    private fun nearest(route: DoubleArray, at: DoubleArray, lat: Double, lon: Double, fromM: Double, toM: Double): Pair<Double, Double> {
        var off = Double.MAX_VALUE
        var along = -1.0
        for (i in at.indices) {
            if (at[i] < fromM) continue
            if (at[i] > toM) break
            val d = Engine.distanceM(route[2 * i], route[2 * i + 1], lat, lon)
            if (d < off) { off = d; along = at[i] }
        }
        return off to along
    }
}
