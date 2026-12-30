package com.drivemate.app.map

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface

/**
 * DriveMate's own pictures for things on the road: speed cameras, traffic lights, speed bumps, the
 * destination, and the plate naming the next road. The same pictures are used on the phone's map, the
 * car's map and in the warning pill, so a driver learns them once. The numbers match the engine's MarkerKind.
 */
object RouteMarkers {
    const val CAMERA = 10
    const val SIGNAL = 11
    const val HUMP = 12
    const val DESTINATION = 13
    const val NEXT_ROAD = 14
    // Only in the warning on the driving screen, not on the map.
    const val LEVEL_CROSSING = 15
    const val SCHOOL = 16
    const val DANGER = 17
    /** On the map and in the warning: two maps disagree. */
    const val DIFFERS = 18
    /** On the map: a new speed limit, which is the text. */
    const val LIMIT = 19
    // Places round about; the text is a price.
    const val FUEL = 20
    const val PARKING = 21
    const val CHARGING = 22
    const val FOOD = 23
    const val SERVICES = 24
    /** Where a car goes into a car park. */
    const val WAY_IN = 25

    private const val NAVY = 0xFF0B1B33.toInt()
    private const val AMBER = 0xFFF59E0B.toInt()
    private const val RED = 0xFFD7261E.toInt()
    private const val BLUE = 0xFF1D4ED8.toInt()

    /** What drawing them needs, kept so that nothing is made anew for each picture. One for each thread that draws. */
    class Brush {
        internal val paint = Paint()
        internal val shape = Path()
    }

    /** Draws [kind] with its anchor at (x, y): the centre, or the point touching the road for a pin or a plate. */
    fun draw(canvas: Canvas, brush: Brush, kind: Int, text: String, x: Float, y: Float, size: Float, alpha: Int, night: Boolean) {
        val p = brush.paint
        p.reset()
        p.isAntiAlias = true
        val save = if (alpha < 255) canvas.saveLayerAlpha(x - size * 12, y - size * 4, x + size * 12, y + size * 2, alpha) else canvas.save()
        canvas.translate(x, y)
        when (kind) {
            CAMERA -> camera(canvas, p, size)
            SIGNAL -> signal(canvas, p, size)
            HUMP -> hump(canvas, p, brush.shape, size)
            DESTINATION -> pin(canvas, p, brush.shape, size)
            LEVEL_CROSSING -> levelCrossing(canvas, p, brush.shape, size)
            SCHOOL -> school(canvas, p, brush.shape, size)
            DANGER -> danger(canvas, p, brush.shape, size)
            DIFFERS -> differs(canvas, p, size)
            LIMIT -> limit(canvas, p, text, size)
            FUEL, PARKING, CHARGING, FOOD, SERVICES -> place(canvas, p, brush.shape, kind, text, size, night)
            WAY_IN -> wayIn(canvas, p, brush.shape, size)
            NEXT_ROAD -> plate(canvas, p, text, size, night)
        }
        canvas.restoreToCount(save)
    }

    private fun Paint.fill(c: Int) = apply { style = Paint.Style.FILL; color = c }
    private fun Paint.line(c: Int, w: Float) = apply {
        style = Paint.Style.STROKE; color = c; strokeWidth = w; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
    }

    /** A rounded box, [inset] smaller all round. */
    private fun Canvas.box(x0: Float, y0: Float, x1: Float, y1: Float, inset: Float, round: Float, p: Paint) =
        drawRoundRect(x0 + inset, y0 + inset, x1 - inset, y1 - inset, round, round, p)

    // Amber tile with a navy camera: the only amber square on the map.
    private fun camera(c: Canvas, p: Paint, s: Float) {
        val h = s / 2
        c.box(-h, -h, h, h, 0f, s * 0.26f, p.fill(Color.WHITE))
        c.box(-h, -h, h, h, s * 0.07f, s * 0.2f, p.fill(AMBER))
        c.box(-s * 0.29f, -s * 0.17f, s * 0.29f, s * 0.23f, 0f, s * 0.08f, p.fill(NAVY))
        c.box(-s * 0.13f, -s * 0.26f, s * 0.13f, -s * 0.1f, 0f, s * 0.05f, p.fill(NAVY))
        c.drawCircle(0f, s * 0.03f, s * 0.13f, p.fill(Color.WHITE))
        c.drawCircle(0f, s * 0.03f, s * 0.07f, p.fill(NAVY))
    }

    private fun signal(c: Canvas, p: Paint, s: Float) {
        c.box(-s * 0.25f, -s * 0.5f, s * 0.25f, s * 0.5f, 0f, s * 0.16f, p.fill(Color.WHITE))
        c.box(-s * 0.25f, -s * 0.5f, s * 0.25f, s * 0.5f, s * 0.06f, s * 0.12f, p.fill(NAVY))
        c.drawCircle(0f, -s * 0.27f, s * 0.105f, p.fill(0xFFEF4444.toInt()))
        c.drawCircle(0f, 0f, s * 0.105f, p.fill(AMBER))
        c.drawCircle(0f, s * 0.27f, s * 0.105f, p.fill(0xFF22C55E.toInt()))
    }

