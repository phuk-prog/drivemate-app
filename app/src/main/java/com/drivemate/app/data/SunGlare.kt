package com.drivemate.app.data

import com.drivemate.app.engine.Engine
import kotlin.math.abs
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.sin

/**
 * A low sun straight ahead, worked out from the time and the road, with no internet. Whether there are clouds, hills or houses in the way is
 * not known, so it says "if it is clear".
 */
object SunGlare {
    /** Degrees: how high the sun is, and which way it is from north. Good to about a fifth of a degree. */
    data class Sun(val highDeg: Double, val azimuthDeg: Double)

    fun sun(lat: Double, lon: Double, ms: Long): Sun {
        val r = Math.PI / 180
        val d = ms / 86_400_000.0 + 2_440_587.5 - 2_451_545.0
        val g = (357.529 + 0.98560028 * d) * r
        val q = 280.459 + 0.98564736 * d
        val l = (q + 1.915 * sin(g) + 0.020 * sin(2 * g)) * r
        val e = (23.439 - 0.00000036 * d) * r
        val ra = atan2(cos(e) * sin(l), cos(l))
        val dec = asin(sin(e) * sin(l))
        val hour = ((18.697374558 + 24.06570982441908 * d) * 15 + lon) * r - ra
        val high = asin(sin(lat * r) * sin(dec) + cos(lat * r) * cos(dec) * cos(hour))
        val az = atan2(-sin(hour) * cos(dec), sin(dec) * cos(lat * r) - cos(dec) * sin(lat * r) * cos(hour))
        return Sun(high / r, (az / r + 360) % 360)
    }

    private const val AHEAD_M = 4_000.0
    private const val LONG_M = 1_500.0

    /** How far the road runs into a low sun within the next two and a half miles, in metres; 0: not for long enough to matter. */
    fun ahead(route: DoubleArray, alongM: Double, ms: Long): Double {
        val n = route.size / 2
        if (n < 2) return 0.0
        var at = 0.0
        var into = 0.0
        var sun: Sun? = null
        for (i in 1 until n) {
            val len = Engine.distanceM(route[2 * i - 2], route[2 * i - 1], route[2 * i], route[2 * i + 1])
            at += len
            if (at < alongM) continue
            if (at > alongM + AHEAD_M) break
            val s = sun ?: sun(route[2 * i], route[2 * i + 1], ms).also { sun = it }
            if (s.highDeg !in 0.5..11.0) return 0.0
            val way = Math.toDegrees(atan2((route[2 * i + 1] - route[2 * i - 1]) * cos(Math.toRadians(route[2 * i])), route[2 * i] - route[2 * i - 2]))
            if (abs(Math.IEEEremainder(way - s.azimuthDeg, 360.0)) < 22) into += len
        }
        return if (into >= LONG_M) into else 0.0
    }
}
