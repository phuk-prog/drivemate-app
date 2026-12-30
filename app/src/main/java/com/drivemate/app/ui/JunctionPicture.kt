package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.ui.theme.LocalDmColors

/** There is something to see: more than one lane, and not all of them are right. */
internal fun hasJunctionPicture(l: Navigation.Lanes): Boolean = l.use.size in 2..7 && l.use.any { it } && l.use.any { !it }

/** The picture that helps at a hard junction, if any does. */
internal enum class JunctionLook { /** The lanes seen from the car, some of them leaving. */ Lanes, /** The roads from above, where one parts into three or more. */ Arms, /** A roundabout with so many exits that the small ring on the card is hard to read. */ Ring }

/** The same all the way in: from what the junction is, never from where the car is. */
internal fun junctionLook(step: Navigation.Step): JunctionLook? {
    val side = step.type == Navigation.Maneuver.ExitLeft || step.type == Navigation.Maneuver.ExitRight || step.type == Navigation.Maneuver.KeepLeft || step.type == Navigation.Maneuver.KeepRight
    return when {
        side && step.lanes?.let(::hasJunctionPicture) == true -> JunctionLook.Lanes
        step.branches.size in 3..5 && step.type != Navigation.Maneuver.Continue && step.type != Navigation.Maneuver.Roundabout && separateArms(step) -> JunctionLook.Arms
        step.type == Navigation.Maneuver.Roundabout && step.roundaboutExit > 0 && step.ringArmsDeg.size >= 5 -> JunctionLook.Ring
        else -> null
    }
}

@Composable
internal fun JunctionLookBox(look: JunctionLook, step: Navigation.Step) = when (look) {
    JunctionLook.Lanes -> JunctionPicture(step.lanes!!, right = step.type == Navigation.Maneuver.ExitRight || step.type == Navigation.Maneuver.KeepRight)
    JunctionLook.Arms -> ArmsPicture(step)
    JunctionLook.Ring -> Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) { RoundaboutIcon(step, DriveLook.of(LocalDmColors.current.map).ink, 150.dp) }
}

/** Where a road parts into three or more: each at its own angle, seen from above, the way to take lit up. */
@Composable
private fun ArmsPicture(step: Navigation.Step) {
    val arms = forkAngles(step)
    Canvas(Modifier.fillMaxWidth().height(124.dp).clip(RoundedCornerShape(10.dp)).semantics { contentDescription = "Picture of the junction: ${arms.size} roads. ${step.text}" }) {
        drawRect(GRASS)
        val wide = 24.dp.toPx()
        val h = size.height
        // Up the road, round a curve and away: [far] long after the curve.
        fun way(deg: Double, far: Float): Triple<Path, Offset, Double> {
            var x = size.width / 2
            var y = h * 0.74f
            val p = Path().apply { moveTo(x, h + wide); lineTo(x, y) }
            val n = 16
            for (i in 1..n) {
                val a = Math.toRadians(deg * (i - 0.5) / n)
                x += (kotlin.math.sin(a) * h * 0.34 / n).toFloat(); y -= (kotlin.math.cos(a) * h * 0.34 / n).toFloat()
                p.lineTo(x, y)
            }
            val a = Math.toRadians(deg)
            x += (kotlin.math.sin(a) * far).toFloat(); y -= (kotlin.math.cos(a) * far).toFloat()
            p.lineTo(x, y)
            return Triple(p, Offset(x, y), deg)
        }
        val roads = arms.map { way(it.first, h * 3) }
        fun pen(w: Float) = Stroke(w, cap = StrokeCap.Round, join = StrokeJoin.Round)
        for (r in roads) drawPath(r.first, Color.White, style = pen(wide + 5.dp.toPx())) // all the edges first, so that none lies over a road
        for (r in roads) drawPath(r.first, TARMAC, style = pen(wide))
        val mine = way(arms.first { it.second }.first, h * 0.1f)
        routeArrow(mine.first, mine.second, mine.third, 9.dp.toPx())
    }
}

/** The way to take, over a picture of the road: blue with a white edge, as on the map. */
private fun DrawScope.routeArrow(path: Path, end: Offset, deg: Double, wide: Float) {
    val a = Math.toRadians(deg)
    val d = Offset(kotlin.math.sin(a).toFloat(), -kotlin.math.cos(a).toFloat())
    val n = Offset(-d.y, d.x)
    val head = Path().apply {
        (end + d * (wide * 1.9f)).let { moveTo(it.x, it.y) }
        (end - d * (wide * 0.35f) + n * (wide * 1.35f)).let { lineTo(it.x, it.y) }
        end.let { lineTo(it.x, it.y) }
        (end - d * (wide * 0.35f) - n * (wide * 1.35f)).let { lineTo(it.x, it.y) }
        close()
    }
    val edge = wide * 0.55f
    drawPath(path, Color.White, style = Stroke(wide + edge, cap = StrokeCap.Round, join = StrokeJoin.Round))
    drawPath(head, Color.White, style = Stroke(edge + wide * 0.3f, join = StrokeJoin.Round))
    drawPath(path, ROUTE, style = Stroke(wide, cap = StrokeCap.Round, join = StrokeJoin.Round))
    drawPath(head, ROUTE)
    drawPath(head, ROUTE, style = Stroke(wide * 0.3f, join = StrokeJoin.Round))
}

/**
 * The road ahead as seen from the car, where a road leaves a fast one: every lane at its true width, the way out curving off to its side, and
 * the way to go lying on the road. A drawing from the lanes on the map, not a picture of the place.
 *
 * Everything is laid out flat in metres ([Ground]: across from the middle of the road, and ahead of the car) and then seen in perspective.
 */
