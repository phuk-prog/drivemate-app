package com.drivemate.app

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import com.drivemate.app.engine.Engine
import com.drivemate.app.online.TrafficLayer
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Everything that goes on by itself while the window is open. */
@Composable
internal fun MainState.Watch() {
    WatchHome()
    WatchOpened()
    WatchPreview()
    WatchDrives()
}

/** The routing and search files are both on the phone. */
@Composable
internal fun MainState.dataReady(): Boolean {
    val coreState by routing.core.state.collectAsState()
    val searchState by routing.searchData.state.collectAsState()
    return coreState is com.drivemate.app.routing.CoreDownloader.State.Ready &&
        searchState is com.drivemate.app.search.SearchData.State.Ready
}

/** Auto theme: Day map from sunrise to sunset where the car is (offline), checked every half minute. */
@Composable
internal fun MainState.daylight(): Boolean {
    val gpsState by gps.state.collectAsState()
    val v by settings.values.collectAsState()
    LaunchedEffect(Unit) { while (true) { kotlinx.coroutines.delay(30_000); nowMs = System.currentTimeMillis() } }
    val sunLat = gpsState.here?.lat ?: 53.5
    val sunLon = gpsState.here?.lon ?: -2.0
    val sun = remember(Math.round(sunLat * 4), Math.round(sunLon * 4), nowMs / 3_600_000) { Engine.sunTimes(sunLat, sunLon, nowMs) }
    val daylight = sun.isDay(nowMs)
    LaunchedEffect(v.sunTheme, daylight) { app.sunlight.watch(v.sunTheme && daylight) }
    return daylight
}

/** For Home: what it says of the road and the usual places, and how its map lies. */
@Composable
internal fun MainState.WatchHome() {
    val drive by routing.drive.collectAsState()
    val v by settings.values.collectAsState()
    val free by app.free.collectAsState()
    val dataReady = dataReady()
    // The road the car is on, looked up now and then (offline).
    LaunchedEffect(dataReady) {
        while (dataReady) {
            val e = gps.state.value.estimate
            if (e != null && routing.drive.value == null) {
                roadHere = withContext(Dispatchers.IO) {
                    routing.roadAt(e.lat, e.lon, if (e.speedMps > 3.0) e.headingDeg else Double.NaN)
                }
            }
            kotlinx.coroutines.delay(5_000)
        }
    }
    // Where the driver usually goes about now: looked at again when Home comes back and every ten minutes.
    val pastDrives by app.book.all.collectAsState()
    LaunchedEffect(pastDrives.past, screen == Screen.Home, v.keepTrips) {
        while (true) {
            usual = if (v.keepTrips) com.drivemate.app.data.UsualDrive.now(pastDrives.past) else null
            kotlinx.coroutines.delay(10 * 60_000)
        }
    }
    // How long to Home, Work and the last places from here. Worked out again after two minutes or 300 m.
    LaunchedEffect(dataReady, screen, drive == null, usual, v.home, v.work, v.recents, v.favourites, v.avoid) {
        if (!dataReady || screen != Screen.Home || drive != null) return@LaunchedEffect
        val places = (listOfNotNull(usual, v.home, v.work) + v.favourites.take(4) + v.recents.take(4)).distinct()
        var atLat = 0.0
        var atLon = 0.0
        var atMs = 0L
        while (true) {
            val e = gps.state.value.here
            val now = android.os.SystemClock.elapsedRealtime()
            if (e != null && (atMs == 0L || now - atMs > 120_000 || Engine.distanceM(atLat, atLon, e.lat, e.lon) > 300.0)) {
                atLat = e.lat
                atLon = e.lon
                atMs = now
                for (p in places) {
                    val t = withContext(Dispatchers.Default) { routing.tripTime(p, e.lat, e.lon, v.avoid) }
                    times = if (t == null) times - p else times + (p to t)
                }
            }
            kotlinx.coroutines.delay(3_000)
        }
    }
    // Recent places saved before postcodes had a town: add it once.
    LaunchedEffect(dataReady, v.recents) {
        if (!dataReady || v.recents.none { it.area.isBlank() }) return@LaunchedEffect
        val fixed = withContext(Dispatchers.IO) {
            v.recents.map { p -> if (p.area.isBlank()) p.copy(area = routing.placeName(p.lat, p.lon)) else p }
        }
        if (fixed.any { it.area.isNotBlank() } && fixed != v.recents) settings.update { it.copy(recents = fixed) }
    }
    val placesOn = screen == Screen.Home && drive == null && free == null && v.layers.places && routing.searchData.installed()
    LaunchedEffect(placesOn, v.vehicle, v.fuelPrices) { if (placesOn) round.run() }
    LaunchedEffect(screen, drive, homeZoom) {
        if ((screen == Screen.Home || screen == Screen.Walk) && drive == null) app.phoneMap.setBrowse(true, homeZoom) else app.phoneMap.setBrowse(false)
    }
}

