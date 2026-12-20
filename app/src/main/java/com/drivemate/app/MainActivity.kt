package com.drivemate.app

import android.Manifest
import android.content.pm.PackageManager
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.drivemate.app.map.DriveMap
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.MapPacks
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.MapsCard
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.NightBlue
import kotlinx.coroutines.Dispatchers
import com.drivemate.app.ui.DriveScreen
import com.drivemate.app.ui.RoutingCard
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.launch
import com.drivemate.app.location.GpsSource
import com.drivemate.app.ui.StartScreen
import com.drivemate.app.ui.theme.DriveMateTheme

class MainActivity : ComponentActivity() {
    private lateinit var gps: GpsSource
    private lateinit var routing: RoutingController
    private lateinit var voice: Voice
    private lateinit var map: MapEngine
    private lateinit var mapPacks: MapPacks

    private fun hasLocation() =
        ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        gps = GpsSource(this)
        routing = RoutingController(this, lifecycleScope)
        voice = Voice(this)
        map = MapEngine(this)
        mapPacks = MapPacks(this, lifecycleScope) { reloadMaps() }
        reloadMaps()
        // Every GPS estimate (fix or prediction) goes to the drive, if there is one, and to the map.
        lifecycleScope.launch {
            gps.state.collect { st ->
                val e = st.estimate ?: return@collect
                val d = routing.drive.value
                if (d != null) {
                    d.onEstimate(e, System.currentTimeMillis())
                    val n = d.ui.value.state
                    if (n != null && n.onRoute) {
                        map.updateCar(e.tSeconds, n.snappedLat, n.snappedLon, e.speedMps, e.headingDeg, true, n.alongM)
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
            val state by gps.state.collectAsState()
            val core by routing.downloader.state.collectAsState()
            val planned by routing.planned.collectAsState()
            val drive by routing.drive.collectAsState()
            var driveError by remember { mutableStateOf<String?>(null) }
            DriveMateTheme {
                val d = drive
                if (d != null) {
                    val ui by d.ui.collectAsState()
                    DriveScreen(ui, d.destinationName, System.currentTimeMillis(), map) {
                        routing.endDrive()
                        map.setRoute(null)
                    }
                    return@DriveMateTheme
                }
                StartScreen(
                    state, allowed,
                    onAllowLocation = {
                        ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
                    },
                    map = { m -> DriveMap(map, night = LocalDmColors.current == NightBlue, centerY = 0.6f, modifier = m) },
                    routing = {
                        val e = state.estimate
                        RoutingCard(
                            core, planned, routing.testPlaces, onDownload = routing::download,
                            onPlan = { place -> routing.plan(place, e?.lat, e?.lon, e?.headingDeg?.takeIf { e.speedMps > 3.0 }) },
                            canDrive = e != null && !e.coasting,
                            driveError = driveError,
                            onDrive = { place ->
                                if (e != null) {
                                    driveError = routing.startDrive(place, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, voice) { pts ->
                                        map.setRoute(pts)
                                    }
                                }
                            },
                        )
                    },
                    maps = {
                        val packs by mapPacks.ui.collectAsState()
                        val e = state.estimate
                        MapsCard(
                            packs, e?.lat, e?.lon, onRefresh = mapPacks::refresh,
                            onDownload = mapPacks::download, onDelete = mapPacks::delete,
                        )
                    },
                )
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