@Composable
internal fun JunctionPicture(lanes: Navigation.Lanes, right: Boolean) {
    val words = "Picture of the junction: use ${lanes.use.count { it }} of ${lanes.use.size} lanes, " + if (right) "going right" else "going left"
    Canvas(Modifier.fillMaxWidth().height(132.dp).clip(RoundedCornerShape(10.dp)).semantics { contentDescription = words }) {
        val sky = size.height * SKY
        drawRect(Brush.verticalGradient(listOf(Color(0xFF8DBDE8), Color(0xFFDCEBF7)), endY = sky), size = Size(size.width, sky))
        drawRect(GRASS, Offset(0f, sky), Size(size.width, size.height - sky))
        val n = lanes.use.size
        val first = lanes.use.indexOfFirst { it }
        val last = lanes.use.indexOfLast { it } + 1
        val side = if (right) 1f else -1f
        val mid = n / 2f
        // A lane that also goes straight on is still there past the way out.
        val stay = (0 until n).filter { !lanes.use[it] || "through" in lanes.arrows[it].split(';') }
        // Where the others do not go straight on either, the road splits: both sides bend.
        val split = stay.none { lanes.arrows[it].split(';').any { a -> a == "through" || a == "none" || a.isBlank() } }
        val ground = Ground(size.width, size.height, n)
        val out = { z: Float -> side * SLOPE * bend(z) }
        val on = { z: Float -> if (split) -side * SLOPE * 0.55f * bend(z) else 0f }
        fun edge(i: Int, off: (Float) -> Float, from: Float, to: Float): List<Offset> = (0..40).map { k ->
            val z = from * Math.pow((to / from).toDouble(), k / 40.0).toFloat()
            ground.at((i - mid) * LANE + off(z), z)
        }
        fun road(a: Int, b: Int, off: (Float) -> Float, ink: Color) {
            val l = edge(a, off, NEAR, FAR); val r = edge(b, off, NEAR, FAR)
            drawPath(Path().apply { moveTo(l[0].x, l[0].y); l.drop(1).forEach { lineTo(it.x, it.y) }; r.asReversed().forEach { lineTo(it.x, it.y) }; close() }, ink)
        }
        fun rule(i: Int, off: (Float) -> Float, from: Float) { // a solid white line, thinner further off
            val p = edge(i, off, from, FAR)
            p.zipWithNext().forEachIndexed { k, (a, b) -> drawLine(Color.White, a, b, (3.2f - 2.2f * k / 40).dp.toPx(), StrokeCap.Round) }
        }
        fun dashes(i: Int, off: (Float) -> Float, to: Float) {
            var z = NEAR
            while (z < to) {
                drawLine(Color.White, ground.at((i - mid) * LANE + off(z), z), ground.at((i - mid) * LANE + off(z + 1.6f), z + 1.6f), maxOf(0.8f, 22f / z).dp.toPx())
                z += 4f
            }
        }
        // Where the two are clear of each other: at once, or later where they share lanes to begin with.
        val shared = stay.count { lanes.use[it] } * LANE + 0.25f
        val parted = (0..200).map { PARTS + it * 0.2f }.first { kotlin.math.abs(out(it) - on(it)) >= shared || it > 48f }
        val a = stay.first(); val b = stay.last() + 1
        road(a, b, on, TARMAC)
        road(first, last, out, TARMAC)
        road(first, last, out, LIT)
        // The outside edges all the way; the two that meet between the roads only from where they part.
        rule(if (right) a else b, on, NEAR)
        rule(if (right) last else first, out, NEAR)
        rule(if (right) b else a, on, parted)
        rule(if (right) first else last, out, parted)
        for (i in a + 1 until b) dashes(i, on, if (i in first + 1 until last) PARTS - 1.6f else 60f)
        for (i in first + 1 until last) dashes(i, out, 60f)
        val between = if (right) first else last
        if (between !in a + 1 until b) dashes(between, on, parted - 1f)
        // The way to go, in the middle of the lanes to use.
        val x = ((first + last) / 2f - mid) * LANE
        val route = (0..30).map { k -> (NEAR + (TIP - NEAR) * k / 30f).let { z -> ground.at(x + out(z), z) } }
        val path = Path().apply { moveTo(route[0].x, route[0].y); route.drop(1).forEach { lineTo(it.x, it.y) } }
        val (p, q) = route[route.size - 3] to route.last()
        routeArrow(path, q, Math.toDegrees(kotlin.math.atan2((q.x - p.x).toDouble(), (p.y - q.y).toDouble())), 9.dp.toPx())
    }
}

/** Seen from above the road: things twice as far away are half as wide, and half as far below the horizon. */
private class Ground(private val w: Float, private val h: Float, lanes: Int) {
    private val scale = w * 0.80f * NEAR / (maxOf(lanes, 3) * LANE)
    fun at(x: Float, z: Float) = Offset(w / 2 + x * scale / z, h * SKY + h * (1.04f - SKY) * NEAR / z)
}

/** How far to the side a road that leaves has got: a gentle curve first, then straight. */
private fun bend(z: Float): Float {
    val d = (z - PARTS).coerceAtLeast(0f)
    return if (d < CURVE) d * d / (2 * CURVE) else d - CURVE / 2
}

private const val LANE = 3.65f
/** The bottom of the picture, where the roads part, how long the curve is, where the arrow ends and where the road ends: metres ahead. */
private const val NEAR = 8f
private const val PARTS = 10f
private const val CURVE = 9f
private const val TIP = 24f
private const val FAR = 400f
private const val SLOPE = 0.85f
private const val SKY = 0.17f
private val TARMAC = Color(0xFF3B424C)
private val GRASS = Color(0xFF6E9B5A)
private val LIT = Color(0x5522D3EE)
private val ROUTE = Color(0xFF1D5FE0)
