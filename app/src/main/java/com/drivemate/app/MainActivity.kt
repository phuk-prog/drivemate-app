package com.drivemate.app

import android.Manifest
import android.content.pm.PackageManager
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.ui.input.pointer.pointerInput
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Engine
import com.drivemate.app.data.Settings
import com.drivemate.app.location.GpsSource
import com.drivemate.app.map.DriveMap
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.MapPacks
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.DriveScreen
import com.drivemate.app.ui.GpsCard
import com.drivemate.app.ui.HomeScreen
import com.drivemate.app.ui.MapMistakesCard
import com.drivemate.app.ui.RoadReviewScreen
import com.drivemate.app.ui.MapUpdatesCard
import com.drivemate.app.ui.MapsCard
import com.drivemate.app.ui.OfflineDataCard
import com.drivemate.app.ui.PreviewScreen
import com.drivemate.app.ui.SearchScreen
import com.drivemate.app.ui.SettingsScreen
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.NightBlue
import com.drivemate.app.voice.Voice
import com.drivemate.app.online.Here
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.online.Online
import com.drivemate.app.online.TomTom
import com.drivemate.app.online.TrafficLayer
import com.drivemate.app.ui.NearbyPlace
import com.drivemate.app.ui.NearbyScreen
import kotlinx.coroutines.withContext
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private val app get() = application as DriveMateApp
    private val gps get() = app.gps
    private val routing get() = app.routing
    private val voice get() = app.voice
    private val mapPacks get() = app.mapPacks
    private val settings get() = app.settings
    private val online get() = app.online
    private val feed get() = app.feed

    /** Which screen shows when not driving. */
    private enum class Screen { Home, Search, SetHome, SetWork, AddStop, Preview, Settings, Nearby, Review, Replay, Walk, Dashcam }

    /** Where to look for fuel, parking or charging, and what first. */
    private data class NearbyAt(val kind: NearbyKind, val lat: Double, val lon: Double, val title: String)

    private fun hasLocation() = app.hasLocation()

    override fun onStart() {
        super.onStart()
        app.onScreen.value = true
        app.sunlight.onScreen(true)
        app.resumeTrip()
        // Back from Android's settings, where the driver may have allowed the music.
        if (settings.values.value.musicStrip && routing.drive.value != null) app.music.start()
    }

    override fun onStop() {
        (application as DriveMateApp).onScreen.value = false
        app.sunlight.onScreen(false)
        super.onStop()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContent {
            var allowed by remember { mutableStateOf(hasLocation()) }
            val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
                allowed = hasLocation()
            }
            val askMic = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> if (ok) app.control.tap() }
            var camRefused by remember { mutableStateOf(false) }
            val askCamera = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> camRefused = !ok; if (ok) settings.update { it.copy(dashcam = true) } }
            val askCamSound = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> camRefused = !ok; if (ok) settings.update { it.copy(dashcamSound = true) } }
            // "Where to?" said aloud on Home: into the search, for the driver to pick from.
            var said by remember { mutableStateOf("") }
            // Settings opens again on the page it was left from.
            var rare by remember { mutableStateOf(false) }
            var screen by remember { mutableStateOf(Screen.Home) }
            val ear = remember { com.drivemate.app.voice.Listener(this) { heard -> said = heard.first(); if (screen == Screen.Home) screen = Screen.Search } }
            androidx.compose.runtime.DisposableEffect(ear) { onDispose { ear.stop() } }
            val askEar = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> if (ok) ear.listen() }
            LaunchedEffect(allowed) { if (allowed) app.startGpsIfAllowed() }
            val gpsState by gps.state.collectAsState()
            val coreState by routing.core.state.collectAsState()
            val searchState by routing.searchData.state.collectAsState()
            val preview by routing.preview.collectAsState()
            val drive by routing.drive.collectAsState()
            val v by settings.values.collectAsState()
            var startError by remember { mutableStateOf<String?>(null) }
            var nearbyAt by remember { mutableStateOf<NearbyAt?>(null) }
            val dataReady = coreState is com.drivemate.app.routing.CoreDownloader.State.Ready &&
                searchState is com.drivemate.app.search.SearchData.State.Ready

            // Auto theme: Day map from sunrise to sunset where the car is (offline), checked every half minute.
            var nowMs by remember { mutableStateOf(System.currentTimeMillis()) }
            LaunchedEffect(Unit) { while (true) { kotlinx.coroutines.delay(30_000); nowMs = System.currentTimeMillis() } }
            val sunLat = gpsState.here?.lat ?: 53.5
            val sunLon = gpsState.here?.lon ?: -2.0
            val sun = remember(Math.round(sunLat * 4), Math.round(sunLon * 4), nowMs / 3_600_000) { Engine.sunTimes(sunLat, sunLon, nowMs) }
            val daylight = sun.isDay(nowMs)
            val sunny by app.sunlight.bright.collectAsState()
            LaunchedEffect(v.sunTheme, daylight) { app.sunlight.watch(v.sunTheme && daylight) }

            // Home: the road you are on, looked up now and then (offline).
            var roadHere by remember { mutableStateOf("") }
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
            // Home: how long to Home, Work and the last places from here. Worked out again after two minutes or 300 m.
            var times by remember { mutableStateOf<Map<SavedPlace, com.drivemate.app.ui.TripTime>>(emptyMap()) }
            LaunchedEffect(dataReady, screen, drive == null, v.home, v.work, v.recents, v.avoid) {
                if (!dataReady || screen != Screen.Home || drive != null) return@LaunchedEffect
                val places = (listOfNotNull(v.home, v.work) + v.recents.take(4)).distinct()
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
            // Home looks around (flat, zoomed out); everything else follows the car.
            var homeZoom by remember { mutableStateOf(15.8) }

            // On foot: where to, and the way there once it is found.
            var walkGoal by remember { mutableStateOf<SavedPlace?>(null) }
            var walkWay by remember { mutableStateOf<com.drivemate.app.engine.WalkPaths.Way?>(null) }

            fun goHome() {
                walkGoal = null
                walkWay = null
                routing.closePreview()
                feed.setRoute(null)
                feed.setAlternatives(null)
                feed.follow()
                startError = null
                screen = Screen.Home
            }

            // The place asked for, and where it was planned from: planned when there is a position, and again when a better one is somewhere else.
            var wanted by remember { mutableStateOf<SavedPlace?>(null) }
            var plannedFrom by remember { mutableStateOf<com.drivemate.app.engine.GpsFilter.Estimate?>(null) }

            var stop by remember { mutableStateOf<SavedPlace?>(null) }

            fun plan(p: SavedPlace) {
                val e = gps.state.value.here
                plannedFrom = e
                startError = null
                if (e == null) {
                    routing.closePreview()
                    startError = WAITING
                } else routing.showPreview(p, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, settings.values.value.avoid, stop)
            }

            /** By our own footpaths; without them, or where they do not lead there, the phone's walking map shows the way. */
            fun walkTo(p: SavedPlace) {
                val e = gps.state.value.estimate ?: return
                walkGoal = p
                app.scope.launch {
                    val way = withContext(Dispatchers.Default) { routing.walk(e.lat, e.lon, p.lat, p.lon) }
                    if (walkGoal != p || routing.drive.value != null) return@launch
                    if (way != null) {
                        walkWay = way
                        feed.setRoute(way.points)
                        homeZoom = 17.0
                        screen = Screen.Walk
                    } else if (screen != Screen.Walk) {
                        walkGoal = null
                        runCatching { startActivity(android.content.Intent(android.content.Intent.ACTION_VIEW, android.net.Uri.parse("geo:${p.lat},${p.lon}?q=${p.lat},${p.lon}(${android.net.Uri.encode(p.name)})"))) }
                    }
                }
            }

            fun preview(p: SavedPlace) {
                stop = null
                wanted = p
                screen = Screen.Preview
                plan(p)
            }
            val firstFix = gpsState.estimate != null
            LaunchedEffect(gpsState.rough, firstFix) {
                val p = wanted?.takeIf { screen == Screen.Preview && routing.drive.value == null } ?: return@LaunchedEffect
                val e = gps.state.value.here ?: return@LaunchedEffect
                val from = plannedFrom
                if (from == null || Engine.distanceM(from.lat, from.lon, e.lat, e.lon) > 100.0) plan(p)
            }

            // What the preview's cards leave free: top, bottom and left.
            var room by remember { mutableStateOf(Triple(0.14f, 0.4f, 0f)) }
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
            LaunchedEffect(Unit) {
                app.control.asks.collect { a ->
                    app.endDrive()
                    when (a) {
                        com.drivemate.app.voice.VoiceControl.Ask.End -> goHome()
                        is com.drivemate.app.voice.VoiceControl.Ask.GoTo -> preview(a.place)
                    }
                }
            }
            LaunchedEffect(screen, drive, homeZoom) {
                if ((screen == Screen.Home || screen == Screen.Walk) && drive == null) app.phoneMap.setBrowse(true, homeZoom) else app.phoneMap.setBrowse(false)
            }
            DriveMateTheme(choice = v.theme, daylight = daylight, black = v.blackNight, sunny = v.sunTheme && sunny) {
                val night = LocalDmColors.current.dark
                androidx.compose.runtime.SideEffect {
                    androidx.core.view.WindowCompat.getInsetsController(window, window.decorView)
                        .isAppearanceLightStatusBars = drive == null && !night
                }
                val mapView: @Composable (Modifier, Float, FloatArray) -> Unit = { m, cy, keep ->
                    DriveMap(app.phoneMap, look = LocalDmColors.current.map, centerY = cy, modifier = m, keepClear = keep)
                }
                val offline: @Composable () -> Unit = {
                    OfflineDataCard(
                        coreState, searchState, routing.core.onWifi(), routing::download,
                        sizeBytes = routing.core.sizeBytes() + routing.searchData.sizeBytes(),
                        onDelete = { routing.deleteOffline() },
                        onStop = routing::stopDownload,
                    )
                }
                val d = drive
                if (d != null) {
                    val ui by d.ui.collectAsState()
                    val track by app.music.track.collectAsState()
                    val blocked by app.blocks.all.collectAsState()
                    val listening by app.control.listener.state.collectAsState()
                    val carName by app.voice.car.collectAsState()
                    val cam by app.dashcam.state.collectAsState()
                    var hud by androidx.compose.runtime.saveable.rememberSaveable { mutableStateOf(false) }
                    if (hud) {
                        com.drivemate.app.ui.HudScreen(ui, v.hudMirrored, { on -> settings.update { it.copy(hudMirrored = on) } }) { hud = false }
                        return@DriveMateTheme
                    }
                    DriveScreen(
                        ui, d.destinationName, System.currentTimeMillis(), app.phoneMap,
                        voiceOn = v.voice, toggleVoice = { settings.update { it.copy(voice = !it.voice) } },
                        routePoints = d::routePoints,
                        searchStops = { text -> routing.searchStops(text, ui.state?.snappedLat, ui.state?.snappedLon) },
                        onAddStop = { r -> d.addStop(SavedPlace(r.name, r.area, r.lat, r.lon)) },
                        onStops = d::setStops, onBestOrder = app::bestOrder,
                        report = com.drivemate.app.ui.Report(app::correctLimit, app::undoLimit, app::markHere), onHud = { hud = true },
                        mic = if (!app.control.listener.available) null else com.drivemate.app.ui.Mic(listening == com.drivemate.app.voice.Listener.State.Listening) {
                            if (app.control.listener.allowed) app.control.tap() else askMic.launch(Manifest.permission.RECORD_AUDIO)
                        },
                        phoneOnRight = v.cars[carName.orEmpty()]?.phoneOnRight == true,
                        dashcam = if (cam.on) com.drivemate.app.ui.Dashcam(cam.filming, cam.line, app.dashcam::keep) else null,
                        onBlock = app::blockAhead,
                        onUnblock = if (blocked.isNotEmpty()) app::undoBlock else null,
                        onFaster = { yes -> if (yes) d.takeFaster() else d.stay() },
                        music = track?.takeIf { v.musicStrip }?.let { t -> { com.drivemate.app.ui.MusicStrip(t, app.music::previous, app.music::toggle, app.music::next) } },
                        onEnd = {
                            app.endDrive()
                            goHome()
                            // Stopped, and the maps disagreed on the way: ask now, while it is fresh.
                            if ((gps.state.value.estimate?.speedMps ?: 0.0) < 2.0 && app.reviews.waiting.isNotEmpty()) screen = Screen.Review
                        },
                        onParking = {
                            app.endDrive()
                            goHome()
                            nearbyAt = NearbyAt(NearbyKind.Parking, ui.toLat, ui.toLon, "Near ${d.destinationName}")
                            screen = Screen.Nearby
                        },
                    )
                    return@DriveMateTheme
                }
                if (!v.setupDone) {
                    androidx.compose.material3.AlertDialog(
                        onDismissRequest = { settings.update { it.copy(setupDone = true) } },
                        title = { androidx.compose.material3.Text("Set up DriveMate") },
                        text = {
                            androidx.compose.foundation.layout.Column {
                                androidx.compose.material3.Text("Choose voice guidance. Allow location on Home, then download the UK routing and search files. Detailed maps are in Settings, under Advanced. Online keys are optional.")
                                androidx.compose.material3.TextButton(onClick = { settings.update { it.copy(voice = !it.voice) } }) {
                                    androidx.compose.material3.Text(if (v.voice) "Spoken directions on" else "Spoken directions off")
                                }
                            }
                        },
                        confirmButton = {
                            androidx.compose.material3.TextButton(onClick = {
                                settings.update { it.copy(setupDone = true) }
                                if (!allowed) ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION,
                                    Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
                            }) { androidx.compose.material3.Text("Continue") }
                        },
                        dismissButton = {
                            androidx.compose.material3.TextButton(onClick = { settings.update { it.copy(setupDone = true) } }) {
                                androidx.compose.material3.Text("Skip setup")
                            }
                        },
                    )
                }
                var pin by remember { mutableStateOf<DoubleArray?>(null) }
                pin?.let { point ->
                    var address by remember(point) { mutableStateOf("") }
                    androidx.compose.material3.AlertDialog(
                        onDismissRequest = { pin = null },
                        title = { androidx.compose.material3.Text("Save this map point") },
                        text = {
                            androidx.compose.foundation.layout.Column {
                                androidx.compose.material3.OutlinedTextField(value = address, onValueChange = { address = it.take(120) },
                                label = { androidx.compose.material3.Text("House number, street and town") }, singleLine = true)
                                if (address.isBlank()) {
                                    val end = v.sectionFrom != null && v.sectionTo == null
                                    androidx.compose.material3.TextButton(onClick = {
                                        val p = SavedPlace("Section", "", point[0], point[1])
                                        settings.update { if (end) it.copy(sectionTo = p) else it.copy(sectionFrom = p, sectionTo = null) }
                                        pin = null
                                        android.widget.Toast.makeText(this@MainActivity, if (end) "Section saved for your next drive"
                                            else "Press and hold the end point next", android.widget.Toast.LENGTH_LONG).show()
                                    }) {
                                        androidx.compose.material3.Text(when {
                                            end -> "End average-speed section here"
                                            v.sectionTo != null -> "Replace section starting here"
                                            else -> "Start average-speed section here"
                                        })
                                    }
                                }
                            }
                        },
                        confirmButton = {
                            androidx.compose.material3.TextButton(enabled = address.isNotBlank(), onClick = {
                                val p = SavedPlace(address.trim(), "Saved map point", point[0], point[1])
                                settings.update { it.copy(addresses = listOf(p) + it.addresses.filterNot { a -> a.name.equals(p.name, true) }) }
                                pin = null
                            }) { androidx.compose.material3.Text("Save address") }
                        },
                        dismissButton = {
                            androidx.compose.material3.TextButton(onClick = { pin = null }) { androidx.compose.material3.Text("Cancel") }
                        },
                    )
                }
                BackHandler(enabled = screen != Screen.Home) { if (screen == Screen.AddStop) screen = Screen.Preview else goHome() }
                when (screen) {
                    Screen.Home -> HomeScreen(
                        map = { m, keep -> mapView(m.pointerInput(app.phoneMap) {
                            // Two taps come closer at that place, as everywhere; pinching does the rest.
                            detectTapGestures(onDoubleTap = { p -> app.phoneMap.gesture(p.x, p.y, 0f, 0f, 2f) }, onLongPress = { pos -> pin = app.phoneMap.pointAt(pos.x, pos.y) })
                        }, 0.48f, keep) },
                        home = v.home, work = v.work, recents = v.recents, times = times, estimate = gpsState.estimate,
                        hasLocation = allowed, dataReady = dataReady, offlineCard = offline,
                        whereLine = roadHere, roughLine = roughWords(gpsState), roughOld = gpsState.rough?.old == true, moved = app.phoneMap.moved.collectAsState().value,
                        mic = if (!ear.available) null else com.drivemate.app.ui.Mic(ear.state.collectAsState().value == com.drivemate.app.voice.Listener.State.Listening) {
                            if (ear.allowed) { app.voice.cancel(); ear.listen() } else askEar.launch(Manifest.permission.RECORD_AUDIO)
                        },
                        parked = v.parked?.takeIf { p -> gpsState.estimate?.let { com.drivemate.app.ui.near(it.lat, it.lon, p.lat, p.lon) in 60.0..5_000.0 } == true &&
                            System.currentTimeMillis() - v.parkedMs < 48 * 3_600_000L },
                        onWalk = { v.parked?.let { p -> walkTo(p.copy(name = "Your car")) } },
                        onCarNote = { note -> settings.update { it.copy(parked = it.parked?.copy(area = note)) } },
                        walkTo = v.walkTo?.takeIf { p -> v.parked != null && System.currentTimeMillis() - v.parkedMs < 3 * 3_600_000L &&
                            gpsState.estimate?.let { com.drivemate.app.ui.near(it.lat, it.lon, p.lat, p.lon) in 40.0..3_000.0 } == true },
                        onWalkThere = { v.walkTo?.let(::walkTo) }, onForgetWalk = { settings.update { it.copy(walkTo = null) } },
                        onForgetCar = { settings.update { it.copy(parked = null, walkTo = null) } },
                        onRecentre = { app.phoneMap.recentre(); homeZoom = 15.8 },
                        onZoom = { d -> app.phoneMap.recentre(); homeZoom = (homeZoom + d).coerceIn(11.0, 18.5) },
                        onAllowLocation = {
                            ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
                        },
                        onSearch = { said = ""; screen = Screen.Search },
                        onSetHome = { screen = Screen.SetHome },
                        onSetWork = { screen = Screen.SetWork },
                        onGo = ::preview,
                        onSettings = { rare = false; screen = Screen.Settings },
                        onNearby = { k ->
                            val e = gpsState.here
                            if (e == null) {
                                // As for a place tapped too early: say why, instead of nothing.
                                routing.closePreview()
                                wanted = null
                                startError = WAITING
                                screen = Screen.Preview
                            } else {
                                nearbyAt = NearbyAt(k, e.lat, e.lon, "Near you")
                                screen = Screen.Nearby
                            }
                        },
                    )
                    Screen.Search, Screen.SetHome, Screen.SetWork, Screen.AddStop -> {
                        val mode = screen
                        SearchScreen(
                            title = when (mode) { Screen.SetHome -> "Search for your home"; Screen.SetWork -> "Search for work"; Screen.AddStop -> "Stop on the way"; else -> "Where to?" },
                            recents = v.recents, start = if (mode == Screen.Search) said else "",
                            online = if (online.canSearch) { q ->
                                val e = gps.state.value.here
                                online.search(q, e?.lat, e?.lon)
                            } else null,
                            search = { q ->
                                val e = gps.state.value.here
                                routing.search(q, e?.lat, e?.lon, v.addresses)
                            },
                            onBack = { if (mode == Screen.AddStop) screen = Screen.Preview else goHome() },
                            onPick = { p ->
                                when (mode) {
                                    Screen.AddStop -> { stop = p; screen = Screen.Preview; wanted?.let(::plan) }
                                    Screen.SetHome -> { settings.update { it.copy(home = p) }; goHome() }
                                    Screen.SetWork -> { settings.update { it.copy(work = p) }; goHome() }
                                    else -> preview(p)
                                }
                            },
                        )
                    }
                    Screen.Walk -> {
                        val way = walkWay
                        val goal = walkGoal
                        if (way == null || goal == null) goHome() else com.drivemate.app.ui.WalkScreen(
                            map = { m -> mapView(m, 0.55f, FloatArray(0)) }, to = goal, way = way, estimate = gpsState.estimate,
                            onLost = { walkTo(goal) },
                            onThere = { if (goal.name != "Your car") settings.update { it.copy(walkTo = null) } },
                            onRecentre = { app.phoneMap.recentre(); homeZoom = 17.0 }, onEnd = { goHome() },
                        )
                    }
                    Screen.Replay -> com.drivemate.app.diagnostics.ReplayScreen(
                        java.io.File(filesDir, com.drivemate.app.location.TraceRecorder.DIR),
                        onShare = { com.drivemate.app.ui.shareFile(this@MainActivity, it, "application/json", "Share this drive") }, onBack = { screen = Screen.Settings },
                    )
                    Screen.Dashcam -> com.drivemate.app.ui.DashcamScreen(
                        app.dashcam.files, onShare = { com.drivemate.app.ui.shareFile(this@MainActivity, it, "video/mp4", "Share this video") }, onBack = { screen = Screen.Settings },
                    )
                    Screen.Review -> {
                        val all by app.reviews.all.collectAsState()
                        RoadReviewScreen(
                            all.filter { it.state == com.drivemate.app.data.RoadReviews.State.Waiting },
                            onLimit = { i, mph -> app.reviews.answer(i, mph = mph) }, onLanes = { i, l -> app.reviews.answer(i, lanes = l) },
                            onNotSure = app.reviews::notSure, onDone = { goHome() },
                        )
                    }
                    Screen.Preview -> {
                        val p = preview
                        PreviewScreen(
                            map = { m, keep -> mapView(m, 0.5f, keep) }, onRoom = { top, bottom, left -> room = Triple(top, bottom, left) },
                            placeOf = { app.phoneMap.screenAt(it) }, moved = app.phoneMap.moved.collectAsState().value, onWhole = app.phoneMap::recentre,
                            turns = { withContext(Dispatchers.Default) { routing.turns(v.avoid) } },
                            // Each one plans again at once, and is the same setting as in Settings.
                            choices = wanted?.let { to ->
                                fun choice(label: String, on: Boolean, change: (Settings.Values) -> Settings.Values) = com.drivemate.app.ui.RouteChoice(label, on) { settings.update(change); plan(to) }
                                listOf(
                                    choice("Avoid tolls", v.avoidTolls) { it.copy(avoidTolls = !it.avoidTolls) },
                                    choice("Avoid motorways", v.avoidMotorways) { it.copy(avoidMotorways = !it.avoidMotorways) },
                                    choice("Avoid ferries", v.avoidFerries) { it.copy(avoidFerries = !it.avoidFerries) },
                                    choice("Keep out of paid zones", v.vehicle.avoidZones) { it.copy(vehicle = it.vehicle.copy(avoidZones = !it.vehicle.avoidZones)) },
                                )
                            }.orEmpty(),
                            onAddStop = { screen = Screen.AddStop }, onRemoveStop = { stop = null; wanted?.let(::plan) },
                            preview = p ?: RoutingController.Preview(wanted ?: SavedPlace("Places near you", "", 0.0, 0.0), planning = false, error = startError),
                            fromWhere = roughWords(gpsState),
                            startError = startError,
                            onSelect = routing::select,
                            onGo = {
                                val to = p?.to
                                startError = routing.startDrive(voice, v.avoid, v.sectionFrom, v.sectionTo) { pts, marks, lanes -> feed.setRoute(pts, marks, lanes) }
                                if (startError == null) {
                                    to?.let(settings::addRecent)
                                    feed.setAlternatives(null)
                                    feed.follow()
                                    screen = Screen.Home
                                }
                            },
                            onBack = { goHome() },
                        )
                    }
                    Screen.Nearby -> {
                        val at = nearbyAt
                        if (at == null) {
                            goHome()
                        } else {
                            NearbyScreen(
                                first = at.kind, title = at.title,
                                offline = { k ->
                                    routing.nearby(k.offlineKinds, at.lat, at.lon).map {
                                        NearbyPlace(it.name, it.area.substringAfter(" \u00B7 "), it.lat, it.lon, it.distanceM, null)
                                    }
                                },
                                online = if (online.canSearch) { k -> online.nearby(k, at.lat, at.lon) } else null,
                                chargingNow = if (online.canTraffic) { id -> online.chargingNow(id) } else null,
                                onBack = { goHome() },
                                onPick = ::preview,
                            )
                        }
                    }
                    Screen.Settings -> SettingsScreen(
                        onReplay = { rare = true; screen = Screen.Replay }, startAdvanced = rare,
                        arrivals = remember { com.drivemate.app.data.ArrivalLog.lines(app.arrivals.read()) },
                        v = v, onChange = settings::update, offlineCard = offline,
                        mapsCard = {
                            val packs by mapPacks.ui.collectAsState()
                            val e = gpsState.estimate
                            val updating by app.updates.ui.collectAsState()
                            if (dataReady || mapPacks.installedIds().isNotEmpty())
                                MapUpdatesCard(updating, routing.core.mapDate, onCheck = { app.updates.check() }, onWhole = { app.updates.check(whole = true) },
                                    previousDate = routing.core.previousDate, onBack = { app.updates.goBack() })
                            val mistakes by app.mistakes.all.collectAsState()
                            val ctx = androidx.compose.ui.platform.LocalContext.current
                            MapMistakesCard(
                                road = e?.let { roadHere }, moving = (e?.speedMps ?: 0.0) > 2.0, saved = mistakes.size,
                                onSave = { kind ->
                                    if (e != null) app.mistakes.add(com.drivemate.app.data.MapMistakes.Mistake(kind, roadHere, e.lat, e.lon,
                                        e.headingDeg.takeIf { !it.isNaN() }, System.currentTimeMillis(), routing.core.mapDate))
                                },
                                onUndo = app.mistakes::undo, onClear = app.mistakes::clear,
                                onSend = {
                                    val send = android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain")
                                        .putExtra(android.content.Intent.EXTRA_TEXT, app.mistakes.text())
                                    ctx.startActivity(android.content.Intent.createChooser(send, "Send map mistakes"))
                                },
                            )
                            val reviews by app.reviews.all.collectAsState()
                            if (reviews.isNotEmpty()) com.drivemate.app.ui.RoadReviewCard(
                                reviews.count { it.state == com.drivemate.app.data.RoadReviews.State.Waiting },
                                reviews.count { it.state == com.drivemate.app.data.RoadReviews.State.Answered },
                                moving = (e?.speedMps ?: 0.0) > 2.0, onOpen = { screen = Screen.Review }, onForget = app.reviews::forget,
                            )
                            MapsCard(packs, e?.lat, e?.lon, onRefresh = mapPacks::refresh, onDownload = mapPacks::download, onDelete = mapPacks::delete)
                        },
                        dashcamCard = {
                            com.drivemate.app.ui.DashcamCard(
                                v, settings::update, refused = camRefused || (v.dashcam && !app.dashcam.allowed()),
                                onTurnOn = { askCamera.launch(Manifest.permission.CAMERA) }, onSound = { askCamSound.launch(Manifest.permission.RECORD_AUDIO) },
                                onVideos = { rare = true; screen = Screen.Dashcam },
                            )
                        },
                        gpsCard = {
                            GpsCard(gpsState, allowed) {
                                ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
                            }
                        },
                        testTomTom = { k -> online.use.forgetRefusals(); TomTom(k).test() },
                        compareLanes = { say -> online.compareLanes(app.assets.open("roadside/lane-compare.tsv").bufferedReader().use { it.readText() }, say) },
                        keyUse = online.use.summary(),
                        testHere = { k -> Here(k).test() },
                        testHighways = { k -> com.drivemate.app.online.NationalHighways(k).test() },
                        car = app.voice.car.collectAsState().value, musicAllowed = app.music.allowed(),
                        onAllowMusic = { runCatching { startActivity(android.content.Intent(android.provider.Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) } },
                        onTrySound = { app.voice.say("In 200 yards, turn left onto the High Street") },
                        onBack = { goHome() },
                    )
                }
            }
        }
    }
}

private const val WAITING = "Finding your position. Go near a window, or turn on Wi-Fi."

/** What the position is worth while the satellites have not been found; empty when they have, or when nothing is known. */
internal fun roughWords(s: com.drivemate.app.location.GpsSource.State): String = when {
    s.estimate != null -> ""
    s.rough == null -> ""
    s.rough.old -> "From where you last were. Finding GPS…"
    else -> "From about where you are. Finding GPS…"
}
