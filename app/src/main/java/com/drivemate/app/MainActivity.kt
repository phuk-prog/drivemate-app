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
import com.drivemate.app.data.Settings
import com.drivemate.app.location.GpsSource
import com.drivemate.app.map.DriveMap
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.MapPacks
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.DriveScreen
import com.drivemate.app.ui.GpsCard
import com.drivemate.app.ui.HomeScreen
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
    private lateinit var gps: GpsSource
    private lateinit var routing: RoutingController
    private lateinit var voice: Voice
    private lateinit var map: MapEngine
    private lateinit var mapPacks: MapPacks
    private lateinit var settings: Settings
    private lateinit var online: Online

    /** Which screen shows when not driving. */
    private enum class Screen { Home, Search, SetHome, SetWork, Preview, Settings, Nearby }

    /** Where to look for fuel, parking or charging, and what first. */
    private data class NearbyAt(val kind: NearbyKind, val lat: Double, val lon: Double, val title: String)

    private fun hasLocation() =
        ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        gps = GpsSource(this)
        settings = Settings(this)
        online = Online({ settings.values.value.tomtomKey }, { settings.values.value.hereKey })
        routing = RoutingController(this, lifecycleScope, online)
        voice = Voice(this)
        map = MapEngine(this)
        mapPacks = MapPacks(this, lifecycleScope) { reloadMaps() }
        reloadMaps()
        lifecycleScope.launch { settings.values.collect { voice.muted = !it.voice } }
        // Every GPS estimate (fix or prediction) goes to the drive, if there is one, and to the map.
        lifecycleScope.launch {
            gps.state.collect { st ->
                val e = st.estimate ?: return@collect
                val d = routing.drive.value
                if (d != null) {
                    d.onEstimate(e, System.currentTimeMillis())
                    val n = d.ui.value.state
                    if (n != null && n.onRoute) {
                        // The step to do next, unless it is just "carry on" or the arrival.
                        val step = d.ui.value.steps.getOrNull(n.stepIndex)
                        val turnAt = step?.takeIf {
                            it.type != com.drivemate.app.engine.Navigation.Maneuver.Depart &&
                                it.type != com.drivemate.app.engine.Navigation.Maneuver.Continue &&
                                it.type != com.drivemate.app.engine.Navigation.Maneuver.Arrive
                        }?.atM ?: -1.0
                        map.updateCar(e.tSeconds, n.snappedLat, n.snappedLon, e.speedMps, e.headingDeg, true, n.alongM, turnAt)
                        return@collect
                    }
                }
                map.updateCar(e.tSeconds, e.lat, e.lon, e.speedMps, e.headingDeg, false, 0.0)
            }
        }
        setContent {
            var allowed by remember { mutableStateOf(hasLocation()) }
            val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
                allowed = hasLocation()
            }
            LaunchedEffect(allowed) { if (allowed) gps.start() }
            val gpsState by gps.state.collectAsState()
            val coreState by routing.core.state.collectAsState()
            val searchState by routing.searchData.state.collectAsState()
            val preview by routing.preview.collectAsState()
            val drive by routing.drive.collectAsState()
            val v by settings.values.collectAsState()
            var screen by remember { mutableStateOf(Screen.Home) }
            var startError by remember { mutableStateOf<String?>(null) }
            var nearbyAt by remember { mutableStateOf<NearbyAt?>(null) }
            val dataReady = coreState is com.drivemate.app.routing.CoreDownloader.State.Ready &&
                searchState is com.drivemate.app.search.SearchData.State.Ready

            fun goHome() {
                routing.closePreview()
                map.setRoute(null)
                map.setAlternatives(null)
                map.follow()
                startError = null
                screen = Screen.Home
            }

            fun preview(p: SavedPlace) {
                val e = gps.state.value.estimate
                startError = null
                screen = Screen.Preview
                if (e == null) {
                    routing.closePreview()
                    startError = "Waiting for your position"
                    return
                }
                routing.showPreview(p, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, v.avoid)
            }

            // The preview's routes on the map: the selected one blue, the others grey, all in view.
            LaunchedEffect(preview?.plan, preview?.selected) {
                val p = preview ?: return@LaunchedEffect
                val plan = p.plan ?: return@LaunchedEffect
                val sel = plan.options.getOrNull(p.selected) ?: return@LaunchedEffect
                map.setRoute(sel.points)
                map.setAlternatives(plan.options.filter { it.index != p.selected }.map { it.points })
                map.showRoutes(plan.options.map { it.points }, topFrac = 0.14f, bottomFrac = 0.52f)
            }
            LaunchedEffect(preview?.plan, preview?.selected, preview?.traffic) {
                val p = preview ?: return@LaunchedEffect
                val sel = p.plan?.options?.getOrNull(p.selected) ?: return@LaunchedEffect
                val t = p.traffic[p.selected]
                map.setTraffic(if (t != null) TrafficLayer.lay(sel.points, t) else DoubleArray(0))
            }
            // Live traffic while driving (online, with a TomTom key): every 3 minutes, and soon after a new route.
            LaunchedEffect(drive) {
                val d = drive ?: return@LaunchedEffect
                var lastRoute: DoubleArray? = null
                var lastFetch = 0L
                while (true) {
                    val pts = d.routePoints()
                    val now = android.os.SystemClock.elapsedRealtime()
                    val newRoute = lastRoute == null || !pts.contentEquals(lastRoute)
                    if (online.canTraffic && (newRoute || now - lastFetch > 180_000)) {
                        lastRoute = pts
                        lastFetch = now
                        val rest = restOfRoute(pts, d.alongM())
                        val t = if (rest.size >= 4) withContext(Dispatchers.IO) { online.traffic(rest) } else null
                        if (t != null && routing.drive.value === d && pts.contentEquals(d.routePoints())) {
                            map.setTraffic(TrafficLayer.lay(pts, t))
                            d.setTrafficDelay(t.delayS)
                        }
                    }
                    kotlinx.coroutines.delay(15_000)
                }
            }

            DriveMateTheme(choice = v.theme) {
                val night = LocalDmColors.current == NightBlue
                val mapView: @Composable (Modifier, Float) -> Unit = { m, cy -> DriveMap(map, night = night, centerY = cy, modifier = m) }
                val offline: @Composable () -> Unit = { OfflineDataCard(coreState, searchState, routing.core.onWifi(), routing::download) }
                val d = drive
                if (d != null) {
                    val ui by d.ui.collectAsState()
                    DriveScreen(
                        ui, d.destinationName, System.currentTimeMillis(), map,
                        onEnd = {
                            routing.endDrive()
                            goHome()
                        },
                        onParking = {
                            routing.endDrive()
                            goHome()
                            nearbyAt = NearbyAt(NearbyKind.Parking, ui.toLat, ui.toLon, "Near ${d.destinationName}")
                            screen = Screen.Nearby
                        },
                    )
                    return@DriveMateTheme
                }
                BackHandler(enabled = screen != Screen.Home) { goHome() }
                when (screen) {
                    Screen.Home -> HomeScreen(
                        map = { m -> mapView(m, 0.62f) },
                        home = v.home, work = v.work, recents = v.recents, estimate = gpsState.estimate,
                        hasLocation = allowed, dataReady = dataReady, offlineCard = offline,
                        onAllowLocation = {
                            ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
                        },
                        onSearch = { screen = Screen.Search },
                        onSetHome = { screen = Screen.SetHome },
                        onSetWork = { screen = Screen.SetWork },
                        onGo = ::preview,
                        onSettings = { screen = Screen.Settings },
                        onNearby = { k ->
                            gpsState.estimate?.let { e ->
                                nearbyAt = NearbyAt(k, e.lat, e.lon, "Near you")
                                screen = Screen.Nearby
                            }
                        },
                    )
                    Screen.Search, Screen.SetHome, Screen.SetWork -> {
                        val mode = screen
                        SearchScreen(
                            title = when (mode) { Screen.SetHome -> "Search for your home"; Screen.SetWork -> "Search for work"; else -> "Where to?" },
                            recents = v.recents,
                            online = if (online.canSearch) { q ->
                                val e = gps.state.value.estimate
                                online.search(q, e?.lat, e?.lon)
                            } else null,
                            search = { q ->
                                val e = gps.state.value.estimate
                                routing.search(q, e?.lat, e?.lon)
                            },
                            onBack = { goHome() },
                            onPick = { p ->
                                when (mode) {
                                    Screen.SetHome -> { settings.update { it.copy(home = p) }; goHome() }
                                    Screen.SetWork -> { settings.update { it.copy(work = p) }; goHome() }
                                    else -> preview(p)
                                }
                            },
                        )
                    }
                    Screen.Preview -> {
                        val p = preview
                        PreviewScreen(
                            map = { m -> mapView(m, 0.5f) },
                            preview = p ?: RoutingController.Preview(SavedPlace("", "", 0.0, 0.0), planning = false, error = startError),
                            startError = startError,
                            onSelect = routing::select,
                            onGo = {
                                val to = p?.to
                                startError = routing.startDrive(voice, v.avoid) { pts -> map.setRoute(pts) }
                                if (startError == null) {
                                    to?.let(settings::addRecent)
                                    map.setAlternatives(null)
                                    map.follow()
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
                        v = v, onChange = settings::update, offlineCard = offline,
                        mapsCard = {
                            val packs by mapPacks.ui.collectAsState()
                            val e = gpsState.estimate
                            MapsCard(packs, e?.lat, e?.lon, onRefresh = mapPacks::refresh, onDownload = mapPacks::download, onDelete = mapPacks::delete)
                        },
                        gpsCard = {
                            GpsCard(gpsState, allowed) {
                                ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
                            }
                        },
                        testTomTom = { k -> TomTom(k).test() },
                        testHere = { k -> Here(k).test() },
                        onBack = { goHome() },
                    )
                }
            }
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

    private fun reloadMaps() {
        lifecycleScope.launch(Dispatchers.IO) {
            map.loadFiles(mapPacks.installedFiles()).forEach { android.util.Log.w("DriveMate", "Map file: $it") }
        }
    }

    override fun onDestroy() {
        gps.stop()
        routing.close()
        voice.close()
        map.close()
        super.onDestroy()
    }
}
