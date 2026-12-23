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
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Navigation.Maneuver
import kotlin.math.cos
import kotlin.math.sin

/** The arrow for a step, drawn in code. Roundabouts are drawn clockwise, as in the UK. */
@Composable
fun ManeuverIcon(
    type: Maneuver, turnDeg: Double, color: Color, size: Dp = 64.dp, description: String,
    /** Roundabouts: the real arms as clock bearings (entry at 180) and the one taken; empty / -1 when unknown. */
    ringArms: List<Double> = emptyList(), ringExit: Double = -1.0,
) {
    Canvas(Modifier.size(size).semantics { contentDescription = description }) {
        val w = this.size.width
        val stroke = Stroke(width = w * 0.12f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        when (type) {
            Maneuver.Roundabout, Maneuver.MiniRoundabout ->
                roundabout(if (ringExit >= 0) ringExit else turnDeg, ringArms, color, stroke)
            Maneuver.ExitLeft, Maneuver.ExitRight -> slipRoad(type == Maneuver.ExitLeft, color, stroke)
            Maneuver.UTurn -> {
                val p = Path().apply {
                    // UK: across to the right and back.
                    moveTo(w * 0.28f, w * 0.93f); lineTo(w * 0.28f, w * 0.38f)
                    cubicTo(w * 0.28f, w * 0.04f, w * 0.72f, w * 0.04f, w * 0.72f, w * 0.38f); lineTo(w * 0.72f, w * 0.52f)
                }
                drawPath(p, color, style = stroke)
                head(Offset(w * 0.72f, w * 0.78f), 180.0, color, stroke)
            }
            Maneuver.Arrive -> {
                // The same pin as on the map.
                val c = Offset(w * 0.5f, w * 0.37f)
                val p = Path().apply {
                    moveTo(w * 0.5f, w * 0.97f)
                    cubicTo(w * 0.42f, w * 0.74f, w * 0.2f, w * 0.6f, w * 0.2f, c.y)
                    cubicTo(w * 0.2f, -w * 0.03f, w * 0.8f, -w * 0.03f, w * 0.8f, c.y)
                    cubicTo(w * 0.8f, w * 0.6f, w * 0.58f, w * 0.74f, w * 0.5f, w * 0.97f)
                }
                drawPath(p, color, style = Stroke(width = w * 0.1f, join = StrokeJoin.Round))
                drawCircle(color, w * 0.11f, c)
            }
            else -> {
                val angle = when (type) {
                    Maneuver.Left -> -90.0
                    Maneuver.Right -> 90.0
                    Maneuver.SlightLeft, Maneuver.KeepLeft -> -40.0
                    Maneuver.SlightRight, Maneuver.KeepRight -> 40.0
                    Maneuver.SharpLeft -> -135.0
                    Maneuver.SharpRight -> 135.0
                    else -> 0.0
                }
                turn(angle, color, stroke)
            }
        }
    }
}

/** A solid arrow head with its tip at [tip], pointing along [bearingDeg]; [len] long. */
internal fun DrawScope.arrowHead(tip: Offset, bearingDeg: Double, color: Color, len: Float) {
    val r = Math.toRadians(bearingDeg)
    val d = Offset(sin(r).toFloat(), -cos(r).toFloat())
    val n = Offset(-d.y, d.x)
    val back = tip - d * len
    val p = Path().apply {
        moveTo(tip.x, tip.y)
        (back + n * (len * 0.68f)).let { lineTo(it.x, it.y) }
        (back - n * (len * 0.68f)).let { lineTo(it.x, it.y) }
        close()
    }
    drawPath(p, color)
    drawPath(p, color, style = Stroke(width = len * 0.16f, join = StrokeJoin.Round)) // slightly rounded corners
}

private fun DrawScope.head(tip: Offset, bearingDeg: Double, color: Color, stroke: Stroke) =
    arrowHead(tip, bearingDeg, color, stroke.width * 2.6f)

/** Up the road, round a curved corner and away at [angleDeg]: the shaft stops inside the head, so the tip stays sharp. */
private fun DrawScope.turn(angleDeg: Double, color: Color, stroke: Stroke, cornerY: Float = 0.42f) {
    val w = size.width
    val r = Math.toRadians(angleDeg)
    val d = Offset(sin(r).toFloat(), -cos(r).toFloat())
    val side = if (angleDeg == 0.0) 0f else if (angleDeg < 0) 1f else -1f
    // Shift sideways so the whole arrow sits in the middle; sharp turns need the corner higher up.
    val sharp = kotlin.math.abs(angleDeg) > 100
    val corner = Offset(w * (0.5f + 0.16f * side * kotlin.math.abs(d.x)), w * (if (sharp) 0.26f else cornerY))
    val tip = corner + d * (w * (if (angleDeg == 0.0) 0.36f else 0.52f))
    val bend = w * 0.16f
    val end = tip - d * (stroke.width * 1.8f)
    val p = Path().apply {
        moveTo(corner.x, w * 0.93f)
        lineTo(corner.x, corner.y + bend)
        (corner + d * bend).let { quadraticTo(corner.x, corner.y, it.x, it.y) }
        lineTo(end.x, end.y)
    }
    drawPath(p, color, style = stroke)
    head(tip, angleDeg, color, stroke)
}

// One way out of a lane shared by several: they part from the same stem, straight on tallest.
private fun DrawScope.branch(angleDeg: Double, color: Color, stroke: Stroke, stemX: Float) {
    val w = size.width
    val r = Math.toRadians(angleDeg)
    val d = Offset(sin(r).toFloat(), -cos(r).toFloat())
    val straight = angleDeg == 0.0
    val corner = Offset(stemX, w * (if (straight) 0.4f else 0.6f))
    val tip = if (straight) Offset(stemX, w * 0.04f) else corner + d * (w * 0.5f)
    val bend = w * 0.12f
    val end = tip - d * (stroke.width * 1.8f)
    val p = Path().apply {
        moveTo(stemX, w * 0.93f)
        lineTo(stemX, corner.y + bend)
        (corner + d * bend).let { quadraticTo(corner.x, corner.y, it.x, it.y) }
        lineTo(end.x, end.y)
    }
    drawPath(p, color, style = stroke)
    head(tip, angleDeg, color, stroke)
}

// Leaving a motorway: the main road carries straight on (faint); the slip road
// peels off gently to that side, as it looks from the driver's seat.
private fun DrawScope.slipRoad(left: Boolean, color: Color, stroke: Stroke) {
    val w = size.width
    val s = if (left) -1f else 1f
    val mainX = w * (0.5f - 0.1f * s)
    drawLine(color.copy(alpha = 0.4f), Offset(mainX, w * 0.95f), Offset(mainX, w * 0.08f), stroke.width * 0.8f, StrokeCap.Round)
    val end = Offset(w * (0.5f + 0.26f * s), w * 0.2f)
    val p = Path().apply {
        moveTo(mainX, w * 0.95f)
        lineTo(mainX, w * 0.66f)
        cubicTo(mainX, w * 0.46f, end.x, w * 0.46f, end.x, end.y + w * 0.06f)
        lineTo(end.x, end.y)
    }
    drawPath(p, color, style = stroke)
    head(Offset(end.x, w * 0.02f), 0.0, color, stroke)
}

private fun DrawScope.roundabout(exitBearingIn: Double, arms: List<Double>, color: Color, stroke: Stroke, ring: Float = 0.2f) {
    val w = size.width
    val c = Offset(w * 0.5f, w * 0.5f)
    val rad = w * ring
    drawCircle(color.copy(alpha = 0.45f), rad, c, style = Stroke(width = w * 0.07f))
    val exitBearing = ((exitBearingIn % 360) + 360) % 360
    // The other arms, faint: the driver can count them on the way round.
    for (a in arms) {
        if (kotlin.math.abs(((a - exitBearing + 540) % 360) - 180) < 12) continue
        val r = Math.toRadians(a)
        drawLine(
            color.copy(alpha = 0.45f),
            Offset(c.x + (rad * sin(r)).toFloat(), c.y - (rad * cos(r)).toFloat()),
            Offset(c.x + (w * 0.42f * sin(r)).toFloat(), c.y - (w * 0.42f * cos(r)).toFloat()),
            w * 0.08f, StrokeCap.Round,
        )
    }
    // Entry from the bottom, round clockwise (left side first, as in the UK), out at the exit.
    val path = Path().apply { moveTo(c.x, w * 0.97f); lineTo(c.x, c.y + rad) }
    val steps = 24
    val sweep = if (exitBearing <= 180.0) 180.0 + exitBearing else exitBearing - 180.0
    for (i in 1..steps) {
        val r = Math.toRadians(180.0 + sweep * i / steps)
        path.lineTo(c.x + (rad * sin(r)).toFloat(), c.y - (rad * cos(r)).toFloat())
    }
    val r = Math.toRadians(exitBearing)
    fun at(f: Float) = Offset(c.x + (w * f * sin(r)).toFloat(), c.y - (w * f * cos(r)).toFloat())
    at(0.34f).let { path.lineTo(it.x, it.y) }
    drawPath(path, color, style = stroke)
    arrowHead(at(0.52f), exitBearing, color, stroke.width * 2f)
}

/** A3: the roundabout as it is, the way round it, and the exit's number in the middle. */
@Composable
fun RoundaboutIcon(step: com.drivemate.app.engine.Navigation.Step, color: Color, size: Dp) {
    Box(Modifier.size(size), contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(size).semantics { contentDescription = step.text }) {
            roundabout(if (step.ringExitDeg >= 0) step.ringExitDeg else step.turnDeg, step.ringArmsDeg, color,
                Stroke(width = this.size.width * 0.1f, cap = StrokeCap.Round, join = StrokeJoin.Round), 0.25f)
        }
        Text("${step.roundaboutExit}", color = color, fontSize = (size.value * 0.3f).sp, fontWeight = FontWeight.Bold)
    }
}

