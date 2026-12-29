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
    private enum class Screen { Home, Search, SetHome, SetWork, AddStop, Preview, Settings, Free, Nearby, Review, Replay, Walk, Dashcam, Trips, PickStart }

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

    /** The arrival time as a line of words, to whom the driver picks. No place is in it. */
    private fun shareArrival() {
        val text = app.arrivalWords() ?: return
        startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain").putExtra(android.content.Intent.EXTRA_TEXT, text), "Send my arrival time"))
    }

    /** A route to show, as soon as the car stands still and no drive is on: from a file, or from a "time to leave". */
    private val opened = kotlinx.coroutines.flow.MutableStateFlow<com.drivemate.app.data.SavedRoute?>(null)

    /** Reads a GPX file that the driver picked or shared, keeps its route and shows it. */
    private fun readGpx(uri: android.net.Uri) {
        app.scope.launch {
            val r = withContext(Dispatchers.IO) {
                runCatching {
                    val name = contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }.orEmpty()
                    contentResolver.openInputStream(uri)?.use { com.drivemate.app.location.GpxRoute.read(it, name) }
                }.getOrNull()
            }
            if (r == null) android.widget.Toast.makeText(app, "There is no route in that file that DriveMate can read", android.widget.Toast.LENGTH_LONG).show()
            else {
                app.book.save(r)
                opened.value = r
            }
        }
    }

    private fun sendRoute(r: com.drivemate.app.data.SavedRoute) =
        startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain").putExtra(android.content.Intent.EXTRA_TEXT, r.text()), "Send this route"))

    private fun sendGpx(r: com.drivemate.app.data.SavedRoute) {
        runCatching {
            val dir = java.io.File(filesDir, com.drivemate.app.location.TraceRecorder.DIR).apply { mkdirs() }
            val file = java.io.File(dir, "route-${r.name.filter { it.isLetterOrDigit() || it == ' ' }.trim().take(40).ifBlank { "DriveMate" }}.gpx")
            file.writeText(com.drivemate.app.location.GpxRoute.write(r))
            com.drivemate.app.ui.shareFile(this, file, "application/gpx+xml", "Send this route")
        }
    }

    /** Opens the phone's calendar with the drive filled in. The driver saves it there: DriveMate neither reads nor writes the calendar. */
    private fun toCalendar(p: com.drivemate.app.data.PlannedDrive) {
        val e = android.provider.CalendarContract.Events.CONTENT_URI
        runCatching {
            startActivity(
                android.content.Intent(android.content.Intent.ACTION_INSERT, e)
                    .putExtra(android.provider.CalendarContract.Events.TITLE, "Drive to ${p.route.to.name}")
                    .putExtra(android.provider.CalendarContract.Events.EVENT_LOCATION, listOf(p.route.to.name, p.route.to.area).filter { it.isNotBlank() }.joinToString(", "))
                    .putExtra(android.provider.CalendarContract.EXTRA_EVENT_BEGIN_TIME, p.leaveMs)
                    .putExtra(android.provider.CalendarContract.EXTRA_EVENT_END_TIME, p.arriveMs ?: (p.leaveMs + 60 * 60_000L)),
            )
        }.onFailure { android.widget.Toast.makeText(this, "No calendar app on this phone", android.widget.Toast.LENGTH_LONG).show() }
    }

    /** Text shared to DriveMate from another app, not looked at yet. */
    private val shared = kotlinx.coroutines.flow.MutableStateFlow<String?>(null)

    private fun take(i: android.content.Intent?) {
        if (i == null) return
        i.getStringExtra(TripAlarm.PLAN)?.let { id -> opened.value = app.book.all.value.planned.firstOrNull { it.id == id }?.route }
        com.drivemate.app.data.NavAsk.read(i)?.let { a ->
            if (a.place != null) opened.value = com.drivemate.app.data.SavedRoute(a.place.name, null, emptyList(), a.place) else shared.value = a.words
            return
        }
        if (i.type == "application/gpx+xml") {
            val file = if (i.action == android.content.Intent.ACTION_VIEW) i.data else i.getParcelableExtra(android.content.Intent.EXTRA_STREAM, android.net.Uri::class.java)
            file?.let(::readGpx)
        }
        if (i.action != android.content.Intent.ACTION_SEND || i.type != "text/plain") return
        shared.value = i.getStringExtra(android.content.Intent.EXTRA_TEXT)?.take(8000)?.takeIf { it.isNotBlank() }
    }

    override fun onNewIntent(intent: android.content.Intent) {
        super.onNewIntent(intent)
        take(intent)
    }

    /** What was marked last, to whom the driver picks. The place is in it: that is the point of it. */
    private fun sendHazard() {
        val text = app.hazardWords() ?: return
        startActivity(android.content.Intent.createChooser(android.content.Intent(android.content.Intent.ACTION_SEND).setType("text/plain").putExtra(android.content.Intent.EXTRA_TEXT, text), "Send this hazard"))
    }

    /** The name and number behind a contact the driver picked. Android lends just that one: DriveMate cannot read the others. */
    private fun personAt(uri: android.net.Uri): Pair<String, String>? = runCatching {
        val phone = android.provider.ContactsContract.CommonDataKinds.Phone.NUMBER
        contentResolver.query(uri, arrayOf(android.provider.ContactsContract.CommonDataKinds.Phone.DISPLAY_NAME, phone), null, null, null)?.use { c -> if (c.moveToFirst()) c.getString(0).orEmpty() to c.getString(1).orEmpty() else null }
    }.getOrNull()?.takeIf { it.second.isNotBlank() }

    override fun onStop() {
        (application as DriveMateApp).onScreen.value = false
        app.sunlight.onScreen(false)
        super.onStop()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        if (savedInstanceState == null) take(intent)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        setContent {
            // Back, with nowhere in the app to go back to: out of sight but kept, so that it is there at once next time.
            BackHandler { moveTaskToBack(true) }
            var allowed by remember { mutableStateOf(hasLocation()) }
            val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
                allowed = hasLocation()
            }
            val askMic = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> if (ok) app.control.tap() }
            var askingFor by remember { mutableStateOf<String?>(null) }
            val askNear = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> askingFor?.let { car -> if (ok) settings.update { it.copy(askWhenConnected = it.askWhenConnected + car) } }; askingFor = null }
            var camRefused by remember { mutableStateOf(false) }
            val askCamera = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> camRefused = !ok; if (ok) settings.update { it.copy(dashcam = true) } }
            val askCamSound = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> camRefused = !ok; if (ok) settings.update { it.copy(dashcamSound = true) } }
            // Somebody to keep told of the trip: picked, then agreed to, and only then a first text goes.
            var person by remember { mutableStateOf<Pair<String, String>?>(null) }
            fun startTexts() {
                val p = person ?: return
                person = null
                val u = routing.drive.value?.ui?.value ?: return
                val s = u.state?.takeIf { !it.arrived } ?: return
                app.texts.start(p.first.ifBlank { p.second }, p.second, System.currentTimeMillis() + ((s.remainingS + (u.trafficDelayS ?: 0.0)) * 1000).toLong())
            }
            val askTexts = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
                if (ok) startTexts() else {
                    person = null
                    android.widget.Toast.makeText(this, "Android did not allow texts. For an app that was not installed from a store: Settings, Apps, DriveMate, the three dots, Allow restricted settings. Then try again.", android.widget.Toast.LENGTH_LONG).show()
                }
            }
            val pickPerson = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { r -> person = r.data?.data?.let(::personAt) }
            val pickGpx = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> uri?.let(::readGpx) }
            // The phone's contacts, for search. Refused for good, Android no longer asks: then its own settings page is the only way.
            var readsContacts by remember { mutableStateOf(app.contacts.allowed) }
            var askedBefore by remember { mutableStateOf(false) }
            val askContacts = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
                readsContacts = ok
                if (!ok && !askedBefore && !shouldShowRequestPermissionRationale(Manifest.permission.READ_CONTACTS))
                    startActivity(android.content.Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, android.net.Uri.fromParts("package", packageName, null)))
            }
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
            // In the preview: Settings, with what was chosen for this trip alone.
            val tripOnly by routing.trip.collectAsState()
            val tv = tripOnly?.on(v) ?: v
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
            // Where the driver usually goes about now: looked at again when Home comes back and every ten minutes.
            val pastDrives by app.book.all.collectAsState()
            val usual by androidx.compose.runtime.produceState<SavedPlace?>(null, pastDrives.past, screen == Screen.Home, v.keepTrips) {
                while (true) {
                    value = if (v.keepTrips) com.drivemate.app.data.UsualDrive.now(pastDrives.past) else null
                    kotlinx.coroutines.delay(10 * 60_000)
                }
            }
            var times by remember { mutableStateOf<Map<SavedPlace, com.drivemate.app.ui.TripTime>>(emptyMap()) }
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
            // Home looks around (flat, zoomed out); everything else follows the car.
            var homeZoom by remember { mutableStateOf(15.8) }

            // On foot: where to, and the way there once it is found.
            var walkGoal by remember { mutableStateOf<SavedPlace?>(null) }
            var walkWay by remember { mutableStateOf<com.drivemate.app.engine.WalkPaths.Way?>(null) }

            fun goHome() {
                walkGoal = null
                walkWay = null
                routing.closePreview()
                if (routing.drive.value == null) routing.trip.value = null
                feed.setRoute(null)
                feed.setAlternatives(null)
                feed.follow()
                startError = null
                screen = Screen.Home
            }

            // The place asked for, and where it was planned from: planned when there is a position, and again when a better one is somewhere else.
            var wanted by remember { mutableStateOf<SavedPlace?>(null) }
            var plannedFrom by remember { mutableStateOf<com.drivemate.app.engine.GpsFilter.Estimate?>(null) }

            var stops by remember { mutableStateOf<List<SavedPlace>>(emptyList()) }
            // Where the route starts, when that is not where the car is: for looking, and for drives that are planned.
            var fromPlace by remember { mutableStateOf<SavedPlace?>(null) }
            var settingsPart by remember { mutableStateOf<com.drivemate.app.ui.SettingsPart?>(null) }
            val free by app.free.collectAsState()

            // The charging stops that were put on the way, while they are still the stops.
            var charge by remember { mutableStateOf<com.drivemate.app.engine.Charging.Plan?>(null) }

            fun plan(p: SavedPlace, wayIn: Int? = null) {
                val e = gps.state.value.here
                plannedFrom = e
                startError = null
                val start = fromPlace
                if (start != null) routing.showPreview(p, start.lat, start.lon, null, app.choices().avoid, stops, wayIn)
                else if (e == null) {
                    routing.closePreview()
                    startError = WAITING
                } else routing.showPreview(p, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, app.choices().avoid, stops, wayIn)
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
                stops = emptyList()
                fromPlace = null
                routing.trip.value = null // another trip: as in Settings
                wanted = p
                screen = Screen.Preview
                plan(p)
            }

            /** A route that was kept: from its own start, unless the car is there. */
            fun openRoute(r: com.drivemate.app.data.SavedRoute) {
                val e = gps.state.value.here
                stops = r.stops
                fromPlace = r.from?.takeIf { e == null || Engine.distanceM(it.lat, it.lon, e.lat, e.lon) > 300.0 }
                routing.trip.value = null
                wanted = r.to
                screen = Screen.Preview
                plan(r.to)
            }

            /** The route in the preview, to keep or to send. Where the car is now is not in it. */
            fun routeNow(): com.drivemate.app.data.SavedRoute? = wanted?.let { to -> com.drivemate.app.data.SavedRoute(fromPlace?.let { "${it.name} to ${to.name}" } ?: to.name, fromPlace, stops, to) }

            val toOpen by opened.collectAsState()
            LaunchedEffect(toOpen, drive == null, (gpsState.estimate?.speedMps ?: 0.0) < 2.0) {
                val r = toOpen ?: return@LaunchedEffect
                if (routing.drive.value != null || app.free.value != null || (gps.state.value.estimate?.speedMps ?: 0.0) >= 2.0) return@LaunchedEffect
                opened.value = null
                openRoute(r)
            }
            val firstFix = gpsState.estimate != null
            LaunchedEffect(gpsState.rough, firstFix) {
                val p = wanted?.takeIf { screen == Screen.Preview && routing.drive.value == null && fromPlace == null } ?: return@LaunchedEffect
                val e = gps.state.value.here ?: return@LaunchedEffect
                val from = plannedFrom
                if (from == null || Engine.distanceM(from.lat, from.lon, e.lat, e.lon) > 100.0) plan(p, preview?.wayIn)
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
            // A drive has ended, however it did, and the maps differed on roads it went along: asked once the car stands still.
            val toReview by app.toReview.collectAsState()
            var reviewOf by remember { mutableStateOf<Long?>(null) }
            val still = (gpsState.estimate?.speedMps ?: 0.0) < 2.0
            LaunchedEffect(toReview, still, screen, drive == null) {
                if (toReview != null && still && drive == null && free == null && screen == Screen.Home) { reviewOf = toReview; app.toReview.value = null; screen = Screen.Review }
            }
            // Back in the app with a drive that has no destination still going on.
            LaunchedEffect(free, screen) { if (free != null && screen == Screen.Home) screen = Screen.Free else if (free == null && screen == Screen.Free) goHome() }
            var forgotten by remember { mutableStateOf(0) }
            // Fuel, parking and the like on Home's map.
            val round = remember { com.drivemate.app.map.PlacesRound(app.phoneMap, routing::nearby, app::fuelPence) }
            val placesOn = screen == Screen.Home && drive == null && free == null && v.layers.places && routing.searchData.installed()
            LaunchedEffect(placesOn, v.vehicle, v.fuelPrices) { if (placesOn) round.run() }
            LaunchedEffect(screen, drive, homeZoom) {
                if ((screen == Screen.Home || screen == Screen.Walk) && drive == null) app.phoneMap.setBrowse(true, homeZoom) else app.phoneMap.setBrowse(false)
            }
            DriveMateTheme(choice = v.theme, daylight = daylight, black = v.blackNight, sunny = v.sunTheme && sunny) {
                val show = remember(v.showSpeed, v.showLimit, v.mapView, v.alertsOnly, v.quiet, v.rerouting, v.screenStyle) {
                    com.drivemate.app.ui.DriveShow(v.showSpeed, v.showLimit, v.mapView == com.drivemate.app.data.MapView.North, v.alertsOnly, v.quiet, v.rerouting == com.drivemate.app.data.Rerouting.Manual, v.screenStyle != com.drivemate.app.data.ScreenStyle.Everything) {
                        if (!app.phoneMap.moved.value) settings.update { it.copy(mapView = it.mapView.next) }
                    }
                }
                val night = LocalDmColors.current.dark
                androidx.compose.runtime.SideEffect {
                    androidx.core.view.WindowCompat.getInsetsController(window, window.decorView)
                        .isAppearanceLightStatusBars = drive == null && !night
                }
                person?.let { p ->
                    androidx.compose.material3.AlertDialog(
                        onDismissRequest = { person = null },
                        title = { androidx.compose.material3.Text("Text ${p.first.ifBlank { p.second }}?") },
                        text = { androidx.compose.material3.Text("DriveMate sends a text to ${p.second} now with your arrival time, another when that changes by 10 minutes or more, and one when you arrive. Never more than ${com.drivemate.app.routing.TripTexts.MOST}, and never where you are. Your network may charge for them. If DriveMate is closed on the way, they stop.") },
                        confirmButton = { androidx.compose.material3.TextButton(onClick = { if (app.texts.allowed) startTexts() else askTexts.launch(Manifest.permission.SEND_SMS) }) { androidx.compose.material3.Text("Send them") } },
                        dismissButton = { androidx.compose.material3.TextButton(onClick = { person = null }) { androidx.compose.material3.Text("Cancel") } },
                    )
                }
                val came by shared.collectAsState()
                came?.takeIf { (gpsState.estimate?.speedMps ?: 0.0) < 2.0 }?.let { text ->
                    val hazard = remember(text) { com.drivemate.app.routing.SharedHazards.read(text, System.currentTimeMillis()) }
                    val route = remember(text) { com.drivemate.app.data.SavedRoute.read(text) }
                    if (route != null) androidx.compose.material3.AlertDialog(
                        onDismissRequest = { shared.value = null },
                        title = { androidx.compose.material3.Text("Keep this route?") },
                        text = { androidx.compose.material3.Text("${route.name}, to ${route.to.name}" + (if (route.stops.isEmpty()) "" else " with ${route.stops.size} on the way") + ". It goes under Trips.") },
                        confirmButton = { androidx.compose.material3.TextButton(onClick = { app.book.save(route); if (drive == null) opened.value = route; shared.value = null }) { androidx.compose.material3.Text("Keep it") } },
                        dismissButton = { androidx.compose.material3.TextButton(onClick = { shared.value = null }) { androidx.compose.material3.Text("No") } },
                    ) else if (hazard != null) androidx.compose.material3.AlertDialog(
                        onDismissRequest = { shared.value = null },
                        title = { androidx.compose.material3.Text("Be warned of this?") },
                        text = { androidx.compose.material3.Text("${com.drivemate.app.routing.SharedHazards.words(hazard, System.currentTimeMillis())}.\n\nDriveMate will say so when it is ahead of you. It is one person's word: routes stay as they are. It goes by itself when it is likely to be over.") },
                        confirmButton = { androidx.compose.material3.TextButton(onClick = { app.friends.add(hazard); shared.value = null }) { androidx.compose.material3.Text("Yes") } },
                        dismissButton = { androidx.compose.material3.TextButton(onClick = { shared.value = null }) { androidx.compose.material3.Text("No") } },
                    ) else LaunchedEffect(text) {
                        shared.value = null
                        if (text.contains("DriveMate hazard:")) android.widget.Toast.makeText(this@MainActivity, "That hazard is over by now, or the message is not whole", android.widget.Toast.LENGTH_LONG).show()
                        else if (drive == null && v.setupDone) { said = text.lineSequence().first { it.isNotBlank() }.trim().take(80); screen = Screen.Search }
                    }
                }
                val mapView: @Composable (Modifier, Float, FloatArray) -> Unit = { m, cy, keep ->
                    DriveMap(app.phoneMap, look = LocalDmColors.current.map, centerY = cy, modifier = m, keepClear = keep)
                }
                val offline: @Composable () -> Unit = {
                    OfflineDataCard(
                        coreState, searchState, routing.core.onWifi(), { mobile -> routing.download(mobile && !v.wifiOnly) },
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
                    val told by app.texts.told.collectAsState()
                    var hud by androidx.compose.runtime.saveable.rememberSaveable { mutableStateOf(false) }
                    if (hud) {
                        com.drivemate.app.ui.HudScreen(ui, v.hudMirrored, { on -> settings.update { it.copy(hudMirrored = on) } }) { hud = false }
                        return@DriveMateTheme
                    }
                    androidx.compose.runtime.CompositionLocalProvider(com.drivemate.app.ui.LocalDriveShow provides show) { DriveScreen(
                        ui, d.destinationName, System.currentTimeMillis(), app.phoneMap,
                        // All directions, warnings only, nothing, and round again.
                        voiceOn = v.voice, toggleVoice = { settings.update { if (!it.voice) it.copy(voice = true, alertsOnly = false) else if (it.alertsOnly) it.copy(voice = false) else it.copy(alertsOnly = true) } },
                        routePoints = d::routePoints,
                        searchStops = { text -> routing.searchStops(text, ui.state?.snappedLat, ui.state?.snappedLon) },
                        onAddStop = { r -> d.addStop(SavedPlace(r.name, r.area, r.lat, r.lon)) },
                        onStops = d::setStops, onBestOrder = app::bestOrder,
                        report = com.drivemate.app.ui.Report(wrong = app::thatWasWrong, limit = app::correctLimit, undoLimit = app::undoLimit, mark = app::markHere, send = ::sendHazard, shared = v.shareReports && !v.offlineOnly && com.drivemate.app.online.SharedReports.address(v.reportsServer) != null), onHud = { hud = true },
                        mic = if (!app.control.listener.available) null else com.drivemate.app.ui.Mic(listening == com.drivemate.app.voice.Listener.State.Listening) {
                            if (app.control.listener.allowed) app.control.tap() else askMic.launch(Manifest.permission.RECORD_AUDIO)
                        },
                        phoneOnRight = v.cars[carName.orEmpty()]?.phoneOnRight == true,
                        dashcam = if (cam.on) com.drivemate.app.ui.Dashcam(cam.filming, cam.line, app.dashcam::keep) else null,
                        trip = remember(d, told) {
                            com.drivemate.app.ui.Trip(
                                com.drivemate.app.ui.OnTheWay(
                                    find = { kind ->
                                        val e = d.place
                                        val u = d.ui.value
                                        if (e == null) emptyList() else routing.onTheWay(kind.offlineKinds, d.routePoints(), d.alongM(),
                                            doubleArrayOf(e.lat, e.lon, if (e.speedMps >= 3.0) e.headingDeg else Double.NaN), doubleArrayOf(u.toLat, u.toLon), d.stops(), d.avoid,
                                            price = if (kind == NearbyKind.Fuel) app::fuelPence else null)
                                    },
                                    pence = app::fuelPence,
                                    pick = { w -> d.addStop(SavedPlace(w.place.name, w.place.area, w.place.lat, w.place.lon)) },
                                ),
                                onShare = { shareArrival() },
                                textsTo = told?.let { it.name + if (it.failed) " (the last one did not go)" else "" },
                                onTexts = if (!app.texts.possible) null else ({
                                    runCatching { pickPerson.launch(android.content.Intent(android.content.Intent.ACTION_PICK, android.provider.ContactsContract.CommonDataKinds.Phone.CONTENT_URI)) }
                                    Unit
                                }),
                                onStopTexts = app.texts::stop,
                                differs = if (v.layers.differs) ui.differs else emptyList(),
                                quick = { com.drivemate.app.ui.QuickSettings(settings.values.collectAsState().value, settings::update) },
                            )
                        },
                        onBlock = app::blockAhead,
                        onUnblock = if (blocked.isNotEmpty()) app::undoBlock else null,
                        onFaster = { yes -> if (yes) app.scope.launch { d.off { takeFaster() } } else d.stay() },
                        music = track?.takeIf { v.musicStrip }?.let { t -> { com.drivemate.app.ui.MusicStrip(t, app.music::previous, app.music::toggle, app.music::next, app.music::switch) } },
                        onEnd = {
                            app.endDrive()
                            goHome()
                        },
                        onParking = {
                            app.endDrive()
                            goHome()
                            nearbyAt = NearbyAt(NearbyKind.Parking, ui.toLat, ui.toLon, "Near ${d.destinationName}")
                            screen = Screen.Nearby
                        },
                    ) }
                    return@DriveMateTheme
                }
                if (!v.setupDone) {
                    androidx.compose.material3.AlertDialog(
                        onDismissRequest = { settings.update { it.copy(setupDone = true) } },
                        title = { androidx.compose.material3.Text("Set up DriveMate") },
                        text = {
                            androidx.compose.foundation.layout.Column {
                                androidx.compose.material3.Text("Choose voice guidance. Allow location on Home, then download the UK routing and search files. Detailed maps are in Settings, under Offline Maps & System. Online keys are optional.")
                                androidx.compose.material3.Text("How much on the screen while you drive?", fontWeight = androidx.compose.ui.text.font.FontWeight.Bold)
                                com.drivemate.app.ui.StyleChoice(v, settings::update)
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
                var layers by remember { mutableStateOf(false) }
                if (layers) androidx.compose.material3.AlertDialog(
                    onDismissRequest = { layers = false },
                    title = { androidx.compose.material3.Text("On the map") },
                    text = { com.drivemate.app.ui.LayerToggles(v, settings::update) },
                    confirmButton = { androidx.compose.material3.TextButton(onClick = { layers = false }) { androidx.compose.material3.Text("Done") } },
                )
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
                BackHandler(enabled = screen != Screen.Home && screen != Screen.Free) { if (screen == Screen.AddStop || screen == Screen.PickStart) screen = Screen.Preview else goHome() }
                when (screen) {
                    Screen.Home -> HomeScreen(
                        map = { m, keep -> mapView(m.pointerInput(app.phoneMap) {
                            // Two taps come closer at that place, as everywhere; pinching does the rest.
                            detectTapGestures(onTap = { p -> round.under(p.x, p.y, 30 * resources.displayMetrics.density)?.let { f -> preview(SavedPlace(f.name, f.area, f.lat, f.lon)) } }, onDoubleTap = { p -> app.phoneMap.gesture(p.x, p.y, 0f, 0f, 2f) }, onLongPress = { pos -> pin = app.phoneMap.pointAt(pos.x, pos.y) })
                        }, 0.48f, keep) },
                        home = v.home, work = v.work, recents = v.recents, favourites = v.favourites, times = times, estimate = gpsState.estimate,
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
                        onForgetCar = { settings.update { it.copy(parked = null, walkTo = null, carsLeft = it.carsLeft.filterValues { p -> p.place.lat != it.parked?.lat || p.place.lon != it.parked?.lon }) } },
                        parkedNote = v.pin?.takeIf { it.atMs == v.parkedMs }?.let(::pinWords).orEmpty(),
                        onJustDrive = if (!dataReady || !allowed) null else app::startFreeDrive,
                        usual = usual, onTrips = { screen = Screen.Trips }, onLayers = { layers = true },
                        onRecentre = { app.phoneMap.recentre(); homeZoom = 15.8 },
                        onZoom = { d -> app.phoneMap.recentre(); homeZoom = (homeZoom + d).coerceIn(11.0, 18.5) },
                        onAllowLocation = {
                            ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
                        },
                        onSearch = { said = ""; screen = Screen.Search },
                        onSetHome = { screen = Screen.SetHome },
                        onSetWork = { screen = Screen.SetWork },
                        onGo = ::preview,
                        onSettings = { rare = false; settingsPart = null; screen = Screen.Settings },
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
                    Screen.Search, Screen.SetHome, Screen.SetWork, Screen.AddStop, Screen.PickStart -> {
                        val mode = screen
                        var people by remember { mutableStateOf<List<com.drivemate.app.data.Contact>>(emptyList()) }
                        LaunchedEffect(readsContacts) { people = withContext(Dispatchers.IO) { app.contacts.read() } }
                        SearchScreen(
                            contacts = people, locate = { routing.locate(it, online) },
                            onAllowContacts = if (readsContacts || app.contacts.allowed) null else ({
                                askedBefore = shouldShowRequestPermissionRationale(Manifest.permission.READ_CONTACTS)
                                askContacts.launch(Manifest.permission.READ_CONTACTS)
                            }),
                            title = when (mode) { Screen.SetHome -> "Search for your home"; Screen.SetWork -> "Search for work"; Screen.AddStop -> "Stop on the way"; Screen.PickStart -> "Start from where?"; else -> "Where to?" },
                            recents = v.recents, start = if (mode == Screen.Search) said else "",
                            online = if (online.canSearch) { q ->
                                val e = gps.state.value.here
                                online.search(q, e?.lat, e?.lon)
                            } else null,
                            search = { q ->
                                val e = gps.state.value.here
                                routing.search(q, e?.lat, e?.lon, v.addresses)
                            },
                            onBack = { if (mode == Screen.AddStop || mode == Screen.PickStart) screen = Screen.Preview else goHome() },
                            onPick = { p ->
                                when (mode) {
                                    Screen.AddStop -> { stops = stops + p; screen = Screen.Preview; wanted?.let { w -> plan(w, preview?.wayIn) } }
                                    Screen.PickStart -> { fromPlace = p; screen = Screen.Preview; wanted?.let { w -> plan(w, preview?.wayIn) } }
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
                    Screen.Trips -> com.drivemate.app.ui.TripsScreen(
                        app.book.all.collectAsState().value, onOpen = { openRoute(it) },
                        onDropPlan = { p -> TripAlarm.cancel(this@MainActivity, p); app.book.drop(p) }, onCalendar = { p -> toCalendar(p) }, onDropRoute = { r -> app.book.drop(r) },
                        onShare = { r -> sendRoute(r) }, onGpx = { r -> sendGpx(r) }, onImport = { pickGpx.launch(arrayOf("*/*")) },
                        keepPast = v.keepTrips, onKeepPast = { on -> settings.update { it.copy(keepTrips = on) } }, onForgetPast = { app.book.forgetPast() },
                        onGo = { preview(it) }, onBack = { goHome() },
                        record = remember(v.drivingRecord, forgotten) { com.drivemate.app.data.DrivingRecord.lines(app.record.read()) }, keepRecord = v.drivingRecord,
                        onKeepRecord = { on -> settings.update { it.copy(drivingRecord = on) } }, onForgetRecord = { app.record.clear(); forgotten++ },
                    )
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
                            all.filter { it.state == com.drivemate.app.data.RoadReviews.State.Waiting && (reviewOf == null || it.timeMs == reviewOf) },
                            onLimit = { i, mph -> app.reviews.answer(i, mph = mph) }, onLanes = { i, l -> app.reviews.answer(i, lanes = l) }, onSaid = { i, t -> app.reviews.answer(i, said = t) },
                            onNotSure = app.reviews::notSure, onDone = { goHome() },
                        )
                    }
                    Screen.Preview -> {
                        val p = preview
                        PreviewScreen(
                            map = { m, keep -> mapView(m, 0.5f, keep) }, onRoom = { top, bottom, left -> room = Triple(top, bottom, left) },
                            placeOf = { app.phoneMap.screenAt(it) }, moved = app.phoneMap.moved.collectAsState().value, onWhole = app.phoneMap::recentre,
                            turns = { withContext(Dispatchers.Default) { routing.turns(tv.avoid) } },
                            // Each one plans again at once, and is for this trip only: Settings stay as they are.
                            choices = wanted?.let { to ->
                                fun choice(label: String, on: Boolean, change: (com.drivemate.app.data.TripOptions) -> com.drivemate.app.data.TripOptions) = com.drivemate.app.ui.RouteChoice(label, on) { routing.trip.value = change(com.drivemate.app.data.TripOptions.of(app.choices())); plan(to, p?.wayIn) }
                                listOf(
                                    choice("Avoid tolls", tv.avoidTolls) { it.copy(avoidTolls = !it.avoidTolls) },
                                    choice("Avoid motorways", tv.avoidMotorways) { it.copy(avoidMotorways = !it.avoidMotorways) },
                                    choice("Avoid ferries", tv.avoidFerries) { it.copy(avoidFerries = !it.avoidFerries) },
                                    choice("Avoid unpaved roads", tv.avoidUnpaved) { it.copy(avoidUnpaved = !it.avoidUnpaved) },
                                    choice("Avoid difficult junctions", tv.avoidHard) { it.copy(avoidHard = !it.avoidHard) },
                                    choice("Keep out of paid zones", tv.vehicle.avoidZones) { it.copy(avoidZones = !it.avoidZones) },
                                )
                            }.orEmpty(),
                            onAddStop = { screen = Screen.AddStop }, onStops = { stops = it; wanted?.let { w -> plan(w, p?.wayIn) } },
                            onBestOrder = { p?.let { routing.bestOrder(it) }?.let { best -> stops = best; wanted?.let { w -> plan(w, p.wayIn) }; "In the quickest order" } ?: "This is the quickest order" },
                            onTheWay = p?.plan?.options?.getOrNull(p.selected)?.let { way ->
                                com.drivemate.app.ui.OnTheWay(
                                    find = { k -> routing.onTheWay(k.offlineKinds, way.points, 0.0, p.from, doubleArrayOf(p.aim.lat, p.aim.lon), p.stops.flatMap { listOf(it.lat, it.lon) }.toDoubleArray(), tv.avoid,
                                        price = if (k == NearbyKind.Fuel) app::fuelPence else null) },
                                    pence = app::fuelPence,
                                    // Where it comes along the way, among the stops there are already, the quickest order decides if the driver asks.
                                    pick = { w -> stops = listOf(SavedPlace(w.place.name, w.place.area, w.place.lat, w.place.lon)) + stops; wanted?.let { x -> plan(x, p.wayIn) }; null },
                                )
                            },
                            onParkingThere = wanted?.let { to -> { nearbyAt = NearbyAt(NearbyKind.Parking, to.lat, to.lon, "Near ${to.name}"); screen = Screen.Nearby } },
                            leaveBy = p?.let { now -> { at -> leaveWords(routing.leaveBy(now, nextAt(at)), at) } },
                            arriveIf = p?.let { now -> { at -> nextAt(at).let { leave -> arriveWords(leave, routing.secondsAt(now, leave)) } } },
                            favourite = wanted?.let { to -> v.favourites.any(to::samePlace).let { kept -> kept to { settings.favourite(to, !kept) } } },
                            goal = wanted?.let { to -> com.drivemate.app.ui.GoalChoice(tv.goal) { g -> routing.trip.value = com.drivemate.app.data.TripOptions.of(app.choices()).copy(goal = g); plan(to, p?.wayIn) } },
                            keeping = wanted?.let { to ->
                                com.drivemate.app.ui.TripKeeping(
                                    start = fromPlace?.name, onStart = { screen = Screen.PickStart },
                                    onSwap = {
                                        val e = gps.state.value.here
                                        val end = fromPlace ?: e?.let { SavedPlace(roadHere.ifBlank { "Where I was" }, "", it.lat, it.lon) }
                                        if (end != null) { fromPlace = to; wanted = end; stops = stops.reversed(); plan(end) }
                                    },
                                    onHere = { fromPlace = null; plan(to, p?.wayIn) },
                                    onSave = { routeNow()?.let { app.book.save(it); "Saved under Trips as ${it.name}" }.orEmpty() },
                                    onShare = { routeNow()?.let { sendRoute(it) } },
                                    plan = { day, at, arrive ->
                                        val time = day.atTime(at)
                                        val route = routeNow()
                                        val leave = if (p == null || route == null || !time.isAfter(java.time.LocalDateTime.now())) null else if (arrive) routing.leaveBy(p, time) else time
                                        if (leave == null || route == null) "That is too soon, or past." else {
                                            fun ms(t: java.time.LocalDateTime) = t.atZone(java.time.ZoneId.systemDefault()).toInstant().toEpochMilli()
                                            app.book.plan(com.drivemate.app.data.PlannedDrive(java.util.UUID.randomUUID().toString(), route, ms(leave), if (arrive) ms(time) else null))
                                            TripAlarm.schedule(app)
                                            "Kept under Trips. Leave ${leave.format(java.time.format.DateTimeFormatter.ofPattern("EEEE HH:mm", java.util.Locale.UK))}, by the usual traffic. " +
                                                if (getSystemService(android.app.NotificationManager::class.java).areNotificationsEnabled()) "A reminder comes about 15 minutes before." else "Notifications are off for DriveMate: allow them in Android's settings to be reminded."
                                        }
                                    },
                                )
                            },
                            onWayIn = { i -> wanted?.let { plan(it, i) } },
                            charging = p?.takeIf { v.vehicle.kind == com.drivemate.app.data.VehicleKind.Electric && v.ev.set }?.let { now ->
                                com.drivemate.app.ui.ChargeWays(plan = { routing.chargePlan(now, v.ev) }, use = { c -> charge = c; stops = c.places; wanted?.let { plan(it, now.wayIn) } },
                                    used = charge?.takeIf { c -> c.stops.isNotEmpty() && c.places == now.stops })
                            },
                            costOf = app::costWords, fuelOf = app::fuelPounds,
                            detail = mapPacks.ui.collectAsState().value.let { packs ->
                                val way = p?.plan?.options?.getOrNull(p.selected)
                                remember(way, packs.status, packs.packs) { way?.let { mapPacks.missing(it.points) }.orEmpty() }.takeIf { it.isNotEmpty() && !v.offlineOnly }?.let { l ->
                                    "No detailed map yet for ${l.take(3).joinToString(", ") { it.name }}${if (l.size > 3) " and ${l.size - 3} more" else ""} (${l.sumOf { it.bytes } / 1_000_000} MB). The way is right without it, but streets and buildings are missing." to {
                                        l.forEach { mapPacks.download(it, false) }
                                        if (routing.core.onWifi()) "Fetching them now" else "They need Wi-Fi: get them in Settings, under Offline Maps & System"
                                    }
                                }
                            },
                            range = v.ev.takeIf { v.vehicle.kind == com.drivemate.app.data.VehicleKind.Electric && it.set },
                            preview = p ?: RoutingController.Preview(wanted ?: SavedPlace("Places near you", "", 0.0, 0.0), planning = false, error = startError),
                            fromWhere = roughWords(gpsState),
                            startError = startError,
                            onSelect = routing::select,
                            onGo = if (fromPlace != null) ({ fromPlace = null; wanted?.let { plan(it, p?.wayIn) } }) else ({
                                val to = p?.to
                                startError = routing.startDrive(voice, tv.avoid, v.sectionFrom, v.sectionTo) { pts, marks, lanes -> feed.setRoute(pts, marks, lanes) }
                                if (startError == null) {
                                    to?.let(settings::addRecent)
                                    feed.setAlternatives(null)
                                    feed.follow()
                                    screen = Screen.Home
                                }
                            }),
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
                                plug = v.ev.plug, chargingNow = if (online.canChargers) { id -> online.chargingNow(id) } else null,
                                pence = app::fuelPence,
                                onBack = { goHome() },
                                onPick = ::preview,
                            )
                        }
                    }
                    Screen.Free -> {
                        val f = free
                        if (f == null) goHome() else androidx.compose.runtime.CompositionLocalProvider(com.drivemate.app.ui.LocalDriveShow provides show) { com.drivemate.app.ui.FreeDriveScreen(
                            f.ui.collectAsState().value, map = { m, keep -> mapView(m, if (show.north) 0.5f else 0.68f, keep) }, voiceOn = v.voice, toggleVoice = { settings.update { it.copy(voice = !it.voice) } },
                            moved = app.phoneMap.moved.collectAsState().value, onRecentre = app.phoneMap::recentre,
                            onMark = { app.markHere("Marked on a drive").substringBefore(".") }, onSearch = { said = ""; screen = Screen.Search }, onEnd = { app.stopFreeDrive(); goHome() },
                        ) }
                    }
                    Screen.Settings -> SettingsScreen(
                        onReplay = { rare = true; settingsPart = com.drivemate.app.ui.SettingsPart.System; screen = Screen.Replay }, startAdvanced = rare, start = settingsPart, onPart = { settingsPart = it; if (it == null) rare = false },
                        moving = (gpsState.estimate?.speedMps ?: 0.0) > 3.0,
                        canPlay = app.voice::available, playsAt = app.voice::actual,
                        onAskWhenConnected = { name, on ->
                            if (on && checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) { askingFor = name; askNear.launch(Manifest.permission.BLUETOOTH_CONNECT) }
                            else settings.update { it.copy(askWhenConnected = if (on) it.askWhenConnected + name else it.askWhenConnected - name) }
                        },
                        privacyCard = {
                            val traces = java.io.File(filesDir, com.drivemate.app.location.TraceRecorder.DIR)
                            var changed by remember { mutableStateOf(0) }
                            val mistakes by app.mistakes.all.collectAsState()
                            val reviews by app.reviews.all.collectAsState()
                            fun kept(name: String, amount: String, clear: (() -> Unit)?) = com.drivemate.app.data.PrivacyReport.Kept(name, amount, clear?.let { { it(); changed++ } })
                            val drives = remember(changed) { com.drivemate.app.data.PrivacyReport.files(traces, ".csv", ".jsonl", ".json", ".gpx") }
                            val times = remember(changed) { app.arrivals.read().size }
                            val keys = listOf(v.tomtomKey, v.hereKey, v.highwaysKey).count { it.isNotBlank() }
                            var backupSaid by remember { mutableStateOf("") }
                            val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { to ->
                                if (to != null) backupSaid = runCatching { contentResolver.openOutputStream(to)!!.use { it.write(com.drivemate.app.data.Backup.write(settings, app.book).toByteArray()) } }.fold({ "Saved. Send it to your new phone, and open it there from this page" }, { "It could not be saved there" })
                            }
                            val bring = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { from ->
                                if (from != null) {
                                    val text = runCatching { contentResolver.openInputStream(from)!!.use { i -> String(i.readNBytes(4_000_000)) } }.getOrNull()
                                    backupSaid = if (text == null) "It could not be read" else com.drivemate.app.data.Backup.read(text, settings, app.book)
                                    TripAlarm.schedule(app)
                                }
                            }
                            com.drivemate.app.ui.BackupCard(backupSaid, onSave = { save.launch(com.drivemate.app.data.Backup.NAME) }, onBring = { bring.launch(arrayOf("application/json", "text/plain", "application/octet-stream")) })
                            com.drivemate.app.ui.PrivacyCard(
                                v, settings::update,
                                listOf(
                                    kept("Home, Work, recent and saved places", "${listOfNotNull(v.home, v.work).size + v.recents.size + v.addresses.size + v.favourites.size} places", { settings.update { it.copy(home = null, work = null, recents = emptyList(), favourites = emptyList(), addresses = emptyList(), sectionFrom = null, sectionTo = null) } }),
                                    kept("Your phone's contacts", if (app.contacts.allowed) "Read when you search, never kept. To stop: Android settings, Apps, DriveMate, Permissions" else "Not read", null),
                                    app.book.all.collectAsState().value.let { b -> kept("Saved routes and planned drives", "${b.routes.size + b.planned.size}", { b.planned.forEach { TripAlarm.cancel(this@MainActivity, it) }; app.book.forgetRoutes() }) },
                                    app.book.all.collectAsState().value.let { b -> kept("Where you drove", if (b.past.isEmpty()) "None" else "${b.past.size} drives", app.book::forgetPast) },
                                    kept("Where cars were left", "${maxOf(v.carsLeft.size, if (v.parked != null) 1 else 0)}", { settings.update { it.copy(parked = null, walkTo = null, carsLeft = emptyMap()) } }),
                                    kept("Where you stopped at places", "${v.stoppedAt.size}", { settings.update { it.copy(stoppedAt = emptyList()) } }),
                                    kept("How you drive", remember(changed) { "${app.record.read().size} drives, no places" }, app.record::clear),
                                    kept("Crossings and zones to pay for", remember(changed) { "${PayLater.count(app)}" }, { PayLater.forget(app) }),
                                    kept("Hazards others sent you", "${app.friends.all.collectAsState().value.size}", app.friends::clear),
                                    kept("Recorded drives", if (drives.isEmpty()) "None" else "${drives.size} files, ${maxOf(1, drives.sumOf { it.length() } / 1_000_000)} MB. They hold where you were", if (app.routing.drive.value != null) null else ({ drives.forEach { it.delete() } })),
                                    kept("Arrival times and your pace", "$times drives, no places", { app.arrivals.clear(); settings.update { it.copy(driveRatios = emptyList()) } }),
                                    kept("Places you marked", "${mistakes.size}", app.mistakes::clear),
                                    kept("Your answers about roads", "${reviews.size}", app.reviews::forget),
                                    kept("Your keys", if (keys == 0) "None" else "$keys, encrypted by Android", { settings.update { it.copy(tomtomKey = "", hereKey = "", highwaysKey = "") } }),
                                ),
                                export = { places -> com.drivemate.app.data.PrivacyReport.export(v, traces, times, mistakes.size, reviews.size, places) },
                                onSend = { text -> com.drivemate.app.ui.shareFile(this@MainActivity, com.drivemate.app.data.PrivacyReport.write(filesDir, text), "text/plain", "Send my data") },
                            )
                        },
                        arrivals = remember { com.drivemate.app.data.ArrivalLog.lines(app.arrivals.read()) },
                        v = v, onChange = settings::update, offlineCard = offline,
                        mapsCard = {
                            val packs by mapPacks.ui.collectAsState()
                            val e = gpsState.estimate
                            val updating by app.updates.ui.collectAsState()
                            if (dataReady || mapPacks.installedIds().isNotEmpty())
                                MapUpdatesCard(updating, routing.core.mapDate, onCheck = { app.updates.check() }, onWhole = {
                                        if (v.wifiOnly && !routing.core.onWifi()) android.widget.Toast.makeText(this@MainActivity, "Waiting for Wi-Fi, as set in Settings", android.widget.Toast.LENGTH_LONG).show()
                                        else app.updates.check(whole = true)
                                    },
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
                                moving = (e?.speedMps ?: 0.0) > 2.0, onOpen = { reviewOf = null; screen = Screen.Review }, onForget = app.reviews::forget,
                            )
                            MapsCard(packs, e?.lat, e?.lon, onRefresh = mapPacks::refresh, onDownload = { p, mobile -> mapPacks.download(p, mobile && !v.wifiOnly) }, onDelete = mapPacks::delete, wifiOnly = v.wifiOnly)
                        },
                        dashcamCard = {
                            com.drivemate.app.ui.DashcamCard(
                                v, settings::update, refused = camRefused || (v.dashcam && !app.dashcam.allowed()),
                                onTurnOn = { askCamera.launch(Manifest.permission.CAMERA) }, onSound = { askCamSound.launch(Manifest.permission.RECORD_AUDIO) },
                                onVideos = { rare = true; settingsPart = com.drivemate.app.ui.SettingsPart.Car; screen = Screen.Dashcam },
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
                        speakers = remember(settingsPart) { app.voice.speakers() },
                        onTrySound = { app.voice.say("In ${Engine.spokenDistance(183.0)}, turn left onto the High Street", always = true) },
                        onBack = { goHome() },
                    )
                }
            }
        }
    }
}

/** The next time a clock shows [at]. */
internal fun nextAt(at: java.time.LocalTime, now: java.time.LocalDateTime = java.time.LocalDateTime.now()): java.time.LocalDateTime =
    now.toLocalDate().atTime(at).let { if (it.isAfter(now)) it else it.plusDays(1) }

internal fun leaveWords(leave: java.time.LocalDateTime?, at: java.time.LocalTime): String {
    val said = java.time.format.DateTimeFormatter.ofPattern("HH:mm")
    if (leave == null) return "There is not enough time left to be there at ${at.format(said)}."
    val day = if (leave.toLocalDate() == java.time.LocalDate.now()) "" else " tomorrow"
    return "Leave by ${leave.format(said)}$day, by the usual traffic at that time. Give yourself some more."
}

/** When one is there, setting off at [leave] and on the way for [seconds]. */
internal fun arriveWords(leave: java.time.LocalDateTime, seconds: Double?): String {
    if (seconds == null) return "It could not be worked out."
    val there = leave.plusSeconds(seconds.toLong())
    val days = java.time.temporal.ChronoUnit.DAYS.between(java.time.LocalDate.now(), there.toLocalDate())
    val day = if (days == 0L) "" else if (days == 1L) " tomorrow" else " in $days days"
    return "There at about ${there.format(java.time.format.DateTimeFormatter.ofPattern("HH:mm"))}$day: ${com.drivemate.app.ui.durationText(seconds)}, by the usual traffic at that time."
}

/** "Left 2 h ago, to within 10 yds". */
internal fun pinWords(p: com.drivemate.app.data.CarPin, now: Long = System.currentTimeMillis()): String {
    val min = ((now - p.atMs) / 60_000).coerceAtLeast(0)
    val ago = if (min < 1) "just now" else if (min < 60) "$min min ago" else "${min / 60} h ago"
    return "left $ago" + if (p.accuracyM >= 5) ", to within ${com.drivemate.app.ui.distanceText(p.accuracyM)}" else ""
}

private const val WAITING = "Finding your position. Go near a window, or turn on Wi-Fi."

/** What the position is worth while the satellites have not been found; empty when they have, or when nothing is known. */
internal fun roughWords(s: com.drivemate.app.location.GpsSource.State): String = when {
    s.estimate != null -> ""
    s.rough == null -> ""
    s.rough.old -> "From where you last were. Finding GPS…"
    else -> "From about where you are. Finding GPS…"
}
