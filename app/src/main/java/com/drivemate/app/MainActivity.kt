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
import com.drivemate.app.location.GpsSource
import com.drivemate.app.ui.StartScreen
import com.drivemate.app.ui.theme.DriveMateTheme

class MainActivity : ComponentActivity() {
    private lateinit var gps: GpsSource

    private fun hasLocation() =
        ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        gps = GpsSource(this)
        setContent {
            var allowed by remember { mutableStateOf(hasLocation()) }
            val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
                allowed = hasLocation()
            }
            LaunchedEffect(allowed) { if (allowed) gps.start() }
            val state by gps.state.collectAsState()
            DriveMateTheme {
                StartScreen(state, allowed) {
                    ask.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
                }
            }
        }
    }

    override fun onDestroy() {
        gps.stop()
        super.onDestroy()
    }
}
