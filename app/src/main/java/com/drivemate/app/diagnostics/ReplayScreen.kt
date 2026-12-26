package com.drivemate.app.diagnostics

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.ui.Glyph
import com.drivemate.app.ui.RoundButton
import com.drivemate.app.ui.theme.LocalDmColors
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.math.cos
import kotlin.math.roundToInt

/** Looks at a recorded drive again: where the phone was, what the app showed and said, and how the phone did. Nothing leaves the phone. */
@Composable
fun ReplayScreen(dir: File, onShare: (File) -> Unit, onBack: () -> Unit) {
    val c = LocalDmColors.current
    var files by remember { mutableStateOf(DriveLog.all(dir)) }
    var open by remember { mutableStateOf<File?>(null) }
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding().padding(12.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Back", onClick = { if (open != null) open = null else onBack() })
            Text(open?.let(::day) ?: "Recorded drives", color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold)
        }
        val f = open
        if (f != null) {
            Replay(f, onShare = { onShare(f) }, onDelete = { f.delete(); files = DriveLog.all(dir); open = null })
            return@Column
        }
        if (files.isEmpty()) Text("No drives yet. Turn on recording in Settings, then drive with directions on.", color = c.textMuted, fontSize = 16.sp)
        LazyColumn(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(files, key = { it.name }) { file ->
                val line by produceState("…", file) { value = withContext(Dispatchers.IO) { DriveLog.summary(DriveLog.read(file)) } }
                Column(Modifier.fillMaxWidth().heightIn(min = 56.dp).background(c.surface, RoundedCornerShape(16.dp)).clickable { open = file }.padding(16.dp)) {
                    Text(day(file), color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
                    Text(line, color = c.textMuted, fontSize = 14.sp)
                }
            }
        }
    }
}

private fun day(f: File) = SimpleDateFormat("EEE d MMM, HH:mm", Locale.UK).format(Date(DriveLog.startedMs(f)))

private fun clock(s: Double) = "%d:%02d".format((s / 60).toInt(), (s % 60).toInt())

@Composable
private fun Replay(file: File, onShare: () -> Unit, onDelete: () -> Unit) {
    val c = LocalDmColors.current
    val all by produceState<List<DriveLog.Moment>?>(null, file) { value = withContext(Dispatchers.IO) { DriveLog.read(file) } }
    val m = all ?: return
    if (m.isEmpty()) return Text("Nothing was recorded.", color = c.textMuted, fontSize = 16.sp)
    var at by remember(file) { mutableFloatStateOf(0f) }
    var speed by remember { mutableIntStateOf(0) }
    LaunchedEffect(speed) {
        while (speed > 0 && at < m.size - 1) { delay(100); at = (at + speed / 10f).coerceAtMost(m.size - 1f) }
        speed = 0
    }
    val now = m[at.roundToInt().coerceIn(0, m.size - 1)]
    // The drive from above: grey where the phone was, coloured where the app put the car.
    val box = remember(m) { doubleArrayOf(m.minOf { it.lat }, m.maxOf { it.lat }, m.minOf { it.lon }, m.maxOf { it.lon }) }
    Canvas(Modifier.fillMaxWidth().height(200.dp).background(c.surface, RoundedCornerShape(16.dp)).semantics { contentDescription = "The drive from above" }) {
        val wide = cos(Math.toRadians(box[0]))
        val k = minOf((size.width - 40) / maxOf((box[3] - box[2]) * wide, 1e-6), (size.height - 40) / maxOf(box[1] - box[0], 1e-6))
        fun p(lat: Double, lon: Double) = Offset(
            (size.width / 2 + (lon - (box[2] + box[3]) / 2) * wide * k).toFloat(), (size.height / 2 - (lat - (box[0] + box[1]) / 2) * k).toFloat(),
        )
        for (i in 1 until m.size) {
            val a = m[i - 1]; val b = m[i]
            drawLine(c.textMuted, p(a.lat, a.lon), p(b.lat, b.lon), 3f)
            drawLine(if (b.noSignal) c.trafficSlow else c.route, p(a.shownLat, a.shownLon), p(b.shownLat, b.shownLon), 6f)
        }
        drawCircle(c.text, 14f, p(now.shownLat, now.shownLon))
        drawCircle(c.route, 9f, p(now.shownLat, now.shownLon))
    }
    Slider(at, { at = it }, valueRange = 0f..maxOf(1f, m.size - 1f), modifier = Modifier.semantics { contentDescription = "Moment of the drive" },
        colors = SliderDefaults.colors(thumbColor = c.route, activeTrackColor = c.route, inactiveTrackColor = c.surfaceLine))
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(clock(now.t), color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold, modifier = Modifier.weight(1f))
        for (s in listOf(1, 10)) TextButton(onClick = { if (at >= m.size - 1) at = 0f; speed = if (speed == s) 0 else s }) {
            Text(if (speed == s) "Pause" else "Play ×$s", color = c.route, fontSize = 16.sp)
        }
    }
    Text(facts(now), color = c.text, fontSize = 15.sp)
    val events = remember(m) { m.withIndex().flatMap { (i, x) -> x.events.map { i to it } } }
    LazyColumn(Modifier.fillMaxWidth().heightIn(max = 260.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
        itemsIndexed(events) { _, (i, words) ->
            Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { speed = 0; at = i.toFloat() }.padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(clock(m[i].t), color = c.textMuted, fontSize = 14.sp, modifier = Modifier.padding(end = 12.dp))
                Text(words, color = if (i <= at) c.text else c.textMuted, fontSize = 15.sp)
            }
        }
    }
    Row {
        TextButton(onClick = onShare) { Text("Share", color = c.route, fontSize = 16.sp) }
        TextButton(onClick = onDelete) { Text("Delete", color = c.route, fontSize = 16.sp) }
    }
}

/** What the app knew at that moment, in words. */
internal fun facts(m: DriveLog.Moment): String = buildList {
    add("${m.mph} mph" + if (m.limitMph > 0) " in a ${m.limitMph}" else "")
    add(if (m.noSignal) "no GPS" else if (m.accuracyM.isNaN()) "GPS" else "GPS within ${m.accuracyM.toInt()} m")
    add(if (m.onRoute) "on the route" else "off the route")
    if (m.remainingS.isFinite()) add("${(m.remainingS / 60).roundToInt()} min left" + if (m.delayS >= 60) " and ${(m.delayS / 60).roundToInt()} of traffic" else "")
    if (m.fps > 0) add("${m.fps.toInt()} frames a second, slowest ${if (m.slowestMs.isNaN()) "?" else m.slowestMs.toInt().toString()} ms")
    if (m.tidied > 0) add("memory tidied" + if (m.heldUpMs > 0) ", held up ${m.heldUpMs} ms" else "")
    if (m.heat > 0) add(listOf("", "phone warm", "phone hot", "phone too hot")[m.heat.coerceIn(1, 3)])
    if (m.battery >= 0) add("battery ${m.battery}%")
}.joinToString(" · ")
