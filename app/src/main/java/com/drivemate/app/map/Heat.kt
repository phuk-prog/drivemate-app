package com.drivemate.app.map

import android.content.Context
import android.os.PowerManager
import android.os.SystemClock

/**
 * How hard the map may work. A phone in the sun on a dashboard gets hot, and a hot phone slows down by itself, at the worst moment.
 * So the picture gives way first, early and a little at a time. GPS, directions, voice and warnings are never touched.
 */
object Heat {
    /** 0 cool, 1 warm, 2 hot, 3 too hot. */
    @Volatile var level = 0
        private set
    @Volatile private var saving = false
    private var power: PowerManager? = null
    private var status = 0
    private var easedAt = 0L

    fun watch(context: Context) {
        val p = context.getSystemService(PowerManager::class.java) ?: return
        power = p
        runCatching { p.addThermalStatusListener { s -> status = s; settle(SystemClock.elapsedRealtime()) } }
    }

    /** Looks ahead too: phones can say how near they are to slowing down. Call every ten seconds or so. */
    fun look(nowMs: Long = SystemClock.elapsedRealtime()) {
        val p = power ?: return
        saving = p.isPowerSaveMode
        val room = runCatching { p.getThermalHeadroom(10) }.getOrDefault(Float.NaN)
        settle(nowMs, if (room.isNaN()) 0 else if (room >= 0.95f) 2 else if (room >= 0.85f) 1 else 0)
    }

    private fun settle(nowMs: Long, ahead: Int = 0) {
        val now = maxOf(ahead, of(status))
        // Worse: at once. Better: one step at a time, half a minute apart, so that it does not go to and fro.
        if (now > level) { level = now; easedAt = nowMs } else if (now < level && nowMs - easedAt >= 30_000) { level--; easedAt = nowMs }
    }

    /** For a thermal status of Android's (PowerManager.THERMAL_STATUS_...). */
    fun of(status: Int): Int = when {
        status >= PowerManager.THERMAL_STATUS_SEVERE -> 3
        status == PowerManager.THERMAL_STATUS_MODERATE -> 2
        status == PowerManager.THERMAL_STATUS_LIGHT -> 1
        else -> 0
    }

    /** Pictures a second for what is going on. Smooth where the driver looks closely: near a turn, and when moving the map by hand. */
    fun fps(pace: MapEngine.Pace, touched: Boolean, level: Int = this.level, saving: Boolean = this.saving): Int {
        if (touched) return if (level >= 3) 30 else 60
        val full = when (pace) {
            // 60 whenever the car moves. A warm phone loses trees and windows first (MapEngine.setWarmth); a hot one, or one saving its battery, gets fewer.
            MapEngine.Pace.Busy, MapEngine.Pace.Driving, MapEngine.Pace.Straight -> 60
            MapEngine.Pace.Still -> 10
        }
        val most = when { level >= 3 -> 15; level == 2 -> 30; saving -> 30; else -> 60 }
        return minOf(full, most)
    }
}
