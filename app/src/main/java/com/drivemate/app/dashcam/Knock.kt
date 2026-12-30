package com.drivemate.app.dashcam

import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import kotlin.math.abs
import kotlin.math.sqrt

/** A knock hard enough to be a crash, felt by the phone while the dashcam films: then the last minutes of video are kept. Nothing else is done, and nobody is told. */
class Knock(private val sensors: SensorManager?, private val onKnock: () -> Unit) : SensorEventListener {
    private var on = false
    private var quietUntil = 0L

    fun watch(want: Boolean) {
        if (want == on) return
        val s = sensors ?: return
        val a = s.getDefaultSensor(Sensor.TYPE_ACCELEROMETER) ?: return
        on = want
        if (want) s.registerListener(this, a, 20_000, 200_000) else s.unregisterListener(this)
    }

    override fun onSensorChanged(e: SensorEvent) = felt(e.values[0], e.values[1], e.values[2], e.timestamp / 1_000_000)
    override fun onAccuracyChanged(s: Sensor?, accuracy: Int) = Unit

    internal fun felt(x: Float, y: Float, z: Float, ms: Long) {
        if (ms < quietUntil || abs(sqrt(x * x + y * y + z * z) - SensorManager.GRAVITY_EARTH) < HARD) return
        quietUntil = ms + 60_000
        onKnock()
    }

    private companion object {
        /** Two and a half g more or less than standing still. A pothole is some one g in a phone holder. */
        const val HARD = 2.5f * SensorManager.GRAVITY_EARTH
    }
}
