package com.drivemate.app

import android.os.SystemClock
import com.drivemate.app.online.TrafficLayer
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** What comes over the internet while driving: live traffic, trouble and weather on the way, and the colours of the roads round about. */
internal class LiveNews(private val app: DriveMateApp) {
    /** Live traffic (online, with a TomTom key): every 3 minutes, soon after a new route, and soon again when there was no answer. */
    suspend fun traffic(d: com.drivemate.app.routing.DriveController) {
        var lastRoute: DoubleArray? = null
        var lastFetch = 0L
        var failed = false
        var factsFor: DoubleArray? = null
        while (true) {
            val pts = d.routePoints()
            val now = SystemClock.elapsedRealtime()
            val newRoute = lastRoute == null || !pts.contentEquals(lastRoute)
            // Close to the end there is nothing left to know. A run of new routes (a car park) is not a run of requests.
            val worth = (d.ui.value.state?.remainingM ?: 1e9) > 1_500 && d.ui.value.state?.arrived != true
            val since = now - lastFetch
            val due = if (newRoute) lastFetch == 0L || since > 20_000 else since > (if (failed) 45_000L else 180_000L * app.online.use.stretch(com.drivemate.app.online.KeyUse.Service.Incidents))
            if (app.online.canTrouble && worth && due) {
                lastRoute = pts
                lastFetch = now
                val along = d.alongM()
                val rest = restOfRoute(pts, along)
                val t = if (rest.size >= 4) withContext(Dispatchers.IO) { app.online.traffic(rest) } else null
                failed = t == null && app.online.canTraffic
                // Limits and lanes do not change on a drive: once for each route.
                if (rest.size >= 4 && (factsFor == null || !pts.contentEquals(factsFor))) {
                    val facts = withContext(Dispatchers.IO) { app.online.roadFacts(rest)?.let { TrafficLayer.layFacts(pts, it, app.online.roadsToCompare(rest)) } }
                    if (facts != null && app.routing.drive.value === d) {
                        d.off { setRoadFacts(pts, facts) }
                        factsFor = pts
                    }
                }
                val laid = if (rest.size >= 4) withContext(Dispatchers.Default) {
                    app.routing.learnTrouble(rest, whole = false)?.let { TrafficLayer.layIncidents(pts, it) }
                } else null
                if (app.routing.drive.value === d) d.off { useLive(); if (laid != null) setIncidents(pts, laid) }
                if (app.routing.drive.value === d && pts.contentEquals(d.routePoints())) {
                    d.off { setTraffic(pts, t, along, SystemClock.elapsedRealtime()) }
                    if (t != null || !d.hasTraffic) app.feed.setTraffic(if (t == null) DoubleArray(0) else TrafficLayer.lay(pts, t))
                }
                // Is there a better way now? Asked of the driver, never done for them.
                val from = d.placeToAsk(System.currentTimeMillis())
                if (from != null && laid != null && rest.size >= 4) {
                    val ui = d.ui.value
                    val ahead = laid.toList().chunked(5).filter { it[0] > d.alongM() }.flatten().toDoubleArray()
                    val stop = d.stops()
                    val f = withContext(Dispatchers.Default) {
                        app.routing.fasterWay(from, doubleArrayOf(ui.toLat, ui.toLon), stop, d.avoid, rest, t,
                            TrafficLayer.closed(ahead), System.currentTimeMillis(), app.settings.values.value.let { if (it.rerouting == com.drivemate.app.data.Rerouting.Manual) 0 else it.fasterFromMin })
                    }
                    if (f != null && app.routing.drive.value === d && pts.contentEquals(d.routePoints())) {
                        val at = System.currentTimeMillis()
                        if (app.settings.values.value.rerouting == com.drivemate.app.data.Rerouting.Auto) {
                            d.taken(at)
                            if (d.off { replanNow(com.drivemate.app.data.Why.faster(f.savesS, f.closed)) }) d.notice(if (f.closed) "The road is closed ahead. Going round it." else "Going a faster way. It saves about ${((f.savesS ?: 0.0) / 60).toInt()} minutes.", at)
                        } else d.offer(f.copy(untilMs = at + 30_000), at)
                    }
                }
            } else if (!app.online.canTrouble && lastRoute != null) {
                lastRoute = null
                withContext(Dispatchers.Default) { app.routing.goRound(emptyList()) } // only what the driver has blocked
                d.off { useLive(); clearTraffic(); setIncidents(routePoints(), DoubleArray(0)) }
                app.feed.setTraffic(DoubleArray(0))
            }
            delay(5_000)
        }
    }

    /** The weather ahead: at the start, every half hour, and for a new route that goes somewhere else. */
    suspend fun weather(d: com.drivemate.app.routing.DriveController) {
        var askedFor: DoubleArray? = null
        var asked = 0L
        while (true) {
            val s = d.ui.value.state
            val now = SystemClock.elapsedRealtime()
            val pts = d.routePoints()
            val other = askedFor?.let { !it.contentEquals(pts) && TrafficLayer.newRoadM(it, pts) > 10_000 } ?: true
            if (app.settings.values.value.weather && s != null && !s.arrived && s.remainingM > 3_000 && (asked == 0L || now - asked > 30 * 60_000 || (other && now - asked > 60_000))) {
                asked = now
                askedFor = pts
                val w = app.routing.weather(pts, d.alongM(), s.remainingS)
                if (app.routing.drive.value === d) d.setWeather(w)
            } else if (!app.settings.values.value.weather) d.setWeather(null)
            delay(10_000)
        }
    }

    /** Colours for the roads around the car, wherever there is trouble: on a drive, or while the app is on screen. */
    suspend fun roads() {
        val roads = com.drivemate.app.online.RoadTraffic(SystemClock::elapsedRealtime, app.online::roadTraffic) { app.online.use.stretch(com.drivemate.app.online.KeyUse.Service.Tiles) }
        while (true) {
            val e = app.gps.state.value.here
            if (!app.online.canTraffic) {
                roads.clear()
                app.feed.setRoadTraffic(DoubleArray(0))
            } else if (e != null && (app.onScreen.value || app.routing.drive.value != null)) {
                app.feed.setRoadTraffic(withContext(Dispatchers.IO) { roads.refresh(e.lat, e.lon) })
            }
            delay(20_000)
        }
    }

    /** The route from [alongM] to its end, as lat, lon, ... (what traffic is asked for). */
    private fun restOfRoute(pts: DoubleArray, alongM: Double): DoubleArray {
        var done = 0.0
        val n = pts.size / 2
        for (i in 1 until n) {
            val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_320.0
            val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_320.0 * Math.cos(Math.toRadians(pts[2 * i]))
            done += Math.hypot(dx, dy)
            if (done >= alongM) return pts.copyOfRange(2 * (i - 1), pts.size)
        }
        return DoubleArray(0)
    }
}
