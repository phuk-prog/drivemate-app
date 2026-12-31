package com.drivemate.app

import android.Manifest
import android.content.pm.PackageManager
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.input.pointer.pointerInput
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Engine
import com.drivemate.app.online.Here
import com.drivemate.app.online.TomTom
import com.drivemate.app.ui.GpsCard
import com.drivemate.app.ui.HomeScreen
import com.drivemate.app.ui.NearbyPlace
import com.drivemate.app.ui.NearbyScreen
import com.drivemate.app.ui.RoadReviewScreen
import com.drivemate.app.ui.SearchScreen
import com.drivemate.app.ui.SettingsScreen
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
internal fun MainState.HomePlace(onLayers: () -> Unit, onPin: (DoubleArray) -> Unit) {
    val gpsState by gps.state.collectAsState()
    val v by settings.values.collectAsState()
    val dataReady = dataReady()
    HomeScreen(
        map = { m, keep -> MapHere(m.pointerInput(app.phoneMap) {
            // Two taps come closer at that place, as everywhere; pinching does the rest.
            detectTapGestures(onTap = { p -> round.under(p.x, p.y, 30 * activity.resources.displayMetrics.density)?.let { f -> preview(SavedPlace(f.name, f.area, f.lat, f.lon)) } }, onDoubleTap = { p -> app.phoneMap.gesture(p.x, p.y, 0f, 0f, 2f) }, onLongPress = { pos -> app.phoneMap.pointAt(pos.x, pos.y)?.let(onPin) })
        }, 0.48f, keep) },
        home = v.home, work = v.work, recents = v.recents, favourites = v.favourites, times = times, estimate = gpsState.estimate,
        hasLocation = allowed, dataReady = dataReady, offlineCard = { OfflineFiles() },
        whereLine = roadHere, roughLine = roughWords(gpsState), roughOld = gpsState.rough?.old == true, moved = app.phoneMap.moved.collectAsState().value,
        mic = if (!ear.available) null else com.drivemate.app.ui.Mic(ear.state.collectAsState().value == com.drivemate.app.voice.Listener.State.Listening) {
            if (ear.allowed) { app.voice.cancel(); ear.listen() } else asks.askEar.launch(Manifest.permission.RECORD_AUDIO)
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
        usual = usual, onTrips = { screen = Screen.Trips }, onLayers = onLayers,
        onRecentre = { app.phoneMap.recentre(); homeZoom = 15.8 },
        onZoom = { d -> app.phoneMap.recentre(); homeZoom = (homeZoom + d).coerceIn(11.0, 18.5) },
        onAllowLocation = {
            asks.ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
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
}

@Composable
internal fun MainState.Searching() {
    val preview by routing.preview.collectAsState()
    val v by settings.values.collectAsState()
    val mode = screen
    var people by remember { mutableStateOf<List<com.drivemate.app.data.Contact>>(emptyList()) }
    LaunchedEffect(readsContacts) { people = withContext(Dispatchers.IO) { app.contacts.read() } }
    SearchScreen(
        contacts = people, locate = { routing.locate(it, online) },
        onAllowContacts = if (readsContacts || app.contacts.allowed) null else ({
            askedBefore = activity.shouldShowRequestPermissionRationale(Manifest.permission.READ_CONTACTS)
            asks.askContacts.launch(Manifest.permission.READ_CONTACTS)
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

@Composable
internal fun MainState.Walking() {
    val gpsState by gps.state.collectAsState()
    val way = walkWay
    val goal = walkGoal
    if (way == null || goal == null) goHome() else com.drivemate.app.ui.WalkScreen(
        map = { m -> MapHere(m, 0.55f, FloatArray(0)) }, to = goal, way = way, estimate = gpsState.estimate,
        onLost = { walkTo(goal) },
        onThere = { if (goal.name != "Your car") settings.update { it.copy(walkTo = null) } },
        onRecentre = { app.phoneMap.recentre(); homeZoom = 17.0 }, onEnd = { goHome() },
    )
}

@Composable
internal fun MainState.Trips() {
    val v by settings.values.collectAsState()
    com.drivemate.app.ui.TripsScreen(
        app.book.all.collectAsState().value, onOpen = { openRoute(it) },
        onDropPlan = { p -> TripAlarm.cancel(activity, p); app.book.drop(p) }, onCalendar = { p -> activity.toCalendar(p) }, onDropRoute = { r -> app.book.drop(r) },
        onShare = { r -> activity.sendRoute(r) }, onGpx = { r -> activity.sendGpx(r) }, onImport = { asks.pickGpx.launch(arrayOf("*/*")) },
        keepPast = v.keepTrips, onKeepPast = { on -> settings.update { it.copy(keepTrips = on) } }, onForgetPast = { app.book.forgetPast() },
        onGo = { preview(it) }, onBack = { goHome() },
        record = remember(v.drivingRecord, forgotten) { com.drivemate.app.data.DrivingRecord.lines(app.record.read()) }, keepRecord = v.drivingRecord,
        onKeepRecord = { on -> settings.update { it.copy(drivingRecord = on) } }, onForgetRecord = { app.record.clear(); forgotten++ },
    )
}

@Composable
internal fun MainState.Replays() {
    com.drivemate.app.diagnostics.ReplayScreen(
        java.io.File(activity.filesDir, com.drivemate.app.location.TraceRecorder.DIR),
        onShare = { com.drivemate.app.ui.shareFile(activity, it, "application/json", "Share this drive") }, onBack = { screen = Screen.Settings },
    )
}

@Composable
internal fun MainState.Videos() {
    com.drivemate.app.ui.DashcamScreen(
        app.dashcam.files, onShare = { com.drivemate.app.ui.shareFile(activity, it, "video/mp4", "Share this video") }, onBack = { screen = Screen.Settings },
    )
}

@Composable
internal fun MainState.Review() {
    val all by app.reviews.all.collectAsState()
    RoadReviewScreen(
        all.filter { it.state == com.drivemate.app.data.RoadReviews.State.Waiting && (reviewOf == null || it.timeMs == reviewOf) },
        onLimit = { i, mph -> app.reviews.answer(i, mph = mph) }, onLanes = { i, l -> app.reviews.answer(i, lanes = l) }, onSaid = { i, t -> app.reviews.answer(i, said = t) },
        onNotSure = app.reviews::notSure, onDone = { goHome() },
    )
}

@Composable
internal fun MainState.Nearby() {
    val v by settings.values.collectAsState()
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

@Composable
internal fun MainState.FreeDriving(show: com.drivemate.app.ui.DriveShow) {
    val v by settings.values.collectAsState()
    val free by app.free.collectAsState()
    val f = free
    if (f == null) goHome() else androidx.compose.runtime.CompositionLocalProvider(com.drivemate.app.ui.LocalDriveShow provides show) { com.drivemate.app.ui.FreeDriveScreen(
        f.ui.collectAsState().value, map = { m, keep -> MapHere(m, if (show.north) 0.5f else 0.68f, keep) }, voiceOn = v.voice, toggleVoice = { settings.update { it.copy(voice = !it.voice) } },
        moved = app.phoneMap.moved.collectAsState().value, onRecentre = app.phoneMap::recentre,
        onMark = { app.markHere("Marked on a drive").substringBefore(".") }, onSearch = { said = ""; screen = Screen.Search }, onEnd = { app.stopFreeDrive(); goHome() },
    ) }
}

@Composable
internal fun MainState.AllSettings() {
    val gpsState by gps.state.collectAsState()
    val v by settings.values.collectAsState()
    val dataReady = dataReady()
    SettingsScreen(
        onReplay = { rare = true; settingsPart = com.drivemate.app.ui.SettingsPart.System; screen = Screen.Replay }, startAdvanced = rare, start = settingsPart, onPart = { settingsPart = it; if (it == null) rare = false },
        moving = (gpsState.estimate?.speedMps ?: 0.0) > 3.0,
        onForgetTurns = if (!v.knownRoads) null else ({ app.scope.launch(Dispatchers.IO) { app.knownTurns.forget() }; android.widget.Toast.makeText(app, "Forgotten", android.widget.Toast.LENGTH_SHORT).show() }),
        onNotices = if (remember(settingsPart) { PayLater.seen(app) }) null else ({
            activity.startActivity(android.content.Intent(android.provider.Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(android.provider.Settings.EXTRA_APP_PACKAGE, activity.packageName))
        }),
        canPlay = app.voice::available, playsAt = app.voice::actual,
        onAskWhenConnected = { name, on ->
            if (on && activity.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) { askingFor = name; asks.askNear.launch(Manifest.permission.BLUETOOTH_CONNECT) }
            else settings.update { it.copy(askWhenConnected = if (on) it.askWhenConnected + name else it.askWhenConnected - name) }
        },
        privacyCard = { PrivacySettings(activity, app, v) },
        arrivals = remember { com.drivemate.app.data.ArrivalLog.lines(app.arrivals.read()) },
        v = v, onChange = settings::update, offlineCard = { OfflineFiles() },
        mapsCard = { MapsSettings(activity, app, v, gpsState.estimate, roadHere, dataReady) { reviewOf = null; screen = Screen.Review } },
        dashcamCard = {
            com.drivemate.app.ui.DashcamCard(
                v, settings::update, refused = camRefused || (v.dashcam && !app.dashcam.allowed()),
                onTurnOn = { asks.askCamera.launch(Manifest.permission.CAMERA) }, onSound = { asks.askCamSound.launch(Manifest.permission.RECORD_AUDIO) },
                onVideos = { rare = true; settingsPart = com.drivemate.app.ui.SettingsPart.Car; screen = Screen.Dashcam },
            )
        },
        gpsCard = {
            GpsCard(gpsState, allowed) {
                asks.ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS))
            }
        },
        testTomTom = { k -> online.use.forgetRefusals(); TomTom(k).test() },
        compareLanes = { say -> online.compareLanes(app.assets.open("roadside/lane-compare.tsv").bufferedReader().use { it.readText() }, say) },
        keyUse = online.use.summary(),
        testHere = { k -> Here(k).test() },
        testHighways = { k -> com.drivemate.app.online.NationalHighways(k).test() },
        car = app.voice.car.collectAsState().value, musicAllowed = app.music.allowed(),
        quietAllowed = app.quietDrive.allowed(),
        onAllowQuiet = { runCatching { activity.startActivity(android.content.Intent(android.provider.Settings.ACTION_NOTIFICATION_POLICY_ACCESS_SETTINGS)) } },
        onAllowMusic = { runCatching { activity.startActivity(android.content.Intent(android.provider.Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) } },
        speakers = remember(settingsPart) { app.voice.speakers() },
        onTrySound = { app.voice.say("In ${Engine.spokenDistance(183.0)}, turn left onto the High Street", always = true) },
        onBack = { goHome() },
    )
}
