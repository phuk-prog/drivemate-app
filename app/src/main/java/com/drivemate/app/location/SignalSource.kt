package com.drivemate.app.location

import android.annotation.SuppressLint
import android.content.Context
import android.location.GnssMeasurement
import android.location.GnssMeasurementRequest
import android.location.GnssMeasurementsEvent
import android.location.GnssStatus
import android.location.LocationManager
import android.os.BatteryManager
import android.os.PowerManager
import android.os.SystemClock
import androidx.core.content.ContextCompat
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.map.Heat

/**
 * The satellites' raw signals, once a second, for phones that hear two bands (L1 and L5). The engine works out what they say about
 * reflections, and when they are worth their power (gnss_quality.hpp). Nothing is kept or written.
 * On a phone with one band, or that has no raw signals, nothing is ever asked for.
 */
class SignalSource(private val context: Context, private val lm: LocationManager) {
    enum class Raw { NotOffered, Refused, NoHelp, NotDriving, Resting, Waiting, On, Full }

    /** [doubt]: signs of reflections now, so fixes weigh less. */
    data class Signals(val twoBands: Boolean, val raw: Raw, val doubt: Boolean = false)

    var driving = false
        set(on) {
            // Each drive asks afresh.
            if (on != field) { refused = false; lookedT = -1e9 }
            field = on
        }

    private var offered = false
    private var oneBandOnly = false
    private var twoBands = false
    private var heard = false
    private var refused = false
    private var noHelp = false
    private var asked = 0 // 0 nothing, 1 raw signals, 2 with full tracking
    private var lookedT = -1e9
    private var cameT = -1e9
    private var scale = 1.0
    private var filter: GpsFilter? = null
    private val used = HashSet<Int>()
    private var rows = DoubleArray(GpsFilter.SIGNAL * 80)

    private fun now() = SystemClock.elapsedRealtimeNanos() / 1e9
    private fun l5(hz: Double) = hz > 1.16e9 && hz < 1.215e9

    /** Reads what the phone says it can do. */
    fun start() {
        runCatching {
            val can = lm.gnssCapabilities
            offered = can.hasMeasurements()
            val types = can.gnssSignalTypes
            twoBands = types.any { l5(it.carrierFrequencyHz) }
            oneBandOnly = types.isNotEmpty() && !twoBands
        }
    }

    fun stop() {
        ask(0)
        filter = null
        used.clear()
        heard = false
        noHelp = false
        lookedT = -1e9
    }

    /** Which signals are in the fix, and whether L5 is heard: not every phone says beforehand. */
    fun status(s: GnssStatus) {
        used.clear()
        for (i in 0 until s.satelliteCount) {
            if (s.hasCarrierFrequencyHz(i) && l5(s.getCarrierFrequencyHz(i).toDouble())) twoBands = true
            if (s.usedInFix(i)) { heard = true; used += key(s.getConstellationType(i), s.getSvid(i)) }
        }
    }

    private fun key(system: Int, satellite: Int) = system * 1000 + satellite

    /** Starts, stops or changes the raw signals as the drive, the heat and the battery allow. Call once a second: it looks every ten. */
    fun settle(f: GpsFilter, t: Double) {
        filter = f
        if (!twoBands || !offered || refused) return ask(0)
        if (!driving) return ask(0)
        if (t - lookedT < 10) return
        lookedT = t
        val power = context.getSystemService(PowerManager::class.java)
        val battery = context.getSystemService(BatteryManager::class.java)
        val pct = battery?.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY)?.takeIf { it in 0..100 } ?: -1
        val want = f.tracking(t, true, Heat.level, power?.isPowerSaveMode == true, pct, battery?.isCharging == true)
        noHelp = f.signalsUseless
        ask(want)
    }

    @SuppressLint("MissingPermission") // asked for before the GPS starts; taken away since, it is a refusal
    private fun ask(want: Int) {
        if (want == asked) return
        if (asked != 0) runCatching { lm.unregisterGnssMeasurementsCallback(callback) }
        asked = 0
        if (want == 0) { cameT = -1e9; scale = 1.0; return }
        val ok = runCatching {
            lm.registerGnssMeasurementsCallback(
                GnssMeasurementRequest.Builder().setIntervalMillis(1000).setFullTracking(want == 2).build(), ContextCompat.getMainExecutor(context), callback,
            )
        }.getOrDefault(false)
        if (ok) asked = want else refused = true
    }

    private val callback = object : GnssMeasurementsEvent.Callback() {
        override fun onGnssMeasurementsReceived(e: GnssMeasurementsEvent) {
            val f = filter ?: return
            if (asked == 0) return // one that was still on its way
            val all = e.measurements
            if (rows.size < all.size * GpsFilter.SIGNAL) rows = DoubleArray(all.size * GpsFilter.SIGNAL)
            var n = 0
            for (m in all) {
                rows[n++] = m.constellationType.toDouble()
                rows[n++] = m.svid.toDouble()
                rows[n++] = if (m.hasCarrierFrequencyHz()) m.carrierFrequencyHz.toDouble() else Double.NaN
                rows[n++] = m.cn0DbHz
                rows[n++] = if (key(m.constellationType, m.svid) in used) 1.0 else 0.0
                rows[n++] = when (m.multipathIndicator) {
                    GnssMeasurement.MULTIPATH_INDICATOR_DETECTED -> 1.0
                    GnssMeasurement.MULTIPATH_INDICATOR_NOT_DETECTED -> 2.0
                    else -> 0.0
                }
                // Both bands are measured at the same moment, bar each one's own offset.
                rows[n++] = if (timeKnown(m.state)) m.receivedSvTimeNanos - m.timeOffsetNanos else Double.NaN
                rows[n++] = m.receivedSvTimeUncertaintyNanos.toDouble()
            }
            cameT = now()
            scale = f.signals(cameT, rows, n)
        }
    }

    /** For the GPS card. Null until it is known what the phone hears. */
    fun signals(): Signals? {
        if (!twoBands && !oneBandOnly && !heard) return null
        val coming = now() - cameT < 5
        val raw = when {
            !offered -> Raw.NotOffered
            refused -> Raw.Refused
            !driving -> Raw.NotDriving
            noHelp -> Raw.NoHelp
            asked == 0 -> Raw.Resting
            !coming -> Raw.Waiting
            asked == 2 -> Raw.Full
            else -> Raw.On
        }
        return Signals(twoBands, raw, coming && scale > 1.15)
    }

    internal companion object {
        private const val LOCKED = GnssMeasurement.STATE_CODE_LOCK or GnssMeasurement.STATE_GAL_E1BC_CODE_LOCK
        private const val DATED = GnssMeasurement.STATE_TOW_DECODED or GnssMeasurement.STATE_TOW_KNOWN or
            GnssMeasurement.STATE_GLO_TOD_DECODED or GnssMeasurement.STATE_GLO_TOD_KNOWN

        /** The time a signal was sent is whole, not only its last thousandth of a second. */
        fun timeKnown(state: Int) = state and LOCKED != 0 && state and DATED != 0 && state and GnssMeasurement.STATE_MSEC_AMBIGUOUS == 0
    }
}