/** One lane arrow for the lane row. */
@Composable
fun LaneArrow(arrows: String, use: Boolean, color: Color, dim: Color, size: Dp = 30.dp, straight: Boolean = false) {
    Canvas(Modifier.size(size)) {
        val w = this.size.width
        val stroke = Stroke(width = w * 0.11f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        // Paint the through arrow last so its shared stem stays prominent.
        val parts = arrows.split(';').sortedBy { straight && it == "through" }
        // A shared lane: one stem, set away from the side it turns to.
        val lefts = parts.count { "left" in it }
        val rights = parts.count { "right" in it }
        val stemX = w * (0.5f + 0.14f * (lefts.coerceAtMost(1) - rights.coerceAtMost(1)))
        for (p in parts) {
            val col = if (use && (!straight || p == "through")) color else dim
            val angle = when {
                p.contains("sharp_left") -> -135.0
                p.contains("slight_left") -> -40.0
                p.contains("left") -> -90.0
                p.contains("sharp_right") -> 135.0
                p.contains("slight_right") -> 40.0
                p.contains("right") -> 90.0
                p.contains("reverse") -> 180.0
                else -> 0.0
            }
            if (parts.size == 1) turn(angle, col, stroke) else branch(angle, col, stroke, stemX)
        }
    }
}
