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
 *
 * Until the first fix, which indoors may never come, there is [State.rough]: where the phone thinks it is from Wi-Fi and masts, or
 * where it last was. It is good enough to search, to plan and to show the map; guidance never uses it.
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
        /** About where the phone is, before the first fix. */
        val rough: Rough? = null,
        /** What the phone hears of the satellites' signals and what is made of it. Null: not known yet. */
        val signals: SignalSource.Signals? = null,
    ) {
        /** The best that is known: the satellites', else the rough one. For planning and looking around, never for guidance. */
        val here: GpsFilter.Estimate? get() = estimate ?: rough?.place
    }

    /** [old]: where the phone last was, not where it is now. */
    data class Rough(val place: GpsFilter.Estimate, val old: Boolean)

    private val appContext = context.applicationContext
    private val lm = context.getSystemService(LocationManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private val _state = MutableStateFlow(State())
    val state: StateFlow<State> = _state.asStateFlow()

    /** Set before [start] to keep a raw-fix log (testing). Null: nothing is written. */
    var recorder: TraceRecorder? = null

    private var filter: GpsFilter? = null
    private val motion = MotionSource(context.getSystemService(android.hardware.SensorManager::class.java), main)

    /** Whether to feel how the car moves, for where there is no GPS. Only during a drive: it uses a little power. */
    fun feelMotion(on: Boolean) = if (on) motion.start() else motion.stop()

    private val raw = SignalSource(appContext, lm)

    /** Whether to look at the satellites' raw signals, on phones where that adds something. Only during a drive: it uses power. */
    fun watchSignals(on: Boolean) {
        raw.driving = on
        filter?.let { raw.settle(it, now()) }
        showSignals()
    }

    private fun showSignals() {
        if (filter == null) return
        val s = raw.signals()
        if (s != _state.value.signals) _state.value = _state.value.copy(signals = s)
    }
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
        motion.give(f)
        recorder?.fix(loc)
        val t = loc.elapsedRealtimeNanos / 1e9
        val est = f.update(
            t, loc.latitude, loc.longitude,
            if (loc.hasAccuracy()) loc.accuracy.toDouble() else 20.0,
            if (loc.hasSpeed()) loc.speed.toDouble() else Double.NaN,
            if (loc.hasBearing()) loc.bearing.toDouble() else Double.NaN,
        )
        if (lastFixT == null) stopRough()
        lastFixT = t
        lastCameT = now()
        if (est != null && lastCameT - keptAt > 60) keepPlace(est)
        _state.value = _state.value.copy(
            rawAccuracyM = if (loc.hasAccuracy()) loc.accuracy.toDouble() else null,
            estimate = est,
            secondsSinceFix = 0.0,
        )
    }

    // --- About where the phone is, until the satellites say. All of it is Android's own; without Google's services or a network it just does not come.
    private val kept = context.getSharedPreferences("place", Context.MODE_PRIVATE)
    private var keptAt = -1e9

    /** For the next start: the last place, on this phone only. */
    private fun keepPlace(e: GpsFilter.Estimate) {
        keptAt = now()
        kept.edit().putString("lat", e.lat.toString()).putString("lon", e.lon.toString()).apply()
    }

    private val roughListener = LocationListener { loc: Location -> takeRough(loc) }

    internal fun takeRough(loc: Location) {
        if (filter == null || lastFixT != null) return
        val acc = if (loc.hasAccuracy()) loc.accuracy.toDouble() else 1_000.0
        if (acc > ROUGHEST_M) return
        val old = now() - loc.elapsedRealtimeNanos / 1e9 > 10 * 60
        val cur = _state.value.rough
        // Newer is better, unless it is far vaguer; and where it is beats where it was.
        if (cur != null && !cur.old && (old || acc > 3 * cur.place.accuracyM + 50)) return
        _state.value = _state.value.copy(rough = Rough(GpsFilter.Estimate(loc.latitude, loc.longitude, 0.0, Double.NaN, acc, false, now()), old))
    }

    @SuppressLint("MissingPermission")
    private fun startRough() {
        val lat = kept.getString("lat", null)?.toDoubleOrNull()
        val lon = kept.getString("lon", null)?.toDoubleOrNull()
        if (lat != null && lon != null) _state.value = _state.value.copy(rough = Rough(GpsFilter.Estimate(lat, lon, 0.0, Double.NaN, 1_000.0, false, now()), true))
        for (p in listOf(LocationManager.GPS_PROVIDER, LocationManager.FUSED_PROVIDER, LocationManager.NETWORK_PROVIDER)) runCatching {
            if (p !in lm.allProviders) return@runCatching
            lm.getLastKnownLocation(p)?.let(::takeRough)
            if (p != LocationManager.GPS_PROVIDER) lm.requestLocationUpdates(
                p, LocationRequest.Builder(5_000L).setQuality(LocationRequest.QUALITY_BALANCED_POWER_ACCURACY).build(), ContextCompat.getMainExecutor(appContext), roughListener,
            )
        }
    }

    private fun stopRough() = lm.removeUpdates(roughListener)

    private val gnss = object : GnssStatus.Callback() {
        override fun onSatelliteStatusChanged(status: GnssStatus) {
            raw.status(status)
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
            motion.give(f)
            if (last != null && t - lastCameT > 1.2) {
                _state.value = _state.value.copy(estimate = f.predict(t), secondsSinceFix = t - last)
            }
            refreshStatus()
            raw.settle(f, t)
            showSignals()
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
        startRough()
        raw.start()
        showSignals()
    }

    fun stop() {
        raw.stop()
        motion.stop()
        stopRough()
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

    private companion object {
        /** Vaguer than this is a town, not a place to start from. */
        const val ROUGHEST_M = 2_000.0
    }
}