    // Like the UK road sign: a red-edged triangle with the bump in it.
    private fun triangle(c: Canvas, p: Paint, t: Path, s: Float) {
        t.rewind()
        t.moveTo(0f, -s * 0.42f); t.lineTo(s * 0.46f, s * 0.38f); t.lineTo(-s * 0.46f, s * 0.38f); t.close()
        c.drawPath(t, p.line(Color.WHITE, s * 0.24f))
        c.drawPath(t, p.fill(Color.WHITE))
        c.drawPath(t, p.line(RED, s * 0.12f))
    }

    // A gate: two posts and three rails.
    private fun levelCrossing(c: Canvas, p: Paint, t: Path, s: Float) {
        triangle(c, p, t, s)
        p.line(NAVY, s * 0.055f)
        for (x in listOf(-0.19f, 0f, 0.19f)) c.drawLine(x * s, s * 0.04f, x * s, s * 0.26f, p)
        for (y in listOf(0.08f, 0.2f)) c.drawLine(-s * 0.19f, y * s, s * 0.19f, y * s, p)
    }

    // Two children, one taller.
    private fun school(c: Canvas, p: Paint, t: Path, s: Float) {
        triangle(c, p, t, s)
        for ((x, top) in listOf(-0.09f to -0.04f, 0.1f to 0.05f)) {
            c.drawCircle(x * s, top * s, s * 0.055f, p.fill(NAVY))
            c.drawLine(x * s, (top + 0.09f) * s, x * s, s * 0.24f, p.line(NAVY, s * 0.09f))
        }
    }

    // A violet round with "not equal" in it: no road sign looks like it.
    private fun differs(c: Canvas, p: Paint, s: Float) {
        c.drawCircle(0f, 0f, s * 0.5f, p.fill(Color.WHITE))
        c.drawCircle(0f, 0f, s * 0.44f, p.fill(0xFF7C3AED.toInt()))
        p.line(Color.WHITE, s * 0.09f)
        c.drawLine(-s * 0.2f, -s * 0.1f, s * 0.2f, -s * 0.1f, p)
        c.drawLine(-s * 0.2f, s * 0.1f, s * 0.2f, s * 0.1f, p)
        c.drawLine(s * 0.13f, -s * 0.26f, -s * 0.13f, s * 0.26f, p)
    }

    // The sign for any other danger.
    private fun danger(c: Canvas, p: Paint, t: Path, s: Float) {
        triangle(c, p, t, s)
        c.drawLine(0f, -s * 0.08f, 0f, s * 0.12f, p.line(NAVY, s * 0.09f))
        c.drawCircle(0f, s * 0.26f, s * 0.05f, p.fill(NAVY))
    }

    private fun hump(c: Canvas, p: Paint, t: Path, s: Float) {
        triangle(c, p, t, s)
        t.rewind()
        t.moveTo(-s * 0.25f, s * 0.24f); t.cubicTo(-s * 0.1f, s * 0.24f, -s * 0.12f, s * 0.03f, 0f, s * 0.03f)
        t.cubicTo(s * 0.12f, s * 0.03f, s * 0.1f, s * 0.24f, s * 0.25f, s * 0.24f); t.close()
        c.drawPath(t, p.fill(NAVY))
    }

    private fun pin(c: Canvas, p: Paint, t: Path, s: Float) {
        val r = s * 0.34f
        val cy = -s * 0.63f
        t.rewind()
        t.moveTo(0f, 0f)
        t.cubicTo(-s * 0.08f, -s * 0.2f, -r, -s * 0.35f, -r, cy)
        t.arcTo(-r, cy - r, r, cy + r, 180f, 180f, false)
        t.cubicTo(r, -s * 0.35f, s * 0.08f, -s * 0.2f, 0f, 0f)
        t.close()
        c.drawPath(t, p.line(Color.WHITE, s * 0.09f))
        c.drawPath(t, p.fill(NAVY))
        c.drawCircle(0f, cy, r * 0.58f, p.fill(Color.WHITE))
        c.drawCircle(0f, cy, r * 0.32f, p.fill(BLUE))
    }

    // As the sign at the roadside.
    private fun limit(c: Canvas, p: Paint, text: String, s: Float) {
        c.drawCircle(0f, 0f, s * 0.5f, p.fill(Color.WHITE))
        c.drawCircle(0f, 0f, s * 0.4f, p.line(RED, s * 0.12f))
        words(c, p, text, s * (if (text.length > 2) 0.34f else 0.46f), 0f, 0xFF111111.toInt())
    }

    private fun words(c: Canvas, p: Paint, text: String, size: Float, y: Float, colour: Int, x: Float = 0f) {
        p.fill(colour)
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = size
        c.drawText(text, x - p.measureText(text) / 2, y + size * 0.36f, p)
    }

