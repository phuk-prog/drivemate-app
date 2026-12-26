package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.map.RouteMarkers
import com.drivemate.app.ui.theme.Brand
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt

/** No wider than this, so that it hides no road. */
internal val RAIL_WIDE = 28.dp
/** Any shorter and its pictures would touch: then it is not shown. */
internal val RAIL_LEAST = 184.dp

/** The rail in words, for a driver who has it read out. */
internal fun railWords(r: Navigation.Rail): String {
    val cameras = r.marks.filter { it.camera }.sumOf { it.count }
    val minutes = r.marks.filter { !it.camera }.sumOf { it.minutes }
    return "${(r.car * 100).roundToInt()}% of the way" +
        (if (cameras > 0) ", $cameras speed camera${if (cameras == 1) "" else "s"} to come" else "") +
        (if (minutes > 0) ", $minutes min of delays" else "")
}

/**
 * The whole drive on one upright line: the car (cyan) on its way up to the flag, with the speed cameras (amber) and, with live
 * traffic, the queues and their minutes (coral) still to come. The engine says where each goes ([Navigation.rail]); this only draws it.
 */
@Composable
fun RouteRail(r: Navigation.Rail, modifier: Modifier = Modifier) {
    val c = LocalDmColors.current
    val look = DriveLook.of(c.map)
    val brush = remember { android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG) }
    val marker = remember { RouteMarkers.Brush() }
    Canvas(modifier.width(RAIL_WIDE).fillMaxHeight().semantics { contentDescription = railWords(r) }) {
        val w = size.width
        val x = w / 2
        // Dark glass in every theme: the four colours are made for dark.
        drawRoundRect(look.bar.copy(alpha = 0.88f), cornerRadius = CornerRadius(x))
        drawRoundRect(look.barLine, Offset(0.5.dp.toPx(), 0.5.dp.toPx()), Size(w - 1.dp.toPx(), size.height - 1.dp.toPx()), CornerRadius(x), Stroke(1.dp.toPx()))
        val top = 15.dp.toPx()
        val low = size.height - 15.dp.toPx()
        fun y(at: Double) = (low + (top - low) * at.coerceIn(0.0, 1.0)).toFloat()
        val thick = 5.dp.toPx()
        fun piece(from: Float, to: Float, color: Color) = drawRoundRect(color, Offset(x - thick / 2, minOf(from, to)), Size(thick, maxOf(kotlin.math.abs(to - from), thick)), CornerRadius(thick / 2))
        piece(low, top, look.quiet.copy(alpha = 0.32f))
        piece(low, y(r.car), Brand.Cyan)
        for (m in r.marks) if (!m.camera) piece(y(m.from), y(m.to), Brand.Coral)
        flag(Offset(x, top), 17.dp.toPx())
        for (m in r.marks) {
            val at = Offset(x, y(m.at))
            if (m.camera) drawIntoCanvas { RouteMarkers.draw(it.nativeCanvas, marker, RouteMarkers.CAMERA, "", at.x, at.y, 23.dp.toPx(), 255, false) }
            else delay(at, m.minutes, brush)
        }
        car(Offset(x, y(r.car)))
    }
}

/** The map's own arrow, pointing up the line. */
private fun DrawScope.car(at: Offset) {
    val s = 10.dp.toPx()
    drawCircle(Color.White, 12.5.dp.toPx(), at)
    drawCircle(Brand.CyanGlow, 11.dp.toPx(), at)
    drawPath(Path().apply {
        moveTo(at.x, at.y - s * 0.75f); lineTo(at.x + s * 0.6f, at.y + s * 0.58f); lineTo(at.x, at.y + s * 0.28f); lineTo(at.x - s * 0.6f, at.y + s * 0.58f); close()
    }, Brand.Slate)
}

/** Black and white, as at the end of a race. */
private fun DrawScope.flag(at: Offset, s: Float) {
    val left = at.x - s / 2
    val up = at.y - s / 2
    drawRoundRect(Color.White, Offset(left - 1.dp.toPx(), up - 1.dp.toPx()), Size(s + 2.dp.toPx(), s + 2.dp.toPx()), CornerRadius(3.dp.toPx()))
    val q = s / 4
    for (i in 0..3) for (k in 0..3) if ((i + k) % 2 == 0) drawRect(Brand.Slate, Offset(left + i * q, up + k * q), Size(q, q))
}

/** The minutes a queue costs. Dark on coral: white would be too faint at this size. */
private fun DrawScope.delay(at: Offset, minutes: Int, p: android.graphics.Paint) {
    val s = 25.dp.toPx()
    drawRoundRect(Color.White, Offset(at.x - s / 2, at.y - s / 2), Size(s, s), CornerRadius(7.dp.toPx()))
    val i = s - 2.4.dp.toPx()
    drawRoundRect(Brand.Coral, Offset(at.x - i / 2, at.y - i / 2), Size(i, i), CornerRadius(6.dp.toPx()))
    drawIntoCanvas {
        p.reset()
        p.isAntiAlias = true
        p.typeface = android.graphics.Typeface.DEFAULT_BOLD
        p.textAlign = android.graphics.Paint.Align.CENTER
        p.color = Brand.Slate.toArgb()
        p.textSize = 13.dp.toPx()
        it.nativeCanvas.drawText(if (minutes > 99) "99+" else "$minutes", at.x, at.y + 1.5.dp.toPx(), p)
        p.textSize = 9.dp.toPx()
        it.nativeCanvas.drawText("min", at.x, at.y + 9.dp.toPx(), p)
    }
}
