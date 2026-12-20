package com.drivemate.app.location

import android.annotation.SuppressLint
import android.content.Context
import android.location.GnssStatus
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import com.drivemate.app.engine.GpsFilter
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * Reads the phone's GPS chip directly (LocationManager GPS provider, 1 Hz),
 * not Google's fused location, and runs every fix through DriveMate's own
 * filter. Between fixes it keeps predicting, so tunnels show as "coasting".
 */
class GpsSource(context: Context) {
    data class State(
        val running: Boolean = false,
        val satellitesUsed: Int = 0,
        val satellitesSeen: Int = 0,
        val rawAccuracyM: Double? = null,
        val estimate: GpsFilter.Estimate? = null,
        val secondsSinceFix: Double? = null,
    )

    private val lm = context.getSystemService(LocationManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private val _state = MutableStateFlow(State())
    val state: StateFlow<State> = _state.asStateFlow()

    /** Set before [start] to keep a raw-fix log (testing). Null: nothing is written. */
    var recorder: TraceRecorder? = null

    private var filter: GpsFilter? = null
    private var lastFixT: Double? = null

    private fun now() = SystemClock.elapsedRealtimeNanos() / 1e9

    private val listener = LocationListener { loc: Location ->
        val f = filter ?: return@LocationListener
        recorder?.fix(loc)
        val t = loc.elapsedRealtimeNanos / 1e9
        val est = f.update(
            t, loc.latitude, loc.longitude,
            if (loc.hasAccuracy()) loc.accuracy.toDouble() else 20.0,
            if (loc.hasSpeed()) loc.speed.toDouble() else Double.NaN,
            if (loc.hasBearing()) loc.bearing.toDouble() else Double.NaN,
        )
        lastFixT = t
        _state.value = _state.value.copy(
            rawAccuracyM = if (loc.hasAccuracy()) loc.accuracy.toDouble() else null,
            estimate = est,
            secondsSinceFix = 0.0,
        )
    }

    private val gnss = object : GnssStatus.Callback() {
        override fun onSatelliteStatusChanged(status: GnssStatus) {
            var used = 0
            for (i in 0 until status.satelliteCount) if (status.usedInFix(i)) used++
            _state.value = _state.value.copy(satellitesUsed = used, satellitesSeen = status.satelliteCount)
        }
    }

    // Once a second with no new fix, ask the filter where we probably are.
    private val tick = object : Runnable {
        override fun run() {
            val f = filter ?: return
            val last = lastFixT
            val t = now()
            if (last != null && t - last > 1.2) {
                _state.value = _state.value.copy(estimate = f.predict(t), secondsSinceFix = t - last)
            }
            main.postDelayed(this, 1000)
        }
    }

    /** Caller must hold ACCESS_FINE_LOCATION. */
    @SuppressLint("MissingPermission")
    fun start() {
        if (filter != null) return
        filter = GpsFilter()
        recorder?.start()
        lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000L, 0f, listener, Looper.getMainLooper())
        lm.registerGnssStatusCallback(gnss, main)
        main.postDelayed(tick, 1000)
        _state.value = State(running = true)
    }

    fun stop() {
        main.removeCallbacks(tick)
        lm.removeUpdates(listener)
        lm.unregisterGnssStatusCallback(gnss)
        recorder?.stop()
        filter?.close()
        filter = null
        lastFixT = null
        _state.value = State()
    }
}
