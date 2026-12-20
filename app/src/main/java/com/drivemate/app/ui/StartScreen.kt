package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Engine
import com.drivemate.app.location.GpsSource
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.RoadSign

/**
 * Test screen: proves the app, theme, C++ engine and DriveMate's own GPS
 * filter work on the phone. Replaced by the Home screen in step 6.
 */
@Composable
fun StartScreen(
    gps: GpsSource.State,
    hasLocationPermission: Boolean,
    onAllowLocation: () -> Unit,
    map: @Composable (Modifier) -> Unit,
    routing: @Composable () -> Unit,
    maps: @Composable () -> Unit,
) {
    val c = LocalDmColors.current
    val sample = Engine.displayDistance(274.0)
    Column(
        modifier = Modifier
            .fillMaxSize()
            .background(c.ground)
            .safeDrawingPadding()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        // A sample turn card in the design's style, with the distance from the engine.
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(c.brand, RoundedCornerShape(22.dp))
                .padding(18.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            Row(verticalAlignment = Alignment.Bottom) {
                Text(sample.value, color = c.onBrand, fontSize = 56.sp, fontWeight = FontWeight.Bold)
                Text(" ${sample.unit}", color = c.onBrand, fontSize = 28.sp, fontWeight = FontWeight.SemiBold)
            }
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Box(
                    Modifier
                        .background(RoadSign.primaryGreen, RoundedCornerShape(5.dp))
                        .border(2.dp, c.onBrand, RoundedCornerShape(5.dp))
                        .padding(horizontal = 7.dp, vertical = 1.dp),
                ) {
                    Text("A38", color = RoadSign.primaryYellow, fontSize = 19.sp, fontWeight = FontWeight.Bold)
                }
                Text("Bedminster Parade", color = c.onBrand, fontSize = 19.sp, fontWeight = FontWeight.SemiBold)
            }
        }
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .background(c.surface, RoundedCornerShape(16.dp))
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Text("DriveMate rebuild", color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold)
            Text("Engine ${Engine.version} running offline", color = c.ok, fontSize = 15.sp)
            Text("Voice check: \"In ${Engine.spokenDistance(800.0)}\"", color = c.textMuted, fontSize = 15.sp)
        }
        // The map, following the car (DriveMate's own renderer, offline).
        Box(Modifier.fillMaxWidth().height(340.dp).clip(RoundedCornerShape(16.dp))) { map(Modifier.fillMaxSize()) }
        GpsCard(gps, hasLocationPermission, onAllowLocation)
        routing()
        maps()
    }
}