    /** A blue square with a P and an arrow that goes in: square, so that it is not mistaken for a car park's round P. */
    private fun wayIn(c: Canvas, p: Paint, t: Path, s: Float) {
        c.box(-s * 0.62f, -s * 0.42f, s * 0.62f, s * 0.42f, 0f, s * 0.14f, p.fill(Color.WHITE))
        c.box(-s * 0.55f, -s * 0.35f, s * 0.55f, s * 0.35f, 0f, s * 0.09f, p.fill(BLUE))
        words(c, p, "P", s * 0.56f, 0f, Color.WHITE, -s * 0.24f)
        t.rewind()
        t.moveTo(s * 0.02f, 0f); t.lineTo(s * 0.4f, 0f); t.moveTo(s * 0.24f, -s * 0.16f); t.lineTo(s * 0.41f, 0f); t.lineTo(s * 0.24f, s * 0.16f)
        c.drawPath(t, p.line(Color.WHITE, s * 0.08f))
    }

    // A round badge, its colour that of the button for it on Home.
    private fun place(c: Canvas, p: Paint, t: Path, kind: Int, text: String, s: Float, night: Boolean) {
        val colour = when (kind) { FUEL -> 0xFFB45309.toInt(); PARKING -> BLUE; CHARGING -> 0xFF047857.toInt(); FOOD -> 0xFF9D174D.toInt(); else -> 0xFF0B3C9A.toInt() }
        c.drawCircle(0f, 0f, s * 0.5f, p.fill(Color.WHITE))
        c.drawCircle(0f, 0f, s * 0.43f, p.fill(colour))
        when (kind) {
            PARKING -> words(c, p, "P", s * 0.56f, 0f, Color.WHITE)
            CHARGING -> {
                t.rewind()
                t.moveTo(s * 0.06f, -s * 0.28f); t.lineTo(-s * 0.17f, s * 0.05f); t.lineTo(-s * 0.02f, s * 0.05f)
                t.lineTo(-s * 0.07f, s * 0.28f); t.lineTo(s * 0.17f, -s * 0.07f); t.lineTo(s * 0.02f, -s * 0.07f); t.close()
                c.drawPath(t, p.fill(Color.WHITE))
            }
            FUEL -> {
                c.box(-s * 0.19f, -s * 0.25f, s * 0.08f, s * 0.24f, 0f, s * 0.05f, p.fill(Color.WHITE))
                c.box(-s * 0.13f, -s * 0.18f, s * 0.02f, -s * 0.03f, 0f, s * 0.02f, p.fill(colour))
                p.line(Color.WHITE, s * 0.055f)
                c.drawLine(s * 0.08f, s * 0.02f, s * 0.17f, s * 0.08f, p)
                c.drawLine(s * 0.17f, s * 0.08f, s * 0.17f, -s * 0.14f, p)
                c.drawLine(s * 0.17f, -s * 0.14f, s * 0.1f, -s * 0.21f, p)
            }
            else -> { // a knife and a fork
                p.line(Color.WHITE, s * 0.07f)
                c.drawLine(-s * 0.12f, -s * 0.24f, -s * 0.12f, s * 0.24f, p)
                c.drawLine(s * 0.12f, -s * 0.02f, s * 0.12f, s * 0.24f, p)
                p.line(Color.WHITE, s * 0.045f)
                for (x in 0..2) c.drawLine(s * (0.04f + 0.08f * x), -s * 0.24f, s * (0.04f + 0.08f * x), -s * 0.06f, p)
                c.drawLine(s * 0.04f, -s * 0.05f, s * 0.2f, -s * 0.05f, p)
            }
        }
        if (text.isEmpty()) return
        val size = s * 0.42f
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = size
        val half = p.measureText(text) / 2 + size * 0.35f
        c.box(-half, s * 0.52f, half, s * 1.08f, 0f, s * 0.14f, p.fill(if (night) 0xFF0B1B33.toInt() else Color.WHITE))
        words(c, p, text, size, s * 0.8f, if (night) Color.WHITE else NAVY)
    }

    /** The number of a motorway junction, white on black as on the signs. (x, y) is the middle. */
    fun junction(c: Canvas, p: Paint, text: String, s: Float, alpha: Int) {
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = s
        val half = p.measureText(text) / 2 + s * 0.35f
        c.drawRoundRect(-half, -s * 0.72f, half, s * 0.5f, s * 0.2f, s * 0.2f, p.fill(0xFF101418.toInt()).apply { this.alpha = alpha })
        c.drawText(text, -p.measureText(text) / 2, s * 0.35f, p.fill(Color.WHITE).apply { this.alpha = alpha })
    }

    private fun plate(c: Canvas, p: Paint, text: String, s: Float, night: Boolean) {
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = s
        val half = p.measureText(text) / 2 + s * 0.6f
        c.drawLine(0f, 0f, 0f, -s, p.line(NAVY, s * 0.22f))
        c.box(-half, -s * 2.7f, half, -s * 0.9f, 0f, s * 0.45f, p.fill(if (night) Color.WHITE else NAVY))
        c.box(-half, -s * 2.7f, half, -s * 0.9f, s * 0.1f, s * 0.36f, p.fill(if (night) 0xFF1F3A5F.toInt() else Color.WHITE))
        p.fill(if (night) Color.WHITE else NAVY)
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = s
        c.drawText(text, -p.measureText(text) / 2, -s * 1.44f, p)
    }
}
