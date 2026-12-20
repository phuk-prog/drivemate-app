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
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private lateinit var gps: GpsSource
    private lateinit var routing: RoutingController
    private lateinit var voice: Voice
    private lateinit var map: MapEngine
    private lateinit var mapPacks: MapPacks
    private lateinit var settings: Settings

    /** Which screen shows when not driving. */
    private enum class Screen { Home, Search, SetHome, SetWork, Preview, Settings }

    private fun hasLocation() =
        ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        gps = GpsSource(this)
        routing = RoutingController(this, lifecycleScope)
        voice = Voice(this)
        settings = Settings(this)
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

            DriveMateTheme(choice = v.theme) {
                val night = LocalDmColors.current == NightBlue
                val mapView: @Composable (Modifier, Float) -> Unit = { m, cy -> DriveMap(map, night = night, centerY = cy, modifier = m) }
                val offline: @Composable () -> Unit = { OfflineDataCard(coreState, searchState, routing.core.onWifi(), routing::download) }
                val d = drive
                if (d != null) {
                    val ui by d.ui.collectAsState()
                    DriveScreen(ui, d.destinationName, System.currentTimeMillis(), map) {
                        routing.endDrive()
                        goHome()
                    }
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
                    )
                    Screen.Search, Screen.SetHome, Screen.SetWork -> {
                        val mode = screen
                        SearchScreen(
                            title = when (mode) { Screen.SetHome -> "Search for your home"; Screen.SetWork -> "Search for work"; else -> "Where to?" },
                            recents = v.recents,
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
                        onBack = { goHome() },
                    )
                }
            }
        }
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
