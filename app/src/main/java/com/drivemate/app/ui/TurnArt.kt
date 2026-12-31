package com.drivemate.app.ui

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PorterDuff
import android.graphics.PorterDuffXfermode
import android.graphics.RectF
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.sin

/**
 * Every arrow of the app: the turn card, the lanes, the windscreen and the car's own screen all draw from here, so they look the same.
 * Each way is one smooth line: up the road, round a real curve, and out in the direction the driver goes. The roads not to take are
 * faint, with a gap round the way to take so that the two never run into each other. Drawn in units of 1/100 of the size.
 */
internal object TurnArt {
    private const val WIDE = 13f
    private const val GAP = 7f

    /** A line with a direction at its end, where the head goes. */
    private class Way(var x: Double, var y: Double, var deg: Double = 0.0) {
        val path = Path().apply { moveTo(x.toFloat(), y.toFloat()) }

        fun ahead(d: Double) = apply {
            x += d * sin(Math.toRadians(deg)); y -= d * cos(Math.toRadians(deg))
            path.lineTo(x.toFloat(), y.toFloat())
        }

        /** Round to the direction [to] on a circle of radius [r]. */
        fun round(to: Double, r: Double) = apply {
            val turn = to - deg
            val n = (abs(turn) / 4).toInt() + 1
            val step = turn / n
            repeat(n) {
                deg += step / 2
                ahead(2 * r * sin(Math.toRadians(abs(step) / 2)))
                deg += step / 2
            }
        }
    }

    private class Strand(val way: Way, val color: Int, val head: Boolean, val wide: Float = WIDE)

    private fun radius(deg: Double) = when { abs(deg) <= 38 -> 60.0; abs(deg) <= 62 -> 38.0; abs(deg) <= 105 -> 25.0; else -> 13.0 }

    /** How far up the road the curve begins. */
    private fun stem(deg: Double) = when { abs(deg) <= 38 -> 20.0; abs(deg) <= 62 -> 26.0; abs(deg) <= 105 -> 34.0; else -> 60.0 }

    private fun arm(deg: Double, from: Double, on: Double) =
        if (abs(deg) < 1) Way(0.0, 0.0).ahead(from + on + 14) else Way(0.0, 0.0).ahead(from).round(deg, radius(deg)).ahead(on)

    /** How far on after the curve: further where another road has to be seen beside it. */
    private fun on(deg: Double, beside: Boolean) = when { abs(deg) < 1 -> 14.0; abs(deg) > 105 -> 26.0; beside -> 24.0; else -> 11.0 }

    /** A solid head with its point [way]'s end and a little on; the back is drawn in, and the corners are round. */
    private fun head(way: Way, k: Float = 1f): Path {
        val s = sin(Math.toRadians(way.deg)); val c = -cos(Math.toRadians(way.deg))
        fun at(on: Double, out: Double) = Pair((way.x + k * (on * s - out * c)).toFloat(), (way.y + k * (on * c + out * s)).toFloat())
        return Path().apply {
            at(21.0, 0.0).let { moveTo(it.first, it.second) }
            at(-7.0, 17.5).let { lineTo(it.first, it.second) }
            at(-3.0, 0.0).let { lineTo(it.first, it.second) }
            at(-7.0, -17.5).let { lineTo(it.first, it.second) }
            close()
        }
    }

