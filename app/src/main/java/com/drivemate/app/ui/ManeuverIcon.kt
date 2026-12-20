package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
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
import androidx.compose.ui.unit.dp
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
        val stroke = Stroke(width = w * 0.11f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        when (type) {
            Maneuver.Roundabout, Maneuver.MiniRoundabout ->
                roundabout(if (ringExit >= 0) ringExit else turnDeg, ringArms, color, stroke)
            Maneuver.ExitLeft, Maneuver.ExitRight -> slipRoad(type == Maneuver.ExitLeft, color, stroke)
            Maneuver.UTurn -> {
                val p = Path().apply {
                    moveTo(w * 0.62f, w * 0.92f); lineTo(w * 0.62f, w * 0.40f)
                    cubicTo(w * 0.62f, w * 0.12f, w * 0.22f, w * 0.12f, w * 0.22f, w * 0.40f); lineTo(w * 0.22f, w * 0.62f)
                }
                drawPath(p, color, style = stroke)
                head(Offset(w * 0.22f, w * 0.68f), 180.0, color, stroke)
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

private fun DrawScope.head(tip: Offset, bearingDeg: Double, color: Color, stroke: Stroke) {
    val w = size.width
    val r = Math.toRadians(bearingDeg)
    val back = w * 0.17f
    fun pt(a: Double) = Offset(tip.x - (back * sin(r + a)).toFloat(), tip.y + (back * cos(r + a)).toFloat())
    drawPath(Path().apply { moveTo(pt(0.6).x, pt(0.6).y); lineTo(tip.x, tip.y); lineTo(pt(-0.6).x, pt(-0.6).y) }, color, style = stroke)
}

private fun DrawScope.turn(angleDeg: Double, color: Color, stroke: Stroke) {
    val w = size.width
    val corner = Offset(w * 0.5f, w * 0.48f)
    val r = Math.toRadians(angleDeg)
    val len = w * 0.34f
    val end = Offset(corner.x + (len * sin(r)).toFloat(), corner.y - (len * cos(r)).toFloat())
    drawPath(Path().apply { moveTo(w * 0.5f, w * 0.94f); lineTo(corner.x, corner.y); lineTo(end.x, end.y) }, color, style = stroke)
    head(end, angleDeg, color, stroke)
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
    head(end, 0.0, color, stroke)
}

private fun DrawScope.roundabout(exitBearingIn: Double, arms: List<Double>, color: Color, stroke: Stroke) {
    val w = size.width
    val c = Offset(w * 0.5f, w * 0.5f)
    val rad = w * 0.2f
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
    val out = Offset(c.x + (w * 0.44f * sin(r)).toFloat(), c.y - (w * 0.44f * cos(r)).toFloat())
    path.lineTo(out.x, out.y)
    drawPath(path, color, style = stroke)
    head(out, exitBearing, color, stroke)
}

/** One lane arrow for the lane row. */
@Composable
fun LaneArrow(arrows: String, use: Boolean, color: Color, dim: Color, size: Dp = 30.dp, straight: Boolean = false) {
    Canvas(Modifier.size(size)) {
        val w = this.size.width
        val stroke = Stroke(width = w * 0.12f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        // Paint the through arrow last so its shared stem stays prominent.
        val parts = arrows.split(';').sortedBy { straight && it == "through" }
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
            val corner = Offset(w * 0.5f, w * 0.5f)
            val r = Math.toRadians(angle)
            val end = Offset(corner.x + (w * 0.32f * sin(r)).toFloat(), corner.y - (w * 0.32f * cos(r)).toFloat())
            drawPath(Path().apply { moveTo(w * 0.5f, w * 0.95f); lineTo(corner.x, corner.y); lineTo(end.x, end.y) }, col, style = stroke)
            head(end, angle, col, stroke)
        }
    }
}
