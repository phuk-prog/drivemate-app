package com.drivemate.app

import android.os.SystemClock
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Looks after the driver: what others report of the road ahead, a break now and then, and the texts to whoever is kept told. */
internal class DriveCare(private val app: DriveMateApp) {
    /**
     * Every few seconds while driving: what others have sent of the road ahead, a break when it is time for one, and the texts to whoever is
     * kept told.
     */
    suspend fun loop() = kotlinx.coroutines.coroutineScope {
        var askedReports = 0L
        var sunAsked = 0L
        var sunSaid = 0L
        // The same list for as long as nothing in it changes, so that it is laid on the route once.
        var from: Triple<Any, Any, Boolean>? = null
        var list = emptyList<com.drivemate.app.routing.SharedHazards.Hazard>()
        fun remembered(a: List<com.drivemate.app.routing.SharedHazards.Hazard>, b: List<com.drivemate.app.routing.SharedHazards.Hazard>, noMobile: Boolean): List<com.drivemate.app.routing.SharedHazards.Hazard> {
            if (from?.first !== a || from?.second !== b || from?.third != noMobile) {
                from = Triple(a, b, noMobile)
                list = (a + b).filter { !noMobile || it.kind != com.drivemate.app.routing.SharedHazards.Kind.MobileCamera }
            }
            return list
        }
        val rest = com.drivemate.app.routing.BreakClock()
        val said = HashSet<com.drivemate.app.routing.SharedHazards.Hazard>()
        // One more driver who says so does not make it news.
        fun same(h: com.drivemate.app.routing.SharedHazards.Hazard) = h.copy(seenMs = 0, drivers = 0)
        var laidFor: DoubleArray? = null
        var laidOf: List<com.drivemate.app.routing.SharedHazards.Hazard>? = null
        var laid = emptyList<Pair<Double, com.drivemate.app.routing.SharedHazards.Hazard>>()
        while (true) {
            delay(3_000)
            val d = app.routing.drive.value
            val now = System.currentTimeMillis()
            val e = app.gps.state.value.estimate
            val speed = e?.speedMps ?: 0.0
            val due = rest.tick(SystemClock.elapsedRealtime(), speed) && app.settings.values.value.breakReminder
            if (d == null && app.free.value == null) { said.clear(); laidFor = null; continue }
            fun tell(text: String) { if (d != null) d.notice(text, now) else app.voice.say(text) }
            val within = maxOf(400.0, speed * 25)
            // Every two minutes, and only while driving.
            if (app.reports.on && e != null && now - askedReports > 2 * 60_000) { askedReports = now; launch(Dispatchers.IO) { app.reports.refresh(e.lat, e.lon, now) } }
            else if (!app.reports.on && app.reports.near.value.isNotEmpty()) app.reports.clear()
            val quiet = app.settings.values.value.quiet
            val sent = remembered(app.friends.all.value, app.reports.near.value, com.drivemate.app.data.Alert.MobileCamera in quiet)
            if (sent.isNotEmpty()) {
                val met = if (d != null) {
                    val pts = d.routePoints()
                    if (laidOf !== sent || laidFor?.contentEquals(pts) != true) {
                        laid = withContext(Dispatchers.Default) { com.drivemate.app.routing.SharedHazards.along(pts, sent.filter { it.untilMs > now }) }
                        laidFor = pts
                        laidOf = sent
                    }
                    laid.firstOrNull { it.first - d.alongM() in 0.0..within && same(it.second) !in said }?.second
                } else e?.takeIf { it.speedMps > 3 && !it.headingDeg.isNaN() }?.let { com.drivemate.app.routing.SharedHazards.ahead(it.lat, it.lon, it.headingDeg, within, sent.filter { it.untilMs > now && same(it) !in said }) }
                if (met != null) { said += same(met); tell("Take care ahead. ${com.drivemate.app.routing.SharedHazards.words(met, now)}") }
            }
            val s = d?.ui?.value?.state
            // A low sun on the road ahead: looked for once a minute, said no more than once in forty.
            if (d != null && s != null && s.onRoute && !s.arrived && speed > 9 && app.settings.values.value.sunWarnings && now - sunAsked > 60_000 && now - sunSaid > 40 * 60_000) {
                sunAsked = now
                val into = withContext(Dispatchers.Default) { com.drivemate.app.data.SunGlare.ahead(d.routePoints(), d.alongM(), now) }
                if (into > 0 && app.routing.drive.value === d) { sunSaid = now; tell("Low sun ahead if it is clear. Have your visor ready") }
            }
            if (d != null && s != null) {
                if (s.arrived) app.texts.end(arrived = true)
                else if (s.onRoute) app.texts.arrival(now + ((s.remainingS + (d.ui.value.trafficDelayS ?: 0.0)) * 1000).toLong(), now)
            }
            if (due && s?.arrived != true && (s == null || s.remainingS > 10 * 60)) {
                val place = if (d == null || e == null) null else app.routing.onTheWay(com.drivemate.app.online.NearbyKind.Food.offlineKinds, d.routePoints(), d.alongM(), doubleArrayOf(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN),
                    doubleArrayOf(d.ui.value.toLat, d.ui.value.toLon), d.stops(), d.avoid, most = 1).firstOrNull { it.aheadM < 50_000 }
                if (app.routing.drive.value === d) tell("You have driven for ${rest.driven}. Stop for 15 minutes when you can." + (place?.takeIf { it.place.name.isNotBlank() }?.let { " ${it.place.name} is ${com.drivemate.app.ui.distanceText(it.aheadM)} on." } ?: ""))
            }
        }
    }
}
