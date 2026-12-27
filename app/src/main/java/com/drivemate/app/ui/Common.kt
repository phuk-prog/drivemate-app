package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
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
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.input.nestedscroll.NestedScrollConnection
import androidx.compose.ui.input.nestedscroll.NestedScrollSource
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.Velocity
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Engine
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.search.SearchData
import com.drivemate.app.ui.theme.Brand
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
    LocalTime.now().plusMinutes((seconds / 60).roundToInt().coerceAtLeast(if (seconds > 0) 1 else 0).toLong()).format(DateTimeFormatter.ofPattern("HH:mm"))

/** "150 yds", "0.4 mi", "12 mi", or in km: the one way of showing a distance (dm::displayDistance). */
fun distanceText(metres: Double): String = Engine.displayDistance(metres).let { "${it.value} ${it.unit}" }

/** Simple line icons drawn in code (no icon library). */
enum class Glyph { Search, Back, Gear, Home, Work, Clock, Pin, Close, Plus, Fuel, Parking, Charging, Sound, Muted, Route, Recentre, Play, Pause, Next, Previous, Note, Mic, Cog, Toll, Chevron, Sun, Moon, SunMoon, Screen, Car, Film, Person, Star, Alert, Layers }

/** A moon in a box of side [w]. */
private fun crescent(w: Float) = androidx.compose.ui.graphics.Path().apply {
    val whole = androidx.compose.ui.graphics.Path().apply { addOval(androidx.compose.ui.geometry.Rect(Offset(w * 0.48f, w * 0.52f), w * 0.36f)) }
    val bite = androidx.compose.ui.graphics.Path().apply { addOval(androidx.compose.ui.geometry.Rect(Offset(w * 0.66f, w * 0.36f), w * 0.31f)) }
    op(whole, bite, androidx.compose.ui.graphics.PathOperation.Difference)
}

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
                // Settings as sliders (a cog drawn this small reads as a sun).
                for ((y, knob) in listOf(0.26f to 0.66f, 0.5f to 0.34f, 0.74f to 0.58f)) {
                    drawLine(color, Offset(w * 0.12f, w * y), Offset(w * 0.88f, w * y), st.width, StrokeCap.Round)
                    drawCircle(color, radius = w * 0.1f, center = Offset(w * knob, w * y))
                }
            }
            Glyph.Cog -> {
                // Solid, with square teeth: thin ones read as a sun.
                for (k in 0 until 8) rotate(k * 45f, Offset(w / 2, w / 2)) {
                    drawRoundRect(color, Offset(w * 0.41f, w * 0.08f), androidx.compose.ui.geometry.Size(w * 0.18f, w * 0.22f), androidx.compose.ui.geometry.CornerRadius(w * 0.04f))
                }
                drawCircle(color, radius = w * 0.24f, center = Offset(w / 2, w / 2), style = Stroke(width = w * 0.17f))
            }
            Glyph.Toll -> {
                // A road going away, with a barrier across it.
                drawLine(color, Offset(w * 0.2f, w * 0.88f), Offset(w * 0.38f, w * 0.14f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.8f, w * 0.88f), Offset(w * 0.62f, w * 0.14f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.1f, w * 0.52f), Offset(w * 0.9f, w * 0.52f), st.width * 1.4f, StrokeCap.Round)
            }
            Glyph.Chevron -> {
                drawLine(color, Offset(w * 0.36f, w * 0.2f), Offset(w * 0.66f, w * 0.5f), st.width * 1.6f, StrokeCap.Round)
                drawLine(color, Offset(w * 0.66f, w * 0.5f), Offset(w * 0.36f, w * 0.8f), st.width * 1.6f, StrokeCap.Round)
            }
            Glyph.Sun -> {
                drawCircle(color, radius = w * 0.2f, center = Offset(w / 2, w / 2))
                for (k in 0 until 8) rotate(k * 45f, Offset(w / 2, w / 2)) { drawLine(color, Offset(w / 2, w * 0.06f), Offset(w / 2, w * 0.18f), st.width, StrokeCap.Round) }
            }
            Glyph.Moon -> drawPath(crescent(w), color)
            Glyph.SunMoon -> {
                // Half a sun, half a moon: by day and by night.
                drawArc(color, 90f, 180f, true, Offset(w * 0.28f, w * 0.28f), androidx.compose.ui.geometry.Size(w * 0.44f, w * 0.44f))
                for (k in 4..8) rotate(k * 45f, Offset(w / 2, w / 2)) { drawLine(color, Offset(w / 2, w * 0.06f), Offset(w / 2, w * 0.18f), st.width, StrokeCap.Round) }
                drawArc(color, -90f, 180f, false, Offset(w * 0.28f, w * 0.28f), androidx.compose.ui.geometry.Size(w * 0.44f, w * 0.44f), style = Stroke(st.width))
            }
            Glyph.Screen -> {
                drawRoundRect(color, Offset(w * 0.1f, w * 0.18f), androidx.compose.ui.geometry.Size(w * 0.8f, w * 0.54f), androidx.compose.ui.geometry.CornerRadius(w * 0.09f), style = st)
                drawLine(color, Offset(w * 0.34f, w * 0.88f), Offset(w * 0.66f, w * 0.88f), st.width, StrokeCap.Round)
            }
            Glyph.Car -> {
                // From the front: roof, body, lights and wheels.
                val body = androidx.compose.ui.graphics.Path().apply {
                    moveTo(w * 0.1f, w * 0.76f); lineTo(w * 0.1f, w * 0.52f); lineTo(w * 0.24f, w * 0.2f); lineTo(w * 0.76f, w * 0.2f); lineTo(w * 0.9f, w * 0.52f); lineTo(w * 0.9f, w * 0.76f); close()
                }
                drawPath(body, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
                drawLine(color, Offset(w * 0.12f, w * 0.5f), Offset(w * 0.88f, w * 0.5f), st.width)
                for (x in listOf(0.28f, 0.72f)) { drawCircle(color, w * 0.055f, Offset(w * x, w * 0.63f)); drawLine(color, Offset(w * x, w * 0.8f), Offset(w * x, w * 0.88f), st.width * 1.6f, StrokeCap.Round) }
            }
            Glyph.Film -> {
                // A film camera: its body, and the lens on the right.
                drawRoundRect(color, Offset(w * 0.08f, w * 0.26f), androidx.compose.ui.geometry.Size(w * 0.54f, w * 0.48f), androidx.compose.ui.geometry.CornerRadius(w * 0.09f), style = st)
                drawPath(androidx.compose.ui.graphics.Path().apply { moveTo(w * 0.7f, w * 0.46f); lineTo(w * 0.92f, w * 0.3f); lineTo(w * 0.92f, w * 0.7f); lineTo(w * 0.7f, w * 0.54f); close() }, color)
            }
            Glyph.Plus -> {
                drawLine(color, Offset(w * 0.5f, w * 0.18f), Offset(w * 0.5f, w * 0.82f), st.width * 1.3f, StrokeCap.Round)
                drawLine(color, Offset(w * 0.18f, w * 0.5f), Offset(w * 0.82f, w * 0.5f), st.width * 1.3f, StrokeCap.Round)
            }
            Glyph.Fuel -> {
                drawRoundRect(color, Offset(w * 0.16f, w * 0.14f), androidx.compose.ui.geometry.Size(w * 0.42f, w * 0.72f),
                    androidx.compose.ui.geometry.CornerRadius(w * 0.06f), style = st)
                drawLine(color, Offset(w * 0.24f, w * 0.36f), Offset(w * 0.5f, w * 0.36f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.58f, w * 0.3f), Offset(w * 0.78f, w * 0.44f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.78f, w * 0.44f), Offset(w * 0.78f, w * 0.74f), st.width, StrokeCap.Round)
            }
            Glyph.Mic -> {
                drawRoundRect(color, Offset(w * 0.36f, w * 0.1f), androidx.compose.ui.geometry.Size(w * 0.28f, w * 0.48f), androidx.compose.ui.geometry.CornerRadius(w * 0.14f), style = st)
                drawArc(color, 0f, 180f, false, Offset(w * 0.22f, w * 0.2f), androidx.compose.ui.geometry.Size(w * 0.56f, w * 0.54f), style = st)
                drawLine(color, Offset(w * 0.5f, w * 0.74f), Offset(w * 0.5f, w * 0.9f), st.width, StrokeCap.Round)
            }
            Glyph.Parking -> {
                drawRoundRect(color, Offset(w * 0.12f, w * 0.12f), androidx.compose.ui.geometry.Size(w * 0.76f, w * 0.76f),
                    androidx.compose.ui.geometry.CornerRadius(w * 0.14f), style = st)
                val p = androidx.compose.ui.graphics.Path().apply {
                    moveTo(w * 0.4f, w * 0.72f); lineTo(w * 0.4f, w * 0.28f); lineTo(w * 0.56f, w * 0.28f)
                    cubicTo(w * 0.72f, w * 0.28f, w * 0.72f, w * 0.52f, w * 0.56f, w * 0.52f); lineTo(w * 0.4f, w * 0.52f)
                }
                drawPath(p, color, style = st)
            }
            Glyph.Charging -> {
                val p = androidx.compose.ui.graphics.Path().apply {
                    moveTo(w * 0.58f, w * 0.1f); lineTo(w * 0.28f, w * 0.56f); lineTo(w * 0.5f, w * 0.56f)
                    lineTo(w * 0.42f, w * 0.9f); lineTo(w * 0.72f, w * 0.44f); lineTo(w * 0.5f, w * 0.44f); close()
                }
                drawPath(p, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
            }
            Glyph.Sound, Glyph.Muted -> {
                val p = androidx.compose.ui.graphics.Path().apply {
                    moveTo(w * 0.12f, w * 0.38f); lineTo(w * 0.28f, w * 0.38f); lineTo(w * 0.5f, w * 0.2f)
                    lineTo(w * 0.5f, w * 0.8f); lineTo(w * 0.28f, w * 0.62f); lineTo(w * 0.12f, w * 0.62f); close()
                }
                drawPath(p, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
                if (g == Glyph.Sound) {
                    for (r in listOf(0.16f, 0.32f)) drawArc(color, -48f, 96f, false, Offset(w * (0.56f - r), w * (0.5f - r)),
                        androidx.compose.ui.geometry.Size(w * 2 * r, w * 2 * r), style = st)
                } else {
                    drawLine(color, Offset(w * 0.64f, w * 0.38f), Offset(w * 0.88f, w * 0.62f), st.width, StrokeCap.Round)
                    drawLine(color, Offset(w * 0.88f, w * 0.38f), Offset(w * 0.64f, w * 0.62f), st.width, StrokeCap.Round)
                }
            }
            Glyph.Route -> {
                // The whole way: a start, a winding road and an end.
                drawCircle(color, w * 0.1f, Offset(w * 0.24f, w * 0.8f), style = st)
                drawCircle(color, w * 0.1f, Offset(w * 0.76f, w * 0.2f), style = st)
                val p = androidx.compose.ui.graphics.Path().apply {
                    moveTo(w * 0.36f, w * 0.8f); lineTo(w * 0.62f, w * 0.8f)
                    cubicTo(w * 0.88f, w * 0.8f, w * 0.88f, w * 0.5f, w * 0.62f, w * 0.5f); lineTo(w * 0.38f, w * 0.5f)
                    cubicTo(w * 0.12f, w * 0.5f, w * 0.12f, w * 0.2f, w * 0.38f, w * 0.2f); lineTo(w * 0.64f, w * 0.2f)
                }
                drawPath(p, color, style = st)
            }
            Glyph.Play -> drawPath(androidx.compose.ui.graphics.Path().apply { moveTo(w * 0.28f, w * 0.16f); lineTo(w * 0.84f, w * 0.5f); lineTo(w * 0.28f, w * 0.84f); close() }, color)
            Glyph.Pause -> {
                drawLine(color, Offset(w * 0.34f, w * 0.2f), Offset(w * 0.34f, w * 0.8f), w * 0.16f, StrokeCap.Butt)
                drawLine(color, Offset(w * 0.66f, w * 0.2f), Offset(w * 0.66f, w * 0.8f), w * 0.16f, StrokeCap.Butt)
            }
            Glyph.Next, Glyph.Previous -> {
                fun x(f: Float) = if (g == Glyph.Next) w * f else w * (1 - f)
                drawPath(androidx.compose.ui.graphics.Path().apply { moveTo(x(0.18f), w * 0.2f); lineTo(x(0.7f), w * 0.5f); lineTo(x(0.18f), w * 0.8f); close() }, color)
                drawLine(color, Offset(x(0.8f), w * 0.2f), Offset(x(0.8f), w * 0.8f), w * 0.11f, StrokeCap.Butt)
            }
            Glyph.Note -> {
                drawCircle(color, radius = w * 0.14f, center = Offset(w * 0.32f, w * 0.76f))
                drawLine(color, Offset(w * 0.45f, w * 0.76f), Offset(w * 0.45f, w * 0.16f), st.width, StrokeCap.Round)
                drawLine(color, Offset(w * 0.45f, w * 0.16f), Offset(w * 0.76f, w * 0.32f), st.width, StrokeCap.Round)
            }
            Glyph.Recentre -> {
                val p = androidx.compose.ui.graphics.Path().apply {
                    moveTo(w * 0.5f, w * 0.12f); lineTo(w * 0.82f, w * 0.86f); lineTo(w * 0.5f, w * 0.7f); lineTo(w * 0.18f, w * 0.86f); close()
                }
                drawPath(p, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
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
            Glyph.Person -> {
                drawCircle(color, radius = w * 0.17f, center = Offset(w / 2, w * 0.3f), style = st)
                drawArc(color, 180f, 180f, false, Offset(w * 0.18f, w * 0.58f), androidx.compose.ui.geometry.Size(w * 0.64f, w * 0.56f), style = st)
            }
            Glyph.Layers -> {
                val top = androidx.compose.ui.graphics.Path().apply { moveTo(w * 0.5f, w * 0.14f); lineTo(w * 0.9f, w * 0.36f); lineTo(w * 0.5f, w * 0.58f); lineTo(w * 0.1f, w * 0.36f); close() }
                drawPath(top, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
                for (y in listOf(0.52f, 0.68f)) {
                    drawLine(color, Offset(w * 0.1f, w * y), Offset(w * 0.5f, w * (y + 0.2f)), st.width, androidx.compose.ui.graphics.StrokeCap.Round)
                    drawLine(color, Offset(w * 0.5f, w * (y + 0.2f)), Offset(w * 0.9f, w * y), st.width, androidx.compose.ui.graphics.StrokeCap.Round)
                }
            }
            Glyph.Alert -> {
                val p = androidx.compose.ui.graphics.Path().apply { moveTo(w * 0.5f, w * 0.14f); lineTo(w * 0.9f, w * 0.84f); lineTo(w * 0.1f, w * 0.84f); close() }
                drawPath(p, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
                drawLine(color, Offset(w * 0.5f, w * 0.4f), Offset(w * 0.5f, w * 0.58f), st.width, androidx.compose.ui.graphics.StrokeCap.Round)
                drawCircle(color, st.width * 0.6f, Offset(w * 0.5f, w * 0.71f))
            }
            Glyph.Star -> {
                val p = androidx.compose.ui.graphics.Path()
                for (i in 0 until 10) {
                    val a = Math.toRadians(i * 36.0)
                    val r = w * if (i % 2 == 0) 0.42 else 0.18
                    val x = (w * 0.5 + r * kotlin.math.sin(a)).toFloat()
                    val y = (w * 0.52 - r * kotlin.math.cos(a)).toFloat()
                    if (i == 0) p.moveTo(x, y) else p.lineTo(x, y)
                }
                p.close()
                drawPath(p, color, style = Stroke(width = st.width, join = androidx.compose.ui.graphics.StrokeJoin.Round))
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
fun RoundButton(g: Glyph, description: String, size: Dp = 52.dp, modifier: Modifier = Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(
        modifier.size(size).clip(CircleShape).background(c.surface).border(1.5.dp, c.surfaceLine, CircleShape).clickable(onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, c.text) }
}

/** The round corners of what is docked at the bottom: only the top ones. */
val SheetShape = RoundedCornerShape(topStart = 24.dp, topEnd = 24.dp)

/** Docked flush to the bottom edge. The phone's own bars are cleared inside it, so no strip of map shows under it. */
@Composable
fun DockedSheet(modifier: Modifier = Modifier, spacing: Dp = 8.dp, content: @Composable ColumnScope.() -> Unit) {
    val c = LocalDmColors.current
    Column(
        // The taps between its buttons are its own, not the map's.
        modifier.clip(SheetShape).background(c.sheet).border(1.dp, c.surfaceLine, SheetShape).pointerInput(Unit) { detectTapGestures {} }
            .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Bottom + WindowInsetsSides.Horizontal)).padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(spacing), content = content,
    )
}

/** The bar at the top of a docked sheet, to pull or tap. [label]: what a tap does. */
@Composable
fun ColumnScope.SheetHandle(label: String, onTap: () -> Unit) {
    val c = LocalDmColors.current
    Box(Modifier.align(Alignment.CenterHorizontally).size(112.dp, 20.dp).clip(RoundedCornerShape(10.dp)).clickable(onClick = onTap).semantics { contentDescription = label },
        contentAlignment = Alignment.TopCenter) { Box(Modifier.padding(top = 2.dp).size(36.dp, 4.dp).background(c.textMuted.copy(alpha = 0.55f), CircleShape)) }
}

/** A pull up or down on a sheet, wherever it is taken hold of; once for each pull. What scrolls inside it scrolls first. */
@Composable
fun sheetPull(onUp: () -> Unit, onDown: () -> Unit): Modifier {
    val up by rememberUpdatedState(onUp)
    val down by rememberUpdatedState(onDown)
    val far = with(LocalDensity.current) { 36.dp.toPx() }
    val pull = remember(far) {
        object : NestedScrollConnection {
            var y = 0f
            var done = false
            fun reset() { y = 0f; done = false }
            fun by(dy: Float) {
                if (done) return
                y += dy
                if (y < -far) { done = true; up() } else if (y > far) { done = true; down() }
            }
            override fun onPostScroll(consumed: Offset, available: Offset, source: NestedScrollSource): Offset {
                if (consumed.y != 0f) y = 0f
                if (source == NestedScrollSource.UserInput) by(available.y)
                return Offset.Zero
            }
            override suspend fun onPreFling(available: Velocity): Velocity { reset(); return Velocity.Zero }
        }
    }
    return Modifier.nestedScroll(pull).draggable(rememberDraggableState(pull::by), Orientation.Vertical, onDragStarted = { pull.reset() }, onDragStopped = { pull.reset() })
}

/**
 * A pill with a coloured edge: [edge] is the exact colour of its kind, [ink] the shade of it that can be read. 40 dp to look at, 48 to press.
 * [on]: it is a switch, and full of its colour when on; null: a button.
 */
@Composable
fun ColourPill(g: Glyph, label: String, edge: Color, ink: Color, modifier: Modifier = Modifier, on: Boolean? = null, onClick: () -> Unit) {
    val shape = RoundedCornerShape(24.dp)
    val words = if (on == true) Brand.Slate else ink
    Box(
        modifier.heightIn(min = 48.dp).clip(shape).then(if (on == null) Modifier.clickable(onClick = onClick) else Modifier.toggleable(on, role = Role.Switch) { onClick() }),
        contentAlignment = Alignment.Center,
    ) {
        Row(
            Modifier.fillMaxWidth().heightIn(min = 40.dp).background(if (on == true) edge else edge.copy(alpha = 0.1f), shape).border(1.5.dp, edge, shape).padding(horizontal = 8.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp, Alignment.CenterHorizontally),
        ) {
            GlyphIcon(g, words, 18.dp)
            Text(label, color = words, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
    }
}

/** The offline data (routing core + search) and its download button. */
@Composable
fun OfflineDataCard(
    core: CoreDownloader.State,
    search: SearchData.State,
    onWifi: Boolean,
    onDownload: (Boolean) -> Unit,
    sizeBytes: Long = 0L,
    onDelete: () -> Boolean = { false },
    /** Stops the download; what has come so far is kept. */
    onStop: () -> Unit = {},
) {
    val c = LocalDmColors.current
    // Deleting takes two taps: the first arms it, the second removes the data.
    var armed by remember { mutableStateOf(false) }
    var refused by remember { mutableStateOf(false) }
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
            !onWifi -> "Needed to plan routes and search: $total MB, once. You're on mobile data: Wi-Fi is cheaper if you have it, but it works either way."
            else -> "Needed to plan routes and search: $total MB, once. You're on Wi-Fi."
        }
        Text(line, color = c.textMuted, fontSize = 14.sp)
        val ready = core is CoreDownloader.State.Ready && search is SearchData.State.Ready
        val busy = core is CoreDownloader.State.Downloading || core is CoreDownloader.State.Checking ||
            search is SearchData.State.Downloading || search is SearchData.State.Checking
        if (!ready && !busy) {
            // Wi-Fi preferred, never required: the driver decides.
            Button(onClick = { onDownload(true) }, modifier = Modifier.heightIn(min = 48.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) {
                Text(if (onWifi) "Download" else "Download now ($total MB)")
            }
        }
        if (core is CoreDownloader.State.Downloading || search is SearchData.State.Downloading) Button(
            onClick = onStop, modifier = Modifier.heightIn(min = 48.dp),
            colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
        ) { Text("Stop") }
        if (ready) {
            Text("Takes ${sizeBytes / 1_000_000} MB on this phone.", color = c.textMuted, fontSize = 14.sp)
            Button(
                onClick = {
                    if (!armed) armed = true
                    else { armed = false; refused = !onDelete() }
                },
                modifier = Modifier.heightIn(min = 48.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
            ) {
                Text(if (armed) "Tap again to delete (download $total MB to get it back)" else "Delete offline routing and search")
            }
            if (refused) Text("Stop the drive before deleting.", color = c.caution, fontSize = 14.sp)
        }
    }
}