    private fun line(color: Int, wide: Float) = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        this.color = color; style = Paint.Style.STROKE; strokeWidth = wide; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
    }

    private fun solid(c: Canvas, p: Path, color: Int, more: Float = 5f) = c.drawPath(p, line(color, more).apply { style = Paint.Style.FILL_AND_STROKE })

    fun faint(color: Int) = (color and 0xFFFFFF) or ((((color ushr 24) * 0.42f).toInt()) shl 24)

    /** All of it, as large as fits, in the middle. The last of [all] is the way to take; [gap] keeps the others clear of it. */
    private fun draw(c: Canvas, w: Float, h: Float, all: List<Strand>, gap: Boolean) {
        val box = RectF(); val one = RectF()
        all.forEachIndexed { i, s ->
            s.way.path.computeBounds(one, true); one.inset(-s.wide / 2, -s.wide / 2)
            if (i == 0) box.set(one) else box.union(one)
            if (s.head) { head(s.way).computeBounds(one, true); one.inset(-2.5f, -2.5f); box.union(one) }
        }
        val u = 100f / w
        val scale = minOf(97f / box.width(), h * u * 0.97f / box.height(), 1.12f) / u
        c.save()
        c.translate(w / 2 - box.centerX() * scale, h / 2 - box.centerY() * scale)
        c.scale(scale, scale)
        val mine = all.last()
        val layer = if (gap && all.size > 1) c.saveLayer(null, null) else -1
        for (s in all.dropLast(1)) {
            c.drawPath(s.way.path, line(s.color, s.wide))
            if (s.head) solid(c, head(s.way), s.color)
        }
        if (layer >= 0) {
            val rub = PorterDuffXfermode(PorterDuff.Mode.CLEAR)
            c.drawPath(mine.way.path, line(-1, mine.wide + GAP).apply { xfermode = rub })
            if (mine.head) c.drawPath(head(mine.way), line(-1, 5f + GAP).apply { style = Paint.Style.FILL_AND_STROKE; xfermode = rub })
            c.restoreToCount(layer)
        }
        c.drawPath(mine.way.path, line(mine.color, mine.wide))
        if (mine.head) solid(c, head(mine.way), mine.color)
        c.restore()
    }

    /** One road into several: [route] the way to take, [others] faint, all in degrees from straight on. [before]: roads to the same side that come first. */
    fun fork(c: Canvas, size: Float, color: Int, route: Double, others: List<Double> = emptyList(), before: Int = 0) {
        val dim = faint(color)
        val n = before.coerceIn(0, 2)
        val from = if (n == 0) maxOf(stem(route), if (others.isEmpty()) 0.0 else 26.0) else 26.0 + 21 * n
        val all = ArrayList<Strand>()
        for (o in others) all += Strand(arm(o, from, if (abs(o) < 1) 46.0 else 34.0), dim, false, 12f)
        val side = if (route < 0) -90.0 else 90.0
        for (i in 0 until n) all += Strand(Way(0.0, 0.0).ahead(4.0 + 21 * i).round(side, 10.0).ahead(26.0), dim, false, 11f)
        all += Strand((if (n > 0) Way(0.0, 0.0).ahead(from).round(route, minOf(radius(route), 16.0)).ahead(14.0) else arm(route, from, on(route, others.isNotEmpty()))), color, true)
        draw(c, size, size, all, gap = true)
    }

    /** From a slip road on the left into the road that is there. */
    private fun join(c: Canvas, size: Float, color: Int) {
        val mine = Way(0.0, 0.0, 50.0).ahead(20.0).round(0.0, 38.0).ahead(12.0)
        draw(c, size, size, listOf(Strand(Way(mine.x, 6.0).ahead(6.0 - mine.y + 10), faint(color), false, 12f), Strand(mine, color, true)), gap = true)
    }

    /** UK: across to the right and back. */
    private fun back(c: Canvas, size: Float, color: Int) =
        draw(c, size, size, listOf(Strand(Way(0.0, 0.0).ahead(48.0).round(180.0, 19.0).ahead(12.0), color, true)), gap = false)

    /** Several arrows on one lane: they part from one stem; the last is on top. */
    fun lane(c: Canvas, w: Float, h: Float, ways: List<Pair<Double, Int>>) =
        draw(c, w, h, ways.map { (deg, ink) -> Strand(if (abs(deg) > 170) Way(0.0, 0.0).ahead(40.0).round(180.0, 14.0).ahead(8.0) else arm(deg, if (ways.size > 1) 26.0 else stem(deg), on(deg, false)), ink, true) }, gap = false)

    /**
     * The ways out that are passed, as clock bearings with the way in at 180: every one that is counted, so that the picture and the number
     * agree. One close to the way in, to ours or to another is drawn a little further round, [apart] degrees if there is room for it.
     * [arms] is in the order they are met, ours the last.
     */
    internal fun passedArms(arms: List<Double>, exit: Double, apart: Double): List<Double> {
        if (arms.size < 2) return emptyList()
        fun round(a: Double) = ((a - 180) % 360 + 360) % 360
        val whole = round(exit).let { if (it < 20) 360.0 else it }
        val at = arms.dropLast(1).map { a -> round(a).let { if (it > whole) 0.0 else it } }.toDoubleArray()
        val gap = minOf(apart, whole / (at.size + 1))
        for (i in at.indices) at[i] = maxOf(at[i], if (i == 0) gap else at[i - 1] + gap)
        for (i in at.indices.reversed()) at[i] = minOf(at[i], if (i == at.size - 1) whole - gap else at[i + 1] - gap)
        return at.map { (it + 180) % 360 }
    }

    /**
     * A roundabout, gone round clockwise from the bottom. [out]: the way out as a clock bearing (straight on 0, right 90, back 180).
     * [arms]: the other roads, faint, to be counted. [ring]: its radius.
     */
    fun roundabout(c: Canvas, size: Float, color: Int, out: Double, arms: List<Double>, ring: Double = 24.0) {
        val exit = ((out % 360) + 360) % 360
        val dim = faint(color)
        fun x(deg: Double, r: Double) = (50 + r * sin(Math.toRadians(deg))).toFloat()
        fun y(deg: Double, r: Double) = (50 - r * cos(Math.toRadians(deg))).toFloat()
        val round = abs(exit - 180) < 20
        val sweep = if (round) 360.0 else if (exit <= 180) 180 + exit else exit - 180
        val route = Path()
        val end: Way
        fun along(from: Double, to: Double) { var a = from; while (a < to) { route.lineTo(x(a, ring), y(a, ring)); a += 3 }; route.lineTo(x(to, ring), y(to, ring)) }
        if (round) {
            // In on the left of that road and out on its right, side by side.
            val apart = 13.0
            val low = 50 + ring + 6
            route.moveTo((50 - apart).toFloat(), 98f); route.lineTo((50 - apart).toFloat(), low.toFloat())
            route.quadTo((50 - apart).toFloat(), (50 + ring * 0.86).toFloat(), x(222.0, ring), y(222.0, ring))
            along(222.0, 498.0)
            route.quadTo((50 + apart).toFloat(), (50 + ring * 0.86).toFloat(), (50 + apart).toFloat(), low.toFloat())
            end = Way(50 + apart, low + 1, 180.0)
        } else {
            // Curving onto the ring and off it again, as a car does.
            val ease = minOf(24.0, sweep / 2 - 1)
            route.moveTo(50f, 98f); route.lineTo(50f, (50 + ring + 9).toFloat())
            route.quadTo(50f, (50 + ring).toFloat(), x(180 + ease, ring), y(180 + ease, ring))
            along(180 + ease, 180 + sweep - ease)
            route.quadTo(x(exit, ring), y(exit, ring), x(exit, ring + 9), y(exit, ring + 9))
            end = Way(x(exit, ring + 10).toDouble(), y(exit, ring + 10).toDouble(), exit)
        }
        c.save()
        // A little smaller, so that a head to any side stays inside.
        c.scale(size / 104f, size / 104f); c.translate(2f, 0f)
        val layer = c.saveLayer(null, null)
        if (!round) c.drawCircle(50f, 50f, ring.toFloat(), line(dim, 9f))
        for (a in passedArms(arms, exit, if (round) 34.0 else 27.0))
            c.drawLine(x(a, ring + 4.5), y(a, ring + 4.5), x(a, 48.0), y(a, 48.0), line(dim, 9f).apply { strokeCap = Paint.Cap.BUTT })
        val rub = PorterDuffXfermode(PorterDuff.Mode.CLEAR)
        c.drawPath(route, line(-1, 11f + 4f).apply { strokeCap = Paint.Cap.BUTT; xfermode = rub })
        c.drawPath(head(end, 0.8f), line(-1, 4f + 4f).apply { style = Paint.Style.FILL_AND_STROKE; xfermode = rub })
        c.restoreToCount(layer)
        c.drawPath(route, line(color, 11f))
        solid(c, head(end, 0.8f), color, 4f)
        c.restore()
    }

    /**
     * A roundabout with its lanes, and the one that leads from the way in to the way out. [inLane] of [entry] and [outLane] are counted from the
     * left, as a driver does: the outer lane is the first. On the way round it moves out as the lanes outside it leave.
     */
    fun ringLanes(c: Canvas, size: Float, road: Int, paint: Int, way: Int, out: Double, arms: List<Double>, inLane: Int, outLane: Int, entry: Int, most: Int) {
        val n = maxOf(most, entry, inLane, outLane).coerceIn(2, 6)
        val w = minOf(8.0, 27.0 / n)
        val outer = 37.0
        val exit = ((out % 360) + 360) % 360
        val sweep = (if (exit <= 180) 180 + exit else exit - 180).coerceIn(30.0, 345.0)
        fun x(deg: Double, r: Double) = (50 + r * sin(Math.toRadians(deg))).toFloat()
        fun y(deg: Double, r: Double) = (50 - r * cos(Math.toRadians(deg))).toFloat()
        fun radius(lane: Double) = outer - w * (lane - 0.5)
        c.save(); c.scale(size / 100f, size / 100f)
        val flat = Paint.Cap.BUTT
        // The roads and the ring, as wide as their lanes.
        c.drawLine(50f, 99f, 50f, 78f, line(road, (entry * w + 1).toFloat()).apply { strokeCap = flat })
        for (a in passedArms(arms, exit, 24.0) + exit) c.drawLine(x(a, outer - 2), y(a, outer - 2), x(a, 49.5), y(a, 49.5), line(road, (2 * w + 1).toFloat()).apply { strokeCap = flat })
        c.drawCircle(50f, 50f, (outer - n * w / 2).toFloat(), line(road, (n * w).toFloat()))
        val dash = line(paint, 0.9f).apply { strokeCap = flat; pathEffect = android.graphics.DashPathEffect(floatArrayOf(3.2f, 3.2f), 0f) }
        for (k in 1 until entry) { val at = (50 + (k - entry / 2.0) * w).toFloat(); c.drawLine(at, 99f, at, 88f, dash) }
        // The way: in by its lane, round, and out.
        val from = 50 + (inLane - 0.5 - entry / 2.0) * w
        val start = 180 + minOf(26.0, sweep / 3); val stop = 180 + sweep - minOf(16.0, sweep / 4)
        // The lines between the lanes move out with it, as they are painted: nobody crosses one.
        val shift = inLane - outLane
        fun moved(a: Double) = shift * ((a - start) / (stop - start)).coerceIn(0.0, 1.0)
        for (k in 1 until n + maxOf(0, shift)) {
            val l = Path(); var on = false; var a = 180.0
            while (a <= 180 + sweep) {
                val r = outer - w * (k - moved(a))
                if (r < outer - 0.8 && r > outer - n * w + 0.8) { if (on) l.lineTo(x(a, r), y(a, r)) else l.moveTo(x(a, r), y(a, r)); on = true } else on = false
                a += 3
            }
            c.drawPath(l, dash)
        }
        val p = Path().apply {
            moveTo(from.toFloat(), 98f); lineTo(from.toFloat(), 90f)
            val r0 = radius(inLane.toDouble()); quadTo(from.toFloat(), (50 + r0).toFloat(), x(start, r0), y(start, r0))
            var a = start
            while (a < stop) { a = minOf(a + 3, stop); val r = radius(inLane + (outLane - inLane) * (a - start) / (stop - start)); lineTo(x(a, r), y(a, r)) }
            quadTo(x(180 + sweep - 3, outer - w * 0.3), y(180 + sweep - 3, outer - w * 0.3), x(exit, 42.0), y(exit, 42.0))
        }
        val wide = (w * 0.62).coerceIn(3.4, 5.0).toFloat()
        c.drawPath(p, line(way, wide))
        solid(c, head(Way(x(exit, 42.5).toDouble(), y(exit, 42.5).toDouble(), exit), 0.42f), way, 1.5f)
        c.restore()
    }

    /** The same pin as on the map; [side] -1 or 1: the place is on that side of the road, 0 not known. */
    private fun arrive(c: Canvas, size: Float, color: Int, side: Int) {
        c.save(); c.scale(size / 100f, size / 100f)
        if (side != 0) {
            c.drawLine(50f - 26f * side, 93f, 50f - 26f * side, 9f, line(faint(color), 12f))
            c.translate(16f * side, 0f)
        }
        c.drawPath(Path().apply {
            moveTo(50f, 93f)
            cubicTo(44f, 74f, 22f, 60f, 22f, 36f)
            cubicTo(22f, -1f, 78f, -1f, 78f, 36f)
            cubicTo(78f, 60f, 56f, 74f, 50f, 93f)
            close()
        }, line(color, 10f))
        c.drawCircle(50f, 36f, 10f, Paint(Paint.ANTI_ALIAS_FLAG).apply { this.color = color })
        c.restore()
    }

    /** The picture for a step. [turnDeg]: from straight on; for a roundabout [ringExit] when it is known. */
    fun step(c: Canvas, size: Float, color: Int, type: Maneuver, turnDeg: Double, text: String = "", arms: List<Double> = emptyList(), ringExit: Double = -1.0, before: Int = 0) = when (type) {
        Maneuver.Roundabout, Maneuver.MiniRoundabout ->
            roundabout(c, size, color, if (ringExit >= 0) ringExit else turnDeg.takeIf { !it.isNaN() } ?: 0.0, arms, if (type == Maneuver.MiniRoundabout) 21.0 else 24.0)
        // The road goes straight on (faint) and the slip road leans out of it.
        Maneuver.ExitLeft -> fork(c, size, color, -52.0, listOf(0.0))
        Maneuver.ExitRight -> fork(c, size, color, 52.0, listOf(0.0))
        Maneuver.KeepLeft -> fork(c, size, color, -28.0, listOf(28.0))
        Maneuver.KeepRight -> fork(c, size, color, 28.0, listOf(-28.0))
        Maneuver.Join -> join(c, size, color)
        Maneuver.UTurn -> back(c, size, color)
        Maneuver.Arrive -> arrive(c, size, color, if (text.endsWith("on the left")) -1 else if (text.endsWith("on the right")) 1 else 0)
        else -> fork(c, size, color, Navigation.arrowDeg(type, turnDeg), before = before)
    }
}
