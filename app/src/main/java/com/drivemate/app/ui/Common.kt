package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Engine
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.search.SearchData
import com.drivemate.app.ui.theme.LocalDmColors
import java.time.LocalTime
import java.time.format.DateTimeFormatter
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/** "1 hr 5 min", "12 min". */
fun durationText(seconds: Double): String {
    val m = (seconds / 60).roundToInt().coerceAtLeast(1)
    return if (m < 60) "$m min" else "${m / 60} hr" + if (m % 60 != 0) " ${m % 60} min" else ""
}

/** "08:42", the clock time after [seconds] from now. */
fun arrivalText(seconds: Double): String =
    LocalTime.now().plusSeconds(seconds.toLong()).format(DateTimeFormatter.ofPattern("HH:mm"))

/** "300 yds", "12 mi" (UK distances, from the engine). */
fun distanceText(metres: Double): String = Engine.displayDistance(metres).let { "${it.value} ${it.unit}" }

/** Simple line icons drawn in code (no icon library). */
enum class Glyph { Search, Back, Gear, Home, Work, Clock, Pin, Close }

@Composable
fun GlyphIcon(g: Glyph, color: Color, size: Dp = 24.dp) {
    Canvas(Modifier.size(size)) {
        val w = this.size.width
        val st = Stroke(width = w * 0.09f, cap = StrokeCap.Round)
        when (g) {
            Glyph.Search -> {
                drawCircle(color, radius = w * 0.28f, center = Offset(w * 0.42f, w * 0.42f), style = st)
                drawLine(color, Offset(w * 0.63f, w * 0.63f), Offset(w * 0.88f, w * 0.88f), st.width, StrokeCap.Round)
            }
            Glyph.Back -> {
                drawLine(color, Offset(w * 0.15f, w * 0.5f), Offset(w * 0.85f, w * 0.5f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.15f, w * 0.5f), Offset(w * 0.45f, w * 0.2f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.15f, w * 0.5f), Offset(w * 0.45f, w * 0.8f), st.width, StrokeCap.Round)
            }
            Glyph.Close -> {
                drawLine(color, Offset(w * 0.22f, w * 0.22f), Offset(w * 0.78f, w * 0.78f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.78f, w * 0.22f), Offset(w * 0.22f, w * 0.78f), st.width, StrokeCap.Round)
            }
            Glyph.Gear -> {
                val c = Offset(w / 2, w / 2)
                drawCircle(color, radius = w * 0.22f, center = c, style = st)
                for (k in 0 until 8) {
                    val a = k * Math.PI / 4
                    drawLine(
                        color, Offset(c.x + (w * 0.3f * cos(a)).toFloat(), c.y + (w * 0.3f * sin(a)).toFloat()),
                        Offset(c.x + (w * 0.43f * cos(a)).toFloat(), c.y + (w * 0.43f * sin(a)).toFloat()), st.width, StrokeCap.Round,
                    )
                }
            }
            Glyph.Home -> {
                drawLine(color, Offset(w * 0.12f, w * 0.48f), Offset(w * 0.5f, w * 0.14f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.5f, w * 0.14f), Offset(w * 0.88f, w * 0.48f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.24f, w * 0.4f), Offset(w * 0.24f, w * 0.86f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.76f, w * 0.4f), Offset(w * 0.76f, w * 0.86f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.24f, w * 0.86f), Offset(w * 0.76f, w * 0.86f), st.width, StrokeCap.Round)
            }
            Glyph.Work -> {
                drawRoundRect(color, Offset(w * 0.12f, w * 0.32f), androidx.compose.ui.geometry.Size(w * 0.76f, w * 0.52f),
                    androidx.compose.ui.geometry.CornerRadius(w * 0.08f), style = st)
                drawLine(color, Offset(w * 0.36f, w * 0.32f), Offset(w * 0.36f, w * 0.18f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.36f, w * 0.18f), Offset(w * 0.64f, w * 0.18f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.64f, w * 0.18f), Offset(w * 0.64f, w * 0.32f), st.width, StrokeCap.Round)
            }
            Glyph.Clock -> {
                drawCircle(color, radius = w * 0.38f, center = Offset(w / 2, w / 2), style = st)
                drawLine(color, Offset(w / 2, w / 2), Offset(w / 2, w * 0.27f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w / 2, w / 2), Offset(w * 0.67f, w * 0.6f), st.width, StrokeCap.Round)
            }
            Glyph.Pin -> {
                drawCircle(color, radius = w * 0.26f, center = Offset(w / 2, w * 0.38f), style = st)
                drawLine(color, Offset(w * 0.32f, w * 0.56f), Offset(w / 2, w * 0.9f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.68f, w * 0.56f), Offset(w / 2, w * 0.9f), st.width, StrokeCap.Round)
            }
        }
    }
}

/** A round button with an icon, at least 48 dp for gloves and bumps. */
@Composable
fun RoundButton(g: Glyph, description: String, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(
        Modifier.size(52.dp).clip(CircleShape).background(c.surface).clickable(onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, c.text) }
}

/** The offline data (routing core + search) and its download button. */
@Composable
fun OfflineDataCard(core: CoreDownloader.State, search: SearchData.State, onDownload: (Boolean) -> Unit) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text("Offline routing and search", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        val total = (CoreDownloader.DOWNLOAD_BYTES + SearchData.GZ_BYTES) / 1_000_000
        val line = when {
            core is CoreDownloader.State.Ready && search is SearchData.State.Ready -> "On this phone. Works without signal."
            core is CoreDownloader.State.Downloading -> "Routing data ${core.done * 100 / maxOf(core.total, 1)}% of ${core.total / 1_000_000} MB"
            core is CoreDownloader.State.Checking -> "Checking routing data…"
            core is CoreDownloader.State.WaitingForWifi -> "Waiting for Wi-Fi ($total MB)"
            core is CoreDownloader.State.Failed -> core.message
            search is SearchData.State.Downloading -> "Search data ${search.done * 100 / maxOf(search.total, 1)}%"
            search is SearchData.State.Checking -> "Checking search data…"
            search is SearchData.State.Failed -> search.message
            else -> "Needed to plan routes and search: $total MB, once. Wi-Fi recommended."
        }
        Text(line, color = c.textMuted, fontSize = 14.sp)
        val ready = core is CoreDownloader.State.Ready && search is SearchData.State.Ready
        val busy = core is CoreDownloader.State.Downloading || core is CoreDownloader.State.Checking ||
            search is SearchData.State.Downloading || search is SearchData.State.Checking
        if (!ready && !busy) {
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Button(onClick = { onDownload(false) }, modifier = Modifier.heightIn(min = 48.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand)) { Text("Download on Wi-Fi") }
                if (core is CoreDownloader.State.WaitingForWifi) {
                    Button(onClick = { onDownload(true) }, modifier = Modifier.heightIn(min = 48.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine)) { Text("Use mobile data", color = c.text) }
                }
            }
        }
    }
}
