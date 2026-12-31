package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.graphics.drawscope.inset
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.draw.drawBehind
import com.drivemate.app.engine.Navigation.Maneuver
import com.drivemate.app.ui.theme.Brand

/** The arrow for a step, drawn in code. Roundabouts are drawn clockwise, as in the UK. */
@Composable
fun ManeuverIcon(
    type: Maneuver, turnDeg: Double, color: Color, size: Dp = 64.dp, description: String,
    /** Roundabouts: the real arms as clock bearings (entry at 180) and the one taken; empty / -1 when unknown. */
    ringArms: List<Double> = emptyList(), ringExit: Double = -1.0,
    /** Roads to the same side that come first: drawn faint, to be counted. */ before: Int = 0,
) {
    Canvas(Modifier.size(size).semantics { contentDescription = description }) {
        drawIntoCanvas { TurnArt.step(it.nativeCanvas, this.size.width, color.toArgb(), type, turnDeg, description, ringArms, ringExit, before) }
    }
}

/** A3: the roundabout as it is, the way round it, and the exit's number in the middle. */
@Composable
fun RoundaboutIcon(step: com.drivemate.app.engine.Navigation.Step, color: Color, size: Dp) {
    Box(Modifier.size(size), contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(size).semantics { contentDescription = step.text }) {
            drawIntoCanvas { TurnArt.roundabout(it.nativeCanvas, this.size.width, color.toArgb(), if (step.ringExitDeg >= 0) step.ringExitDeg else step.turnDeg, step.ringArmsDeg, 26.0) }
        }
        Text("${step.roundaboutExit}", color = color, fontSize = (size.value * 0.27f).sp, fontWeight = FontWeight.Bold)
    }
}

/** The arrow painted as, degrees from straight on; null for a lane with no arrow, or one that ends. */
internal fun laneAngle(arrow: String): Double? = when (arrow) {
    "sharp_left" -> -135.0
    "left" -> -90.0
    "slight_left" -> -40.0
    "through" -> 0.0
    "slight_right" -> 40.0
    "right" -> 90.0
    "sharp_right" -> 135.0
    "reverse" -> 180.0
    else -> null
}

/**
 * The lanes as they are painted, left to right. The ones to use are cyan, on a tile when they also suit the
 * next turn; in a lane with several arrows only the one to follow is lit. A lane with no arrow is a bare line.
 */
@Composable
fun LaneStrip(lanes: com.drivemate.app.engine.Navigation.Lanes, modifier: Modifier = Modifier, near: Float = 0f, most: Dp = 56.dp) {
    androidx.compose.foundation.layout.BoxWithConstraints(modifier, contentAlignment = Alignment.Center) {
        val n = lanes.arrows.size.coerceAtLeast(1)
        val gap = if (n > 5) 4.dp else 10.dp
        // As big as fits, up to a size that is read at a glance.
        LanesInARow(lanes, near, ((maxWidth - gap * (n - 1)) / n).coerceAtMost(most), gap)
    }
}

/** [near]: 0 far off, 1 at the junction. The wrong lanes fade as there is less time left to be in them. */
@Composable
internal fun LanesInARow(lanes: com.drivemate.app.engine.Navigation.Lanes, near: Float, size: Dp, gap: Dp) {
    val line = LaneDim
    androidx.compose.foundation.layout.Row(
        Modifier.semantics { contentDescription = "Lanes" }.drawBehind {
            // The painted lines between the lanes.
            val step = (size + gap).toPx()
            for (i in 1 until lanes.arrows.size) {
                val x = i * step - gap.toPx() / 2
                drawLine(line.copy(alpha = 0.7f), Offset(x, this.size.height * 0.1f), Offset(x, this.size.height * 0.9f), 1.5.dp.toPx(),
                    pathEffect = androidx.compose.ui.graphics.PathEffect.dashPathEffect(floatArrayOf(5.dp.toPx(), 4.dp.toPx())))
            }
        },
        horizontalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(gap),
    ) {
        lanes.arrows.forEachIndexed { i, a ->
            val use = lanes.use.getOrElse(i) { false }
            // What is painted in the others is not known: an empty lane, there to be counted.
            if (lanes.usual && !use) Box(Modifier.size(size, size * 1.1f)) else LaneArrow(a, use, lanes.best.getOrElse(i) { false }, lanes.follow.getOrElse(i) { "" }, size,
                Modifier.graphicsLayer { alpha = if (use || lanes.use.none { it }) 1f else 1f - 0.4f * near.coerceIn(0f, 1f) })
        }
    }
}

/** A lane not to use: there to be counted. */
internal val LaneDim = Color(0xFF6C7FA6)

@Composable
internal fun LaneArrow(arrows: String, use: Boolean, best: Boolean, follow: String, size: Dp, modifier: Modifier = Modifier) {
    if (arrows == "bus") {
        // A bus lane: there, so the lanes can be counted, and never one to use.
        Box(modifier.size(size, size * 1.1f), contentAlignment = Alignment.Center) {
            Text("BUS", color = LaneDim, fontSize = (size.value * 0.28f).sp, fontWeight = FontWeight.Bold)
        }
        return
    }
    Canvas(modifier.size(size, size * 1.1f)) {
        if (best) drawRoundRect(Brand.Cyan.copy(alpha = 0.28f), cornerRadius = androidx.compose.ui.geometry.CornerRadius(this.size.width * 0.18f))
        inset(this.size.width * 0.05f, this.size.height * 0.06f) {
            val w = this.size.width
            val dim = LaneDim
            val parts = arrows.split(';')
            fun lit(p: String) = use && (parts.size == 1 || follow.isEmpty() || p == follow)
            val ways = parts.filter { laneAngle(it) != null }
            if (ways.isEmpty()) {
                drawLine(if (use) Brand.CyanGlow else dim, Offset(w * 0.5f, w * 0.08f), Offset(w * 0.5f, w * 0.93f), w * 0.12f, StrokeCap.Round)
                return@inset
            }
            // A shared lane: one stem; the arrow to follow drawn last, on top.
            drawIntoCanvas { c ->
                TurnArt.lane(c.nativeCanvas, w, this.size.height, ways.sortedBy { lit(it) }.map { laneAngle(it)!! to (if (lit(it)) Brand.CyanGlow else dim).toArgb() })
            }
        }
    }
}
