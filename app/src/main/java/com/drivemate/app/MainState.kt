package com.drivemate.app

import android.Manifest
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Engine
import com.drivemate.app.online.NearbyKind
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Which screen shows when not driving. */
internal enum class Screen { Home, Search, SetHome, SetWork, AddStop, Preview, Settings, Free, Nearby, Review, Replay, Walk, Dashcam, Trips, PickStart }

/** Where to look for fuel, parking or charging, and what first. */
internal data class NearbyAt(val kind: NearbyKind, val lat: Double, val lon: Double, val title: String)

/**
 * What the app's own window remembers while it is open, and what its buttons do with that. What is shown is in MainScreens.kt, MainPlaces.kt,
 * MainPreview.kt and MainDrive.kt; what goes on by itself in MainWatch.kt; what Android is asked for in Asks.
 */
internal class MainState(val activity: MainActivity) {
    val app = activity.application as DriveMateApp
    val gps get() = app.gps
    val routing get() = app.routing
    val voice get() = app.voice
    val mapPacks get() = app.mapPacks
    val settings get() = app.settings
    val online get() = app.online
    val feed get() = app.feed
    lateinit var asks: Asks

    var screen by mutableStateOf(Screen.Home)
    var allowed by mutableStateOf(app.hasLocation())
    var askingFor by mutableStateOf<String?>(null)
    var camRefused by mutableStateOf(false)
    /** Somebody to keep told of the trip: picked, then agreed to, and only then a first text goes. */
    var person by mutableStateOf<Pair<String, String>?>(null)
    var readsContacts by mutableStateOf(app.contacts.allowed)
    var askedBefore by mutableStateOf(false)
    /** "Where to?" said aloud on Home: into the search, for the driver to pick from. */
    var said by mutableStateOf("")
    val ear = com.drivemate.app.voice.Listener(activity) { heard -> said = heard.first(); if (screen == Screen.Home) screen = Screen.Search }
    /** Settings opens again on the page it was left from. */
    var rare by mutableStateOf(false)
    var settingsPart by mutableStateOf<com.drivemate.app.ui.SettingsPart?>(null)
    var startError by mutableStateOf<String?>(null)
    var nearbyAt by mutableStateOf<NearbyAt?>(null)
    var nowMs by mutableStateOf(System.currentTimeMillis())
    /** Home: the road the car is on, how long to the usual places, and which of them comes first about now. */
    var roadHere by mutableStateOf("")
    var times by mutableStateOf<Map<SavedPlace, com.drivemate.app.ui.TripTime>>(emptyMap())
    var usual by mutableStateOf<SavedPlace?>(null)
    var homeZoom by mutableStateOf(15.8)
    /** On foot: where to, and the way there once it is found. */
    var walkGoal by mutableStateOf<SavedPlace?>(null)
    var walkWay by mutableStateOf<com.drivemate.app.engine.WalkPaths.Way?>(null)
    /** The place asked for, and where it was planned from: planned when there is a position, and again when a better one is somewhere else. */
    var wanted by mutableStateOf<SavedPlace?>(null)
    var plannedFrom by mutableStateOf<com.drivemate.app.engine.GpsFilter.Estimate?>(null)
    var stops by mutableStateOf<List<SavedPlace>>(emptyList())
    /** Where the route starts, when that is not where the car is: for looking, and for drives that are planned. */
    var fromPlace by mutableStateOf<SavedPlace?>(null)
    /** The charging stops that were put on the way, while they are still the stops. */
    var charge by mutableStateOf<com.drivemate.app.engine.Charging.Plan?>(null)
    /** What the preview's cards leave free: top, bottom and left. */
    var room by mutableStateOf(Triple(0.14f, 0.4f, 0f))
    var reviewOf by mutableStateOf<Long?>(null)
    var forgotten by mutableStateOf(0)
    /** Fuel, parking and the like on Home's map. */
    val round = com.drivemate.app.map.PlacesRound(app.phoneMap, routing::nearby, app::fuelPence)

    fun startTexts() {
        val p = person ?: return
        person = null
        val u = routing.drive.value?.ui?.value ?: return
        val s = u.state?.takeIf { !it.arrived } ?: return
        app.texts.start(p.first.ifBlank { p.second }, p.second, System.currentTimeMillis() + ((s.remainingS + (u.trafficDelayS ?: 0.0)) * 1000).toLong())
    }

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
                runCatching { activity.startActivity(android.content.Intent(android.content.Intent.ACTION_VIEW, android.net.Uri.parse("geo:${p.lat},${p.lon}?q=${p.lat},${p.lon}(${android.net.Uri.encode(p.name)})"))) }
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
}

/** What Android is asked for: it shows its own window, and the answer comes back here. */
internal class Asks(
    val ask: ActivityResultLauncher<Array<String>>,
    val askMic: ActivityResultLauncher<String>,
    val askNear: ActivityResultLauncher<String>,
    val askCamera: ActivityResultLauncher<String>,
    val askCamSound: ActivityResultLauncher<String>,
    val askTexts: ActivityResultLauncher<String>,
    val pickPerson: ActivityResultLauncher<android.content.Intent>,
    val pickGpx: ActivityResultLauncher<Array<String>>,
    val askContacts: ActivityResultLauncher<String>,
    val askEar: ActivityResultLauncher<String>,
)

@Composable
internal fun MainState.rememberAsks(): Asks {
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        allowed = app.hasLocation()
    }
    val askMic = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> if (ok) app.control.tap() }
    val askNear = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> askingFor?.let { car -> if (ok) settings.update { it.copy(askWhenConnected = it.askWhenConnected + car) } }; askingFor = null }
    val askCamera = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> camRefused = !ok; if (ok) settings.update { it.copy(dashcam = true) } }
    val askCamSound = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> camRefused = !ok; if (ok) settings.update { it.copy(dashcamSound = true) } }
    val askTexts = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
        if (ok) startTexts() else {
            person = null
            android.widget.Toast.makeText(activity, "Android did not allow texts. For an app that was not installed from a store: Settings, Apps, DriveMate, the three dots, Allow restricted settings. Then try again.", android.widget.Toast.LENGTH_LONG).show()
        }
    }
    val pickPerson = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { r -> person = r.data?.data?.let(activity::personAt) }
    val pickGpx = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> uri?.let(activity::readGpx) }
    // The phone's contacts, for search. Refused for good, Android no longer asks: then its own settings page is the only way.
    val askContacts = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
        readsContacts = ok
        if (!ok && !askedBefore && !activity.shouldShowRequestPermissionRationale(Manifest.permission.READ_CONTACTS))
            activity.startActivity(android.content.Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, android.net.Uri.fromParts("package", activity.packageName, null)))
    }
    val askEar = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> if (ok) ear.listen() }
    return Asks(ask, askMic, askNear, askCamera, askCamSound, askTexts, pickPerson, pickGpx, askContacts, askEar)
}
