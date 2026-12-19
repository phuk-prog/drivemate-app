package com.drivemate.app

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.ui.Modifier
import com.drivemate.app.map.MapPacks
import com.drivemate.app.map.MapSurface
import com.drivemate.app.ui.theme.DriveMateTheme

/** Map-only fixture screen for emulator checks. It never starts navigation or consumes the phone's location. */
class MapCheckActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val packs=MapPacks(this)
        // A short line for checking route layering and perspective, not a routable journey.
        val displayLine=doubleArrayOf(51.4491,-2.5813,51.4491,-2.5820,51.4496,-2.5820,51.4496,-2.5840)
        setContent {
            DriveMateTheme {
                MapSurface(packs,51.4491,-2.5813,270.0,displayLine,true,Modifier.fillMaxSize())
            }
        }
    }
}
