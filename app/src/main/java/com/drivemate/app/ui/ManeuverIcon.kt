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
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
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
import kotlin.math.cos
import kotlin.math.sin

/** The arrow for a step, drawn in code. Roundabouts are drawn clockwise, as in the UK. */
@Composable
fun ManeuverIcon(
    type: Maneuver, turnDeg: Double, color: Color, size: Dp = 64.dp, description: String,
    /** Roundabouts: the real arms as clock bearings (entry at 180) and the one taken; empty / -1 when unknown. */
    ringArms: List<Double> = emptyList(), ringExit: Double = -1.0,
    /** Roads to the same side that come first: drawn faint, to be counted. */ before: Int = 0,
) {
    Canvas(Modifier.size(size).semantics { contentDescription = description }) {
        val w = this.size.width
        val stroke = Stroke(width = w * 0.12f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        when (type) {
            Maneuver.Roundabout, Maneuver.MiniRoundabout ->
                roundabout(if (ringExit >= 0) ringExit else turnDeg, ringArms, color, stroke)
            Maneuver.ExitLeft, Maneuver.ExitRight -> slipRoad(type == Maneuver.ExitLeft, color, stroke)
            Maneuver.Join -> joinRoad(color, stroke)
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
                val angle = com.drivemate.app.engine.Navigation.arrowDeg(type, turnDeg)
                turn(angle, color, stroke, cornerY = if (before > 0) 0.26f else 0.42f, before = before)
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
private fun DrawScope.turn(angleDeg: Double, color: Color, stroke: Stroke, cornerY: Float = 0.42f, before: Int = 0) {
    val w = size.width
    val r = Math.toRadians(angleDeg)
    val d = Offset(sin(r).toFloat(), -cos(r).toFloat())
    val side = if (angleDeg == 0.0) 0f else if (angleDeg < 0) 1f else -1f
    // Shift sideways so the whole arrow sits in the middle; sharp turns need the corner higher up.
    val sharp = kotlin.math.abs(angleDeg) > 100
    val gentle = angleDeg != 0.0 && kotlin.math.abs(angleDeg) < 35
    val corner = if (sharp) Offset(w * (0.5f + 0.3f * side), w * 0.12f)
        else Offset(w * (0.5f + 0.16f * side * kotlin.math.abs(d.x)), w * (if (gentle) 0.5f else cornerY))
    val tip = corner + d * (w * (if (angleDeg == 0.0) 0.36f else if (sharp) 0.8f else 0.52f))
    val bend = w * 0.16f
    val end = tip - d * (stroke.width * 1.8f)
    // The roads that are not the one: short and faint, off the stem below the corner.
    if (before > 0 && angleDeg != 0.0) for (i in 0 until minOf(before, 2)) {
        val y = w * (if (before == 1) 0.66f else 0.6f + 0.23f * i)
        drawLine(color.copy(alpha = 0.45f), Offset(corner.x, y), Offset(corner.x - side * w * 0.42f, y), w * 0.1f, StrokeCap.Round)
    }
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

// Joining a motorway: its lanes go straight on (faint), and the slip road comes into them from the left, as it does in the UK.
private fun DrawScope.joinRoad(color: Color, stroke: Stroke) {
    val w = size.width
    val mainX = w * 0.64f
    drawLine(color.copy(alpha = 0.4f), Offset(mainX, w * 0.95f), Offset(mainX, w * 0.08f), stroke.width * 0.8f, StrokeCap.Round)
    val from = w * 0.26f
    val p = Path().apply {
        moveTo(from, w * 0.95f)
        lineTo(from, w * 0.78f)
        cubicTo(from, w * 0.54f, mainX, w * 0.62f, mainX, w * 0.36f)
        lineTo(mainX, w * 0.26f)
    }
    drawPath(p, color, style = stroke)
    head(Offset(mainX, w * 0.04f), 0.0, color, stroke)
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
    // Back the way it came: in on the left of that road and out on its right, side by side, or the arrow would lie on the way in.
    if (kotlin.math.abs(exitBearing - 180.0) < 20.0) {
        val apart = rad * 0.72f
        val low = c.y + rad * 0.7f
        val back = Path().apply {
            moveTo(c.x - apart, w * 0.97f); lineTo(c.x - apart, low)
            for (i in 0..24) Math.toRadians(226.0 + 268.0 * i / 24).let { lineTo(c.x + (rad * sin(it)).toFloat(), c.y - (rad * cos(it)).toFloat()) }
            lineTo(c.x + apart, w * 0.8f)
        }
        drawPath(back, color, style = stroke)
        arrowHead(Offset(c.x + apart, w), 180.0, color, stroke.width * 2f)
        return
    }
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
            LaneArrow(a, use, lanes.best.getOrElse(i) { false }, lanes.follow.getOrElse(i) { "" }, size,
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
            val stroke = Stroke(width = w * 0.12f, cap = StrokeCap.Round, join = StrokeJoin.Round)
            val dim = LaneDim
            val parts = arrows.split(';')
            fun lit(p: String) = use && (parts.size == 1 || follow.isEmpty() || p == follow)
            val ways = parts.filter { laneAngle(it) != null }
            if (ways.isEmpty()) {
                drawLine(if (use) Brand.CyanGlow else dim, Offset(w * 0.5f, w * 0.08f), Offset(w * 0.5f, w * 0.93f), stroke.width, StrokeCap.Round)
                return@inset
            }
            // A shared lane: one stem, set away from the side it turns to; the arrow to follow drawn last, on top.
            val stemX = w * (0.5f + 0.14f * (ways.count { "left" in it }.coerceAtMost(1) - ways.count { "right" in it }.coerceAtMost(1)))
            for (p in ways.sortedBy { lit(it) }) {
                val col = if (lit(p)) Brand.CyanGlow else dim
                if (ways.size == 1) turn(laneAngle(p)!!, col, stroke) else branch(laneAngle(p)!!, col, stroke, stemX)
            }
        }
    }
}
