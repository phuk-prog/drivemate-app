package com.drivemate.app.map

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path

/** A street's name along its bend. One for each thread that draws. */
internal class CurvedName {
    private val path = Path()

    /**
     * [s], [w] wide, with its middle at the canvas's own middle. [curve]: how far its ends lie below the middle, in halves of its width (the
     * engine's ScreenLabel::curve); 0: straight.
     */
    fun draw(canvas: Canvas, s: String, w: Float, size: Float, curve: Float, paint: Paint, halo: Paint) {
        val down = size * 0.35f
        if (curve == 0f) {
            canvas.drawText(s, -w / 2, down, halo)
            canvas.drawText(s, -w / 2, down, paint)
            return
        }
        // A little longer than the words at both ends, so that no letter falls off it.
        val half = w / 2 * 1.12f
        val end = curve * half * 1.12f
        path.rewind()
        path.moveTo(-half, end)
        path.quadTo(0f, -end, half, end)
        val long = 2 * half * (1 + 2 * (end / half) * (end / half) / 3)
        canvas.drawTextOnPath(s, path, (long - w) / 2, down, halo)
        canvas.drawTextOnPath(s, path, (long - w) / 2, down, paint)
    }
}
