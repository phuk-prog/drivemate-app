package com.drivemate.app.ui

import android.app.Activity
import android.view.WindowManager
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.Brand
import kotlinx.coroutines.delay

/**
 * The speed, its limit and the next turn, and nothing else, on black: to read at a glance, or lying on the dashboard at night so that the
 * windscreen shows it ([mirrored]: the other way round, so that it reads right in the glass). A tap brings its few buttons.
 */
@Composable
fun HudScreen(ui: DriveController.Ui, mirrored: Boolean, onMirror: (Boolean) -> Unit, onClose: () -> Unit) {
    var buttons by remember { mutableStateOf(true) }
    var bright by remember { mutableStateOf(true) }
    BackHandler(onBack = onClose)
    LightBarIcons()
    LaunchedEffect(buttons) { if (buttons) { delay(5_000); buttons = false } }
    val window = (LocalContext.current as? Activity)?.window
    DisposableEffect(window, bright) {
        fun set(v: Float) { window?.attributes = window.attributes.apply { screenBrightness = v } }
        set(if (bright) WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_FULL else 0.35f)
        onDispose { set(WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE) }
    }
    Box(Modifier.fillMaxSize().background(Color.Black).clickable { buttons = true }.safeDrawingPadding().semantics { contentDescription = "Head-up display" }) {
        BoxWithConstraints(Modifier.fillMaxSize().graphicsLayer { scaleY = if (mirrored) -1f else 1f }) {
            val s = ui.state
            val step = s?.steps(ui)
            val lost = ui.gpsLost || ui.gpsOff || ui.gpsDenied
            val speed: @Composable () -> Unit = {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(18.dp)) {
                    // Without a position no old speed or limit is shown as if it were true now.
                    Text(if (lost) "–" else "${ui.speedMph}", color = if (ui.overLimit && !lost) Color(0xFFFF6B5E) else Color.White, fontSize = 110.sp, lineHeight = 112.sp, fontWeight = FontWeight.Bold)
                    if (!lost && s != null && s.speedLimitMph > 0) LimitSign(s.speedLimitMph, 84)
                }
            }
            val turn: @Composable () -> Unit = {
                if (s != null && step != null) Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    ManeuverIcon(step.type, step.turnDeg, Brand.CyanGlow, 150.dp, step.text, step.ringArmsDeg, step.ringExitDeg, before = maxOf(0, s.turnNumber - 1))
                    Text(turnDistanceText(s.toReadyM), color = Brand.CyanGlow, fontSize = 58.sp, lineHeight = 62.sp, fontWeight = FontWeight.Bold)
                } else Text(when { s?.arrived == true -> "Arrived"; s?.offRoute == true -> "New route…"; s?.turnRound == true -> "Turn round"; else -> "" }, color = Brand.CyanGlow, fontSize = 44.sp, fontWeight = FontWeight.Bold)
            }
            if (maxWidth > maxHeight) Row(Modifier.fillMaxSize().padding(16.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.SpaceEvenly) { speed(); turn() }
            else Column(Modifier.fillMaxSize().padding(16.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.SpaceEvenly) { turn(); speed() }
        }
        if (buttons) Row(Modifier.align(Alignment.BottomCenter).widthIn(max = 520.dp).fillMaxWidth().padding(12.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Key(if (mirrored) "Not mirrored" else "Mirrored", Modifier.weight(1f)) { onMirror(!mirrored) }
            Key(if (bright) "Dimmer" else "Brighter", Modifier.weight(1f)) { bright = !bright }
            Key("Map", Modifier.weight(1f), onClose)
        }
    }
}

private fun Navigation.State.steps(ui: DriveController.Ui): Navigation.Step? =
    if (arrived || offRoute || turnRound) null else ui.steps.getOrNull(stepIndex)

@Composable
private fun Key(label: String, modifier: Modifier, onClick: () -> Unit) = Box(
    modifier.heightIn(min = 56.dp).clip(RoundedCornerShape(16.dp)).background(Brand.Sapphire).clickable(onClick = onClick), contentAlignment = Alignment.Center,
) { Text(label, color = Color.White, fontSize = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 1) }