/** A route, a search or the way back to the car that was asked for from outside. */
@Composable
internal fun MainState.WatchOpened() {
    val gpsState by gps.state.collectAsState()
    val drive by routing.drive.collectAsState()
    val v by settings.values.collectAsState()
    val toOpen by activity.opened.collectAsState()
    LaunchedEffect(toOpen, drive == null, (gpsState.estimate?.speedMps ?: 0.0) < 2.0) {
        val r = toOpen ?: return@LaunchedEffect
        if (routing.drive.value != null || app.free.value != null || (gps.state.value.estimate?.speedMps ?: 0.0) >= 2.0) return@LaunchedEffect
        activity.opened.value = null
        openRoute(r)
    }
    val searchNow by activity.asksSearch.collectAsState()
    LaunchedEffect(searchNow) { if (searchNow) { activity.asksSearch.value = false; if (drive == null && v.setupDone) { said = ""; screen = Screen.Search } } }
    val carNow by activity.asksCar.collectAsState()
    LaunchedEffect(carNow) { if (carNow) { activity.asksCar.value = false; if (drive == null) v.parked?.let { p -> walkTo(p.copy(name = "Your car")) } } }
}

/** The preview: planned again from a better place, and its routes drawn on the map. */
@Composable
internal fun MainState.WatchPreview() {
    val gpsState by gps.state.collectAsState()
    val preview by routing.preview.collectAsState()
    val firstFix = gpsState.estimate != null
    LaunchedEffect(gpsState.rough, firstFix) {
        val p = wanted?.takeIf { screen == Screen.Preview && routing.drive.value == null && fromPlace == null } ?: return@LaunchedEffect
        val e = gps.state.value.here ?: return@LaunchedEffect
        val from = plannedFrom
        if (from == null || Engine.distanceM(from.lat, from.lon, e.lat, e.lon) > 100.0) plan(p, preview?.wayIn)
    }

    // The preview's routes on the map: the selected one blue, the others grey, all in view.
    LaunchedEffect(preview?.plan, preview?.selected, room) {
        val p = preview ?: return@LaunchedEffect
        val plan = p.plan ?: return@LaunchedEffect
        val sel = plan.options.getOrNull(p.selected) ?: return@LaunchedEffect
        feed.setRoute(sel.points)
        feed.setAlternatives(plan.options.filter { it.index != p.selected }.map { it.points })
        feed.showRoutes(plan.options.map { it.points }, topFrac = room.first, bottomFrac = room.second, leftFrac = room.third)
    }
    LaunchedEffect(preview?.plan, preview?.selected, preview?.traffic) {
        val p = preview ?: return@LaunchedEffect
        val sel = p.plan?.options?.getOrNull(p.selected) ?: return@LaunchedEffect
        val t = p.traffic[p.selected]
        feed.setTraffic(if (t != null) TrafficLayer.lay(sel.points, t) else DoubleArray(0))
    }
}

/** What a drive leaves behind, and what is asked for aloud. */
@Composable
internal fun MainState.WatchDrives() {
    val gpsState by gps.state.collectAsState()
    val drive by routing.drive.collectAsState()
    val free by app.free.collectAsState()
    LaunchedEffect(Unit) {
        app.control.asks.collect { a ->
            app.endDrive()
            when (a) {
                com.drivemate.app.voice.VoiceControl.Ask.End -> goHome()
                is com.drivemate.app.voice.VoiceControl.Ask.GoTo -> preview(a.place)
            }
        }
    }
    // A drive has ended, however it did, and the maps differed on roads it went along: asked once the car stands still.
    val toReview by app.toReview.collectAsState()
    val still = (gpsState.estimate?.speedMps ?: 0.0) < 2.0
    LaunchedEffect(toReview, still, screen, drive == null) {
        if (toReview != null && still && drive == null && free == null && screen == Screen.Home) { reviewOf = toReview; app.toReview.value = null; screen = Screen.Review }
    }
    // Back in the app with a drive that has no destination still going on.
    LaunchedEffect(free, screen) { if (free != null && screen == Screen.Home) screen = Screen.Free else if (free == null && screen == Screen.Free) goHome() }
}
