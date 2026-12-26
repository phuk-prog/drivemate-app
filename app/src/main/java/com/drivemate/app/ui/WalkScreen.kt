package com.drivemate.app.ui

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
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.WalkPaths
import com.drivemate.app.engine.WalkProgress
import com.drivemate.app.ui.theme.LocalDmColors

/** On foot between the car and the door: the map with the way on it, what to do next, and how far is left. */
@Composable
fun WalkScreen(
    map: @Composable (Modifier) -> Unit, to: SavedPlace, way: WalkPaths.Way, estimate: GpsFilter.Estimate?,
    /** Well off the way for a while: another one, from here. */
    onLost: () -> Unit, onThere: () -> Unit, onRecentre: () -> Unit, onEnd: () -> Unit,
) {
    val c = LocalDmColors.current
    val progress = remember(way) { WalkProgress(way) }
    var now by remember(way) { mutableStateOf<WalkProgress.At?>(null) }
    var off by remember(way) { mutableIntStateOf(0) }
    LaunchedEffect(way, estimate) {
        val e = estimate ?: return@LaunchedEffect
        val at = progress.at(e.lat, e.lon)
        now = at
        off = if (at.offM > 50 && e.accuracyM < 30) off + 1 else 0
        if (off == 10) onLost()
        if (at.arrived) onThere()
    }
    val at = now
    Box(Modifier.fillMaxSize()) {
        map(Modifier.fillMaxSize())
        Column(Modifier.fillMaxSize().safeDrawingPadding().padding(12.dp), verticalArrangement = Arrangement.SpaceBetween) {
            Column(Modifier.widthIn(max = 480.dp).fillMaxWidth().background(c.surface, RoundedCornerShape(20.dp)).padding(16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                val text = when { at == null -> way.steps.first().text; at.arrived -> "You are there"; else -> at.step.text }
                Text(text, color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold, maxLines = 3, overflow = TextOverflow.Ellipsis)
                if (at != null && !at.arrived && at.toStepM > 5) Text("in ${turnDistanceText(at.toStepM)}", color = c.text, fontSize = 18.sp)
                if (at?.arrived == true && way.endShortM > 25)
                    Text("${to.name} is ${turnDistanceText(way.endShortM)} on. The map has no path for the last part", color = c.textMuted, fontSize = 15.sp)
                if (to.area.isNotBlank() && to.name == "Your car") Text(to.area, color = c.text, fontSize = 16.sp)
            }
            Row(
                Modifier.widthIn(max = 480.dp).fillMaxWidth().background(c.surface, RoundedCornerShape(20.dp)).padding(12.dp),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Column(Modifier.weight(1f)) {
                    Text("${distanceText(at?.leftM ?: way.metres)} · ${maxOf(1, Math.round((at?.leftS ?: way.seconds) / 60))} min", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
                    Text("Walk to ${if (to.name == "Your car") "your car" else to.name}", color = c.textMuted, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                RoundButton(Glyph.Recentre, "Show where I am", 52.dp, onClick = onRecentre)
                Button(onClick = onEnd, modifier = Modifier.heightIn(min = 52.dp), colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand)) {
                    Text(if (at?.arrived == true) "Done" else "End", fontSize = 17.sp)
                }
            }
        }
    }
}
