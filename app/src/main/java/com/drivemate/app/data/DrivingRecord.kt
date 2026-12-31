package com.drivemate.app.data

import org.json.JSONObject
import java.io.File
import kotlin.math.roundToInt

/** How each drive went, in figures: no places. Only when the driver wants it, on this phone only. For the driver, not for an insurer. */
class DrivingRecord(private val file: File) {
    /** [overS]: over the limit by the driver's own warning; [hard]: how often the brakes were used hard. */
    data class Drive(val atMs: Long, val metres: Double, val movingS: Double, val overS: Double, val hard: Int) {
        val mph: Double get() = if (movingS > 0) metres / METRES_PER_MILE / (movingS / 3600) else 0.0
    }

    @Synchronized
    fun add(d: Drive) {
        if (d.metres < 800 || d.movingS < 60) return
        val lines = (read() + d).takeLast(KEEP).joinToString("") { x ->
            JSONObject().put("at", x.atMs).put("m", x.metres.roundToInt()).put("s", x.movingS.roundToInt()).put("over", x.overS.roundToInt()).put("hard", x.hard).toString() + "\n"
        }
        runCatching {
            val next = File(file.path + ".new")
            next.writeText(lines)
            next.renameTo(file)
        }
    }

    @Synchronized
    fun read(): List<Drive> = if (!file.exists()) emptyList() else file.readLines().mapNotNull { l ->
        runCatching { JSONObject(l).let { Drive(it.getLong("at"), it.getDouble("m"), it.getDouble("s"), it.getDouble("over"), it.getInt("hard")) } }.getOrNull()
    }

    fun clear() { file.delete() }

    /** Adds a drive up as it goes, from what the GPS says once or more a second. */
    class Tally {
        private var lastS = Double.NaN
        private var speedWas = 0.0
        private var hardUntil = 0.0
        private var metres = 0.0
        private var movingS = 0.0
        private var overS = 0.0
        private var hard = 0

        /** [sure]: the place is from the GPS and not guessed. */
        fun add(tS: Double, speedMps: Double, over: Boolean, sure: Boolean) {
            val dt = tS - lastS
            if (dt <= 0) return
            if (dt < 3) {
                if (speedMps > 0.8) { metres += speedMps * dt; movingS += dt }
                if (over) overS += dt
                // 3.5 m/s2 is a stop that everybody in the car feels. The same one counts once.
                if (sure && dt >= 0.5 && (speedWas - speedMps) / dt > 3.5 && speedWas > 5 && tS > hardUntil) { hard++; hardUntil = tS + 8 }
            }
            if (dt >= 0.5 || lastS.isNaN()) { lastS = tS; speedWas = speedMps }
        }

        fun done(atMs: Long) = Drive(atMs, metres, movingS, overS, hard)
    }

    companion object {
        private const val KEEP = 300

        /** The last thirty days in a few lines; empty: nothing yet. */
        fun lines(all: List<Drive>, nowMs: Long = System.currentTimeMillis()): List<String> {
            val l = all.filter { nowMs - it.atMs < 30 * 86_400_000L }
            if (l.isEmpty()) return emptyList()
            val miles = l.sumOf { it.metres } / METRES_PER_MILE
            val s = l.sumOf { it.movingS }
            val over = 100 * l.sumOf { it.overS } / maxOf(s, 1.0)
            val hard = l.sumOf { it.hard }
            return listOf(
                "${l.size} drive${if (l.size == 1) "" else "s"}, ${com.drivemate.app.ui.distanceText(l.sumOf { it.metres })}, ${com.drivemate.app.ui.durationText(s)} moving",
                if (over < 0.5) "Within the limit nearly all the time" else "Over the limit for ${over.roundToInt()}% of the time",
                if (hard == 0) "No hard braking" else "Hard braking $hard time${if (hard == 1) "" else "s"}" + if (miles >= 20) ", about once in ${(miles / hard).roundToInt().coerceAtLeast(1)} miles" else "",
            )
        }
    }
}
