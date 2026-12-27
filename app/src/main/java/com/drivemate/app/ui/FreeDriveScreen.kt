package com.drivemate.app.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.routing.FreeDriveController
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.RoadSign
import kotlinx.coroutines.delay

/** Driving with no destination: the road, the speed and its limit, the next camera on this road. No route, no turns and no arrival time, as there is nowhere to arrive. */
@Composable
fun FreeDriveScreen(
    ui: FreeDriveController.Ui, map: @Composable (Modifier, FloatArray) -> Unit, voiceOn: Boolean, toggleVoice: () -> Unit,
    moved: Boolean, onRecentre: () -> Unit, /** One tap keeps this place for later; what was done, in words. */ onMark: () -> String, onSearch: () -> Unit, onEnd: () -> Unit,
) {
    val c = LocalDmColors.current
    val s = ui.state
    val boxes = remember { mutableStateMapOf<String, Rect>() }
    fun Modifier.covers(key: String) = onGloballyPositioned { boxes[key] = it.boundsInRoot() }
    var said by remember { mutableStateOf("") }
    LaunchedEffect(said) { if (said.isNotEmpty()) { delay(4_000); said = "" } }
    BackHandler(onBack = onEnd)
    LightBarIcons()
    Box(Modifier.fillMaxSize().background(c.ground)) {
        map(Modifier.fillMaxSize(), boxes.values.flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray())
        Column(Modifier.fillMaxSize().safeDrawingPadding().padding(12.dp)) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row(
                        Modifier.widthIn(max = 480.dp).fillMaxWidth().covers("road").background(c.brand, RoundedCornerShape(20.dp)).heightIn(min = 64.dp).padding(horizontal = 16.dp, vertical = 12.dp),
                        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
                    ) {
                        RoadChip(s.ref, s.refStyle)
                        Text(when { s.road.isNotBlank() -> s.road; s.ref.isNotBlank() -> "No destination"; s.sure -> "A road with no name"; else -> "No destination" },
                            color = c.onBrand, fontSize = 20.sp, fontWeight = FontWeight.Bold, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    }
                    val line = when {
                        ui.gpsOff -> "Location is off: turn it on"
                        ui.gpsDenied -> "Location permission is off: allow it in Settings"
                        ui.track.words.isNotEmpty() -> ui.track.words
                        said.isNotEmpty() -> said
                        else -> ""
                    }
                    if (line.isNotEmpty()) Text(line, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.covers("line").background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 8.dp))
                    // What the map says to look out for on this road: one at a time, the weightiest first.
                    val quiet = LocalDriveShow.current.quiet
                    val school = com.drivemate.app.data.schoolTime(java.time.LocalDateTime.now())
                    val spot = com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = false) ?: com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = true)
                    if (spot != null && s.sure) WarningPill(spotWarning(spot), Modifier.covers("warning"))
                }
                Column(Modifier.covers("tools"), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    RoundButton(if (voiceOn) Glyph.Sound else Glyph.Muted, if (voiceOn) "Mute" else "Unmute", onClick = toggleVoice)
                    RoundButton(Glyph.Pin, "Mark this place") { said = onMark() }
                    if (moved) RoundButton(Glyph.Recentre, "Back to where I am", onClick = onRecentre)
                }
            }
            Box(Modifier.weight(1f))
            Row(verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                val show = LocalDriveShow.current
                if (show.speed || show.limit) Row(
                    Modifier.covers("speed").heightIn(min = 72.dp).background(if (ui.overLimit) RoadSign.limitRing else c.surface, RoundedCornerShape(50)).padding(start = 18.dp, end = 10.dp, top = 6.dp, bottom = 6.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    val ink = if (ui.overLimit) Color.White else c.text
                    if (show.speed) Column(horizontalAlignment = Alignment.CenterHorizontally) {
                        Text("${ui.speedMph}", color = ink, fontSize = 34.sp, lineHeight = 36.sp, fontWeight = FontWeight.Bold)
                        Text("mph", color = ink, fontSize = 13.sp, lineHeight = 14.sp)
                    }
                    if (show.limit) LimitOrNone(s.limitMph, 50)
                }
                if (s.nextCameraM >= 0) Column(Modifier.covers("camera").background(c.trafficSlow, RoundedCornerShape(20.dp)).padding(horizontal = 16.dp, vertical = 10.dp)) {
                    Text(if (s.averageCameras) "Average speed cameras" else "Speed camera", color = Color(0xFF0B1B33), fontSize = 16.sp, fontWeight = FontWeight.Bold)
                    Text(distanceText(s.nextCameraM), color = Color(0xFF0B1B33), fontSize = 20.sp, fontWeight = FontWeight.Bold)
                }
            }
            Row(Modifier.padding(top = 10.dp).widthIn(max = 480.dp).fillMaxWidth().covers("bar"), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Button(onClick = onSearch, modifier = Modifier.weight(1f).heightIn(min = 56.dp), colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) { Text("Where to?", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                Button(onClick = onEnd, modifier = Modifier.weight(1f).heightIn(min = 56.dp), colors = ButtonDefaults.buttonColors(containerColor = c.danger, contentColor = Color.White)) { Text("End", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            }
        }
    }
}
