package com.drivemate.app.engine

/** Footpaths beside the routing map, for the way on foot between the car and the door. Works offline; not there on every phone. */
class WalkPaths private constructor(private var handle: Long) : AutoCloseable {
    data class Step(val atM: Double, val turnDeg: Double, val text: String)

    data class Way(
        /** lat, lon, lat, lon, ... for the map. */
        val points: DoubleArray, val steps: List<Step>, val metres: Double, val seconds: Double,
        /** How far beyond the end of the mapped way the place is, in a straight line. */
        val endShortM: Double,
    )

    /** The way on foot, or null when there is none or it is over three miles. Off the main thread. */
    @Synchronized
    fun way(core: RoutingCore, ways: WayDetails, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double): Way? {
        if (handle == 0L) return null
        val r = nativeRoute(handle, core.nativeHandle, ways.nativeHandle, fromLat, fromLon, toLat, toLon) ?: return null
        val v = r[0] as DoubleArray
        val steps = (r[1] as Array<*>).map { line -> (line as String).split('\t', limit = 3).let { Step(it[0].toDouble(), it[1].toDouble(), it[2]) } }
        return Way(v.copyOfRange(3, v.size), steps, v[0], v[1], v[2])
    }

    @Synchronized
    override fun close() {
        if (handle != 0L) nativeClose(handle)
        handle = 0L
    }

    companion object {
        const val FILE = "uk-walk.dmwalk"

        /** Null when the file is missing or damaged. */
        fun open(path: String): WalkPaths? = nativeOpen(path).takeIf { it != 0L }?.let(::WalkPaths)

        @JvmStatic private external fun nativeOpen(path: String): Long
        @JvmStatic private external fun nativeClose(h: Long)
        @JvmStatic private external fun nativeRoute(h: Long, core: Long, ways: Long, fromLat: Double, fromLon: Double, toLat: Double, toLon: Double): Array<Any>?
    }
}

/** Where somebody on foot is along a [WalkPaths.Way]. */
class WalkProgress(private val way: WalkPaths.Way) {
    data class At(val step: WalkPaths.Step, val toStepM: Double, val leftM: Double, val leftS: Double, val offM: Double, val arrived: Boolean)

    private val along = DoubleArray(way.points.size / 2).also { d ->
        for (i in 1 until d.size) d[i] = d[i - 1] + Engine.distanceM(way.points[2 * i - 2], way.points[2 * i - 1], way.points[2 * i], way.points[2 * i + 1])
    }
    private var done = 0.0

    fun at(lat: Double, lon: Double): At {
        // Not back over ground already covered, and not on to a part of the way that only comes close by.
        var best = Double.MAX_VALUE
        var here = done
        val kx = 111_320.0 * Math.cos(Math.toRadians(lat))
        for (i in 1 until along.size) {
            if (along[i] < done - 30 || along[i - 1] > done + 200) continue
            val ax = (way.points[2 * i - 1] - lon) * kx; val ay = (way.points[2 * i - 2] - lat) * 111_320.0
            val bx = (way.points[2 * i + 1] - lon) * kx; val by = (way.points[2 * i] - lat) * 111_320.0
            val dx = bx - ax; val dy = by - ay
            val f = if (dx * dx + dy * dy > 0) (-(ax * dx + ay * dy) / (dx * dx + dy * dy)).coerceIn(0.0, 1.0) else 0.0
            val off = Math.hypot(ax + f * dx, ay + f * dy)
            if (off < best) { best = off; here = along[i - 1] + f * (along[i] - along[i - 1]) }
        }
        if (best < 40) done = here
        val left = (along.last() - done).coerceAtLeast(0.0)
        val next = way.steps.firstOrNull { it.atM > done + 5 } ?: way.steps.last()
        return At(next, (next.atM - done).coerceAtLeast(0.0), left, if (way.metres > 0) way.seconds * left / way.metres else 0.0, best, left < 15 && best < 40)
    }
}
