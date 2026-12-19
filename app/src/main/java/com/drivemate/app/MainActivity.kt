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
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.DriveScreen
import com.drivemate.app.ui.RoutingCard
import com.drivemate.app.voice.Voice
import kotlinx.coroutines.launch
import com.drivemate.app.location.GpsSource
import com.drivemate.app.ui.StartScreen
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.map.MapPacks
import com.drivemate.app.map.MapSurface
import com.drivemate.app.ui.MapsCard
import androidx.compose.ui.Modifier
import androidx.compose.foundation.layout.fillMaxSize

class MainActivity : ComponentActivity() {
    private lateinit var gps: GpsSource
    private lateinit var routing: RoutingController
    private lateinit var voice: Voice
    private lateinit var maps: MapPacks

    private fun hasLocation() =
        ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        gps = GpsSource(this)
        routing = RoutingController(this, lifecycleScope)
        voice = Voice(this)
        maps = MapPacks(this)
        // Every GPS estimate (fix or prediction) goes to the drive, if there is one.
        lifecycleScope.launch {
            gps.state.collect { st -> st.estimate?.let { e -> routing.drive.value?.onEstimate(e, System.currentTimeMillis()) } }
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
                    DriveScreen(ui, d.destinationName, System.currentTimeMillis(),
                        map = { MapSurface(maps,ui.lat,ui.lon,ui.heading,ui.route,true,Modifier.fillMaxSize()) },
                        onEnd = { routing.endDrive() })
                    return@DriveMateTheme
                }
                StartScreen(
                    state, allowed,
                    onAllowLocation = {
                        ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
                    },
                    routing = {
                        val e = state.estimate
                        RoutingCard(
                            core, planned, routing.testPlaces, onDownload = routing::download,
                            onPlan = { place -> routing.plan(place, e?.lat, e?.lon, e?.headingDeg?.takeIf { e.speedMps > 3.0 }) },
                            canDrive = e != null && !e.coasting,
                            driveError = driveError,
                            onDrive = { place ->
                                if (e != null) driveError = routing.startDrive(place, e.lat, e.lon, e.headingDeg.takeIf { e.speedMps > 3.0 }, voice)
                            },
                        )
                        MapsCard(maps,e?.lat,e?.lon)
                    },
                )
            }
        }
    }

    override fun onDestroy() {
        gps.stop()
        routing.close()
        voice.close()
        super.onDestroy()
    }
}
