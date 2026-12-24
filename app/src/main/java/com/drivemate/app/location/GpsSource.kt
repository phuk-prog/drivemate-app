package com.drivemate.app.location

import android.Manifest
import android.annotation.SuppressLint
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import androidx.core.content.ContextCompat
import android.location.GnssStatus
import android.location.Location
import android.location.LocationListener
import android.location.LocationRequest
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
        /** Location services are switched on (the GPS provider is enabled). */
        val providerOn: Boolean = true,
        /** The app still holds fine location permission. */
        val permitted: Boolean = true,
    )

    private val appContext = context.applicationContext
    private val lm = context.getSystemService(LocationManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private val _state = MutableStateFlow(State())
    val state: StateFlow<State> = _state.asStateFlow()

    /** Set before [start] to keep a raw-fix log (testing). Null: nothing is written. */
    var recorder: TraceRecorder? = null

    private var filter: GpsFilter? = null
    private var providersRegistered = false

    // Location switched on or off while the app runs.
    private val providers = object : BroadcastReceiver() {
        override fun onReceive(c: Context, i: Intent) = refreshStatus()
    }

    /** Reads whether location is on and permission still held; updates the state only when one changes. */
    private fun refreshStatus() {
        val on = lm.isProviderEnabled(LocationManager.GPS_PROVIDER)
        val ok = ContextCompat.checkSelfPermission(appContext, Manifest.permission.ACCESS_FINE_LOCATION) ==
            PackageManager.PERMISSION_GRANTED
        val cur = _state.value
        if (on != cur.providerOn || ok != cur.permitted) _state.value = cur.copy(providerOn = on, permitted = ok)
    }
    private var lastFixT: Double? = null
    // When it was handed over: a fix can be a second old by then, and that is no gap.
    private var lastCameT = 0.0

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
        lastCameT = now()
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
            if (last != null && t - lastCameT > 1.2) {
                _state.value = _state.value.copy(estimate = f.predict(t), secondsSinceFix = t - last)
            }
            refreshStatus()
            main.postDelayed(this, 1000)
        }
    }

    /** Caller must hold ACCESS_FINE_LOCATION. */
    @SuppressLint("MissingPermission")
    fun start() {
        if (filter != null) return
        filter = GpsFilter()
        recorder?.start()
        // The current request API (LocationRequest + executor), not the deprecated time/distance form.
        val request = LocationRequest.Builder(1000L)
            .setMinUpdateIntervalMillis(1000L)
            .setMinUpdateDistanceMeters(0f)
            .setQuality(LocationRequest.QUALITY_HIGH_ACCURACY)
            .build()
        lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, request, ContextCompat.getMainExecutor(appContext), listener)
        lm.registerGnssStatusCallback(gnss, main)
        ContextCompat.registerReceiver(
            appContext, providers, IntentFilter(LocationManager.PROVIDERS_CHANGED_ACTION),
            ContextCompat.RECEIVER_NOT_EXPORTED,
        )
        providersRegistered = true
        main.postDelayed(tick, 1000)
        _state.value = State(running = true, providerOn = lm.isProviderEnabled(LocationManager.GPS_PROVIDER))
        refreshStatus()
    }

    fun stop() {
        main.removeCallbacks(tick)
        lm.removeUpdates(listener)
        lm.unregisterGnssStatusCallback(gnss)
        if (providersRegistered) appContext.unregisterReceiver(providers)
        providersRegistered = false
        recorder?.stop()
        filter?.close()
        filter = null
        lastFixT = null
        _state.value = State()
    }
}
