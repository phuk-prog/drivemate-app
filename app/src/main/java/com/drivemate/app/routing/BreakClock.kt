package com.drivemate.app.routing

/** How long it is since the driver last had a real break. The Highway Code (rule 91): at least 15 minutes after every two hours of driving. */
class BreakClock {
    private var drivingMs = 0L
    private var stillMs = 0L
    private var lastMs = 0L
    private var saidAtMs = 0L

    /** Told every few seconds how fast the car goes. True: now is the time to say so, once, and again after half an hour more of driving. */
    fun tick(nowMs: Long, speedMps: Double): Boolean {
        val step = nowMs - lastMs
        val first = lastMs == 0L
        lastMs = nowMs
        // Not told for a while: the app was asleep, or the car was left.
        if (first || step < 0) return false
        if (speedMps < 1.0 || step > REST_MS) {
            stillMs += step
            if (stillMs >= REST_MS) { drivingMs = 0; saidAtMs = 0 }
            // A queue is no rest: standing still for less than a break counts as driving once it moves again.
            return false
        }
        drivingMs += step + if (stillMs < REST_MS) stillMs else 0
        stillMs = 0
        if (drivingMs < AFTER_MS || (saidAtMs > 0 && drivingMs - saidAtMs < AGAIN_MS)) return false
        saidAtMs = drivingMs
        return true
    }

    /** "2 hours", "2 and a half hours". */
    val driven: String get() = (drivingMs / 1_800_000L).toInt().let { "${it / 2}" + (if (it % 2 == 1) " and a half" else "") + " hours" }

    private companion object {
        const val REST_MS = 15 * 60_000L
        const val AFTER_MS = 2 * 3_600_000L
        const val AGAIN_MS = 30 * 60_000L
    }
}
