package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.material3.Text
import com.drivemate.app.engine.Search
import kotlinx.coroutines.delay
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.RoadSign

/** North on the map as it lies: the red half points to it. */
@Composable
internal fun Compass(headingDeg: Double, modifier: Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(
        modifier.size(52.dp).clip(CircleShape).background(c.surface).border(1.5.dp, c.surfaceLine, CircleShape)
            .clickable(onClick = onClick).semantics { contentDescription = "Compass" },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.size(30.dp).rotate(-headingDeg.toFloat())) {
            val w = size.width
            fun half(tip: Float) = Path().apply { moveTo(w / 2, tip); lineTo(w * 0.68f, w / 2); lineTo(w * 0.32f, w / 2); close() }
            drawPath(half(0f), RoadSign.limitRing)
            drawPath(half(w), c.textMuted)
        }
    }
}

@Composable
internal fun MapButton(g: Glyph, description: String, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(
        Modifier.size(52.dp).clip(CircleShape).background(c.surface).border(1.5.dp, c.surfaceLine, CircleShape)
            .clickable(onClick = onClick).semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, c.text, 27.dp) }
}

/** A finger finds this without a look. */
internal val KEY = 76.dp

/**
 * The calm screen's one button. A tap opens the few things worth doing on the way, large and with their names; they go again after one is
 * pressed, or by themselves.
 */
@Composable
internal fun MoreKeys(
    modifier: Modifier, voiceOn: Boolean, alertsOnly: Boolean?, toggleVoice: () -> Unit, mic: Mic?, overview: Boolean, toggleOverview: () -> Unit,
    onReport: () -> Unit, onSearch: () -> Unit, dashcam: Dashcam?, /** Keeps the last two minutes. */ wrong: (() -> Unit)?, mapWay: () -> Unit,
) {
    val c = LocalDmColors.current
    var open by remember { mutableStateOf(false) }
    var touched by remember { mutableStateOf(0) }
    LaunchedEffect(open, touched) { if (open) { delay(8000); open = false } }
    @Composable fun key(g: Glyph, name: String, says: String = name, stays: Boolean = false, onClick: () -> Unit) = Column(
        Modifier.size(KEY).clip(RoundedCornerShape(20.dp)).background(c.surface).border(1.5.dp, c.surfaceLine, RoundedCornerShape(20.dp))
            .clickable { if (stays) touched++ else open = false; onClick() }.semantics { contentDescription = says },
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center,
    ) {
        GlyphIcon(g, c.text, 30.dp)
        Text(name, color = c.text, fontSize = 13.sp, lineHeight = 15.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
    if (!open) Box(modifier) {
        // Looking at the whole way: the same button brings the car back.
        if (overview) key(Glyph.Recentre, "Back", "Recentre") { toggleOverview() }
        else Box(
            Modifier.size(KEY).clip(CircleShape).background(c.surface).border(2.dp, c.surfaceLine, CircleShape).clickable { open = true }.semantics { contentDescription = "More" },
            contentAlignment = Alignment.Center,
        ) { GlyphIcon(if (!voiceOn) Glyph.Muted else Glyph.Plus, c.text, 34.dp) }
    } else FlowRow(modifier.widthIn(max = KEY * 3 + 16.dp), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        key(if (!voiceOn) Glyph.Muted else if (alertsOnly == true) Glyph.Alert else Glyph.Sound, if (!voiceOn) "Muted" else if (alertsOnly == true) "Warnings" else "Voice",
            if (!voiceOn) "Nothing is said. Tap for all directions" else if (alertsOnly == true) "Only warnings are said. Tap to mute" else "Directions are said. Tap to say less", stays = true, onClick = toggleVoice)
        key(Glyph.Route, "Overview") { toggleOverview() }
        key(Glyph.Alert, "Report", "Report something here", onClick = onReport)
        if (wrong != null) key(Glyph.Close, "Wrong", "That direction was wrong. Keep the last two minutes", onClick = wrong)
        key(Glyph.Search, "Add stop", "Add a stop", onClick = onSearch)
        if (mic != null) key(Glyph.Mic, "Talk", "Talk to DriveMate", onClick = mic.tap)
        key(Glyph.Layers, "Map view", "Turn or tilt the map", stays = true, onClick = mapWay)
        if (dashcam != null) key(Glyph.Film, "Keep film", "Keep the last minutes of video", onClick = dashcam.keep)
        key(Glyph.Back, "Close") {}
    }
}

/** Keeps the last minutes of video. The green dot: it is filming now. */
@Composable
internal fun KeepButton(cam: Dashcam, modifier: Modifier) {
    val c = LocalDmColors.current
    Box(modifier) {
        MapButton(Glyph.Film, if (cam.filming) "Keep the last minutes of video. Dashcam is recording" else "Keep the last minutes of video. Dashcam is not recording", cam.keep)
        if (cam.filming) Box(Modifier.align(Alignment.TopEnd).size(14.dp).background(c.surface, CircleShape).padding(2.dp).background(c.ok, CircleShape))
    }
}

/** A faster way round: two big buttons, and it goes by itself if the driver does nothing (which means stay). */
@Composable
internal fun FasterCard(f: DriveController.FasterWay, onFaster: (Boolean) -> Unit) {
    val c = LocalDmColors.current
    Column(
        Modifier.widthIn(max = 420.dp).clip(RoundedCornerShape(20.dp)).background(c.surface).border(2.dp, c.route, RoundedCornerShape(20.dp)).padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        val mins = f.savesS?.let { (it / 60).toInt() }?.takeIf { it >= 1 }
        Text(if (f.closed) "Road closed ahead" else "Faster way", color = c.text, fontSize = 20.sp, lineHeight = 24.sp, fontWeight = FontWeight.Bold)
        Text(if (f.closed) "There is a way round" + (mins?.let { ", $it min quicker" } ?: "") else "Saves about $mins min", color = c.text, fontSize = 17.sp)
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            for ((yes, label) in listOf(true to "Take it", false to "Stay")) Box(
                Modifier.weight(1f).heightIn(min = 60.dp).clip(RoundedCornerShape(16.dp)).background(if (yes) c.action else c.surfaceLine)
                    .clickable { onFaster(yes) }, contentAlignment = Alignment.Center,
            ) { Text(label, color = if (yes) c.onAction else c.text, fontSize = 19.sp, fontWeight = FontWeight.Bold) }
        }
    }
}
