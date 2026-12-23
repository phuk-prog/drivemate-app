package com.drivemate.app.map

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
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

    private const val NAVY = 0xFF0B1B33.toInt()
    private const val AMBER = 0xFFFFB020.toInt()
    private const val RED = 0xFFD7261E.toInt()
    private const val BLUE = 0xFF2F7BFF.toInt()

    /** Draws [kind] with its anchor at (x, y): the centre, or the point touching the road for a pin or a plate. */
    fun draw(canvas: Canvas, p: Paint, kind: Int, text: String, x: Float, y: Float, size: Float, alpha: Int, night: Boolean) {
        p.reset()
        p.isAntiAlias = true
        val save = if (alpha < 255) canvas.saveLayerAlpha(x - size * 12, y - size * 4, x + size * 12, y + size * 2, alpha) else canvas.save()
        canvas.translate(x, y)
        when (kind) {
            CAMERA -> camera(canvas, p, size)
            SIGNAL -> signal(canvas, p, size)
            HUMP -> hump(canvas, p, size)
            DESTINATION -> pin(canvas, p, size)
            NEXT_ROAD -> plate(canvas, p, text, size, night)
        }
        canvas.restoreToCount(save)
    }

    private fun Paint.fill(c: Int) = apply { style = Paint.Style.FILL; color = c }
    private fun Paint.line(c: Int, w: Float) = apply {
        style = Paint.Style.STROKE; color = c; strokeWidth = w; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
    }

    // Amber tile with a navy camera: the only amber square on the map.
    private fun camera(c: Canvas, p: Paint, s: Float) {
        val h = s / 2
        val r = RectF(-h, -h, h, h)
        c.drawRoundRect(r, s * 0.26f, s * 0.26f, p.fill(Color.WHITE))
        r.inset(s * 0.07f, s * 0.07f)
        c.drawRoundRect(r, s * 0.2f, s * 0.2f, p.fill(AMBER))
        c.drawRoundRect(RectF(-s * 0.29f, -s * 0.17f, s * 0.29f, s * 0.23f), s * 0.08f, s * 0.08f, p.fill(NAVY))
        c.drawRoundRect(RectF(-s * 0.13f, -s * 0.26f, s * 0.13f, -s * 0.1f), s * 0.05f, s * 0.05f, p.fill(NAVY))
        c.drawCircle(0f, s * 0.03f, s * 0.13f, p.fill(Color.WHITE))
        c.drawCircle(0f, s * 0.03f, s * 0.07f, p.fill(NAVY))
    }

    private fun signal(c: Canvas, p: Paint, s: Float) {
        val r = RectF(-s * 0.25f, -s * 0.5f, s * 0.25f, s * 0.5f)
        c.drawRoundRect(r, s * 0.16f, s * 0.16f, p.fill(Color.WHITE))
        r.inset(s * 0.06f, s * 0.06f)
        c.drawRoundRect(r, s * 0.12f, s * 0.12f, p.fill(NAVY))
        for ((i, col) in intArrayOf(0xFFEF4444.toInt(), AMBER, 0xFF22C55E.toInt()).withIndex())
            c.drawCircle(0f, (i - 1) * s * 0.27f, s * 0.105f, p.fill(col))
    }

    // Like the UK road sign: a red-edged triangle with the bump in it.
    private fun hump(c: Canvas, p: Paint, s: Float) {
        val t = Path().apply { moveTo(0f, -s * 0.42f); lineTo(s * 0.46f, s * 0.38f); lineTo(-s * 0.46f, s * 0.38f); close() }
        c.drawPath(t, p.line(Color.WHITE, s * 0.24f))
        c.drawPath(t, p.fill(Color.WHITE))
        c.drawPath(t, p.line(RED, s * 0.12f))
        val b = Path().apply {
            moveTo(-s * 0.25f, s * 0.24f); cubicTo(-s * 0.1f, s * 0.24f, -s * 0.12f, s * 0.03f, 0f, s * 0.03f)
            cubicTo(s * 0.12f, s * 0.03f, s * 0.1f, s * 0.24f, s * 0.25f, s * 0.24f); close()
        }
        c.drawPath(b, p.fill(NAVY))
    }

    private fun pin(c: Canvas, p: Paint, s: Float) {
        val r = s * 0.34f
        val cy = -s * 0.63f
        val t = Path().apply {
            moveTo(0f, 0f)
            cubicTo(-s * 0.08f, -s * 0.2f, -r, -s * 0.35f, -r, cy)
            arcTo(RectF(-r, cy - r, r, cy + r), 180f, 180f)
            cubicTo(r, -s * 0.35f, s * 0.08f, -s * 0.2f, 0f, 0f)
            close()
        }
        c.drawPath(t, p.line(Color.WHITE, s * 0.09f))
        c.drawPath(t, p.fill(NAVY))
        c.drawCircle(0f, cy, r * 0.58f, p.fill(Color.WHITE))
        c.drawCircle(0f, cy, r * 0.32f, p.fill(BLUE))
    }

    private fun plate(c: Canvas, p: Paint, text: String, s: Float, night: Boolean) {
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = s
        val half = p.measureText(text) / 2 + s * 0.6f
        val r = RectF(-half, -s * 2.7f, half, -s * 0.9f)
        c.drawLine(0f, 0f, 0f, -s, p.line(NAVY, s * 0.22f))
        c.drawRoundRect(r, s * 0.45f, s * 0.45f, p.fill(if (night) Color.WHITE else NAVY))
        r.inset(s * 0.1f, s * 0.1f)
        c.drawRoundRect(r, s * 0.36f, s * 0.36f, p.fill(if (night) 0xFF1F3A5F.toInt() else Color.WHITE))
        p.fill(if (night) Color.WHITE else NAVY)
        p.typeface = Typeface.DEFAULT_BOLD
        p.textSize = s
        c.drawText(text, -p.measureText(text) / 2, -s * 1.44f, p)
    }
}
