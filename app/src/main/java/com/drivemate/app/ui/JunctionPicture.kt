package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.drivemate.app.engine.Navigation

/** There is something to see: more than one lane, and not all of them are right. */
internal fun hasJunctionPicture(l: Navigation.Lanes): Boolean = l.use.size in 2..7 && l.use.any { it } && l.use.any { !it }

/**
 * The road ahead as seen from the car, where a road leaves a fast one: every lane, and the ones to use lit up and going off to the side they
 * go. A drawing from the lanes on the map, not a picture of the place.
 */
@Composable
internal fun JunctionPicture(lanes: Navigation.Lanes, right: Boolean, motorway: Boolean) {
    val words = "Picture of the junction: use ${lanes.use.count { it }} of ${lanes.use.size} lanes, " + if (right) "going right" else "going left"
    Canvas(Modifier.fillMaxWidth().height(104.dp).clip(RoundedCornerShape(10.dp)).semantics { contentDescription = words }) {
        drawRect(Brush.verticalGradient(listOf(Color(0xFF7DB4E6), Color(0xFFD6E9F7)), endY = size.height * HORIZON), size = Size(size.width, size.height * HORIZON))
        drawRect(Color(0xFF5E8C4A), Offset(0f, size.height * HORIZON), Size(size.width, size.height * (1 - HORIZON)))
        val n = lanes.use.size
        val first = lanes.use.indexOfFirst { it }
        val last = lanes.use.indexOfLast { it } + 1
        // The road that leaves is drawn first: ours lies over its beginning.
        val off = leaving(first / n.toFloat(), last / n.toFloat(), right)
        drawPath(off, TARMAC)
        drawPath(off, Color.White, style = Stroke(2.dp.toPx()))
        drawPath(strip(0f, 1f, 1f, HORIZON), TARMAC)
        // Lit up to where they leave, then on along the way out.
        for (i in 0 until n) if (lanes.use[i]) drawPath(strip(i / n.toFloat(), (i + 1) / n.toFloat(), 1f, PART), LIT)
        drawPath(off, LIT)
        for (i in 0..n) {
            val edge = i == 0 || i == n
            val open = if (right) i == n else i == 0 // no line across the way out
            if (edge) drawLine(Color.White, at(i / n.toFloat(), 1f), at(i / n.toFloat(), if (open) PART else HORIZON), 3.dp.toPx())
            else for (k in 0 until 6) { // dashes that get shorter further off
                val y0 = depth(k / 6f)
                val y1 = depth((k + 0.5f) / 6f)
                drawLine(Color.White, at(i / n.toFloat(), y0), at(i / n.toFloat(), y1), (3 - k * 0.4f).dp.toPx())
            }
        }
        // The way to go, as an arrow over the lit lanes.
        val middle = (first + last) / 2f / n
        val side = if (right) 1f else -1f
        val a = at(middle, 0.98f)
        val b = at(middle, PART + 0.08f)
        val tip = Offset(size.width * (0.5f + side * 0.33f), size.height * 0.36f)
        val ink = if (motorway) Color(0xFF1D4ED8) else Color(0xFF00703C)
        val way = Path().apply { moveTo(a.x, a.y); quadraticTo(b.x, b.y, tip.x, tip.y) }
        drawPath(way, Color.White, style = Stroke(11.dp.toPx(), cap = StrokeCap.Round))
        drawPath(way, ink, style = Stroke(7.dp.toPx(), cap = StrokeCap.Round))
        val d = Offset(tip.x - b.x, tip.y - b.y).let { it / it.getDistance() }
        val s = 10.dp.toPx()
        val head = Path().apply {
            moveTo(tip.x + d.x * s, tip.y + d.y * s)
            lineTo(tip.x - d.y * s, tip.y + d.x * s)
            lineTo(tip.x + d.y * s, tip.y - d.x * s)
            close()
        }
        drawPath(head, Color.White, style = Stroke(4.dp.toPx()))
        drawPath(head, ink)
    }
}

private const val HORIZON = 0.24f
/** How far down the picture the way out begins. */
private const val PART = 0.56f
private val TARMAC = Color(0xFF3B424C)
private val LIT = Color(0x8022C55E)

/** Things as far apart on the road come closer together up the picture. [far]: 0 at the car, 1 at the horizon. */
private fun depth(far: Float): Float = 1f - (1f - HORIZON) * (1f - (1f - far) * (1f - far))

/** A place on the road ahead: [across] 0 to 1 from its left edge, at the height [y] of the picture (0 top, 1 bottom). */
private fun DrawScope.at(across: Float, y: Float): Offset {
    val near = (y - HORIZON) / (1f - HORIZON)
    val wide = size.width * (0.06f + 0.80f * near)
    return Offset(size.width / 2 + (across - 0.5f) * wide, size.height * y)
}

private fun DrawScope.strip(from: Float, to: Float, near: Float, far: Float) = Path().apply {
    val p = listOf(at(from, near), at(from, far), at(to, far), at(to, near))
    moveTo(p[0].x, p[0].y)
    p.drop(1).forEach { lineTo(it.x, it.y) }
    close()
}

/** The way out: from the lanes to use, bending off to its side and up towards the horizon. */
private fun DrawScope.leaving(from: Float, to: Float, right: Boolean): Path {
    val a = at(from, PART)
    val b = at(to, PART)
    val far = size.width * (0.5f + (if (right) 1 else -1) * 0.40f)
    val half = size.width * 0.035f
    val y = size.height * (HORIZON + 0.03f)
    return Path().apply {
        moveTo(a.x, a.y)
        quadraticTo(at(from, PART - 0.2f).x, size.height * (PART - 0.18f), far - half, y)
        lineTo(far + half, y)
        quadraticTo(at(to, PART - 0.2f).x, size.height * (PART - 0.10f), b.x, b.y)
        close()
    }
}
