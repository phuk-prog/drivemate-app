package com.drivemate.app

import android.os.SystemClock
import com.drivemate.app.data.MPS_PER_MPH
import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.routing.DriveController
import kotlinx.coroutines.delay

/**
 * A pretend drive along the route, at the road's own limit and slower at the turns, for trying the app without a car. Google asks for it in
 * the car (NavigationManagerCallback.onAutoDriveEnabled). Nothing is learned from it and nothing about it is kept.
 */
class TestDrive(private val move: suspend (GpsFilter.Estimate) -> Unit) {
    /** From the next drive on, or for the one that is on, the car is a pretend one. */
    @Volatile var on = false

    suspend fun run(d: DriveController) {
        var route = DoubleArray(0)
        var along = 0.0
        var speed = 0.0
        while (true) {
            if (on) {
                val now = d.routePoints()
                if (now !== route) { along = if (route.isEmpty()) d.alongM() else 0.0; route = now }
                if (route.size < 4) return
                val s = d.ui.value.state
                val road = (s?.speedLimitMph?.takeIf { it > 0 } ?: 30) * MPS_PER_MPH
                val turn = s?.toStepM?.takeIf { s.stepIndex > 0 } ?: 1e9
                val want = if (s?.arrived == true) 0.0 else if (turn < 60) minOf(road, 7.0) else if (turn < 150) minOf(road, 13.0) else road
                speed += (want - speed).coerceIn(-3.0, 2.0)
                along += speed
                val (lat, lon, heading) = at(route, along) ?: at(route, Double.MAX_VALUE)!!.also { speed = 0.0 }
                move(GpsFilter.Estimate(lat, lon, speed, heading, 5.0, false, SystemClock.elapsedRealtimeNanos() / 1e9, heading))
            }
            delay(1_000)
        }
    }

    /** The place so many metres along, and the way the road goes there. Null: past the end; the end itself for [Double.MAX_VALUE]. */
    private fun at(p: DoubleArray, metres: Double): Triple<Double, Double, Double>? {
        var left = metres
        var way = 0.0
        for (i in 1 until p.size / 2) {
            val (aLat, aLon, bLat, bLon) = p.sliceArray(2 * i - 2..2 * i + 1).toList()
            val m = Engine.distanceM(aLat, aLon, bLat, bLon)
            if (m < 0.01) continue
            way = (Math.toDegrees(Math.atan2((bLon - aLon) * Math.cos(Math.toRadians(aLat)), bLat - aLat)) + 360) % 360
            if (left <= m) return Triple(aLat + (bLat - aLat) * left / m, aLon + (bLon - aLon) * left / m, way)
            left -= m
        }
        return if (metres == Double.MAX_VALUE) Triple(p[p.size - 2], p[p.size - 1], way) else null
    }
}
