package com.drivemate.app.data

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * "I am a passenger": said once, it opens typing, settings and the rest everywhere in the app while the car moves. It ends by itself when the
 * car sets off again after standing for a while (somebody else may be driving now), and with the drive.
 */
object Passenger {
    private val _on = MutableStateFlow(false)
    val on: StateFlow<Boolean> = _on
    private var standsFrom = Double.NaN

    fun set(now: Boolean) { _on.value = now; standsFrom = Double.NaN }

    /** Where the car is, once a second or so. */
    fun moved(speedMps: Double, tSeconds: Double) {
        if (!_on.value) return
        if (speedMps < 1.0) { if (standsFrom.isNaN()) standsFrom = tSeconds }
        else {
            if (!standsFrom.isNaN() && speedMps > 3.0) { if (tSeconds - standsFrom >= STOOD_S) _on.value = false; standsFrom = Double.NaN }
        }
    }

    /** Longer than most red lights. */
    const val STOOD_S = 120.0
}
