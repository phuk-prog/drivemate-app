package com.drivemate.app.location

import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.Handler
import com.drivemate.app.engine.GpsFilter

/**
 * The phone's accelerometer and gyroscope, 50 times a second, kept in memory until the GPS filter takes them (once a second) and then
 * forgotten. A phone without them just carries on as before. The engine works out what they mean (motion_sensors.hpp).
 */
class MotionSource(private val sensors: SensorManager?, private val on: Handler) : SensorEventListener {
    // Five numbers a reading, for up to about four seconds of both.
    private val held = DoubleArray(5 * 400)
    private var count = 0
    private var running = false

    fun start() {
        val s = sensors ?: return
        if (running) return
        val a = s.getDefaultSensor(Sensor.TYPE_ACCELEROMETER) ?: return
        running = true
        // Handed over in small batches, so that the phone wakes ten times a second and not a hundred.
        s.registerListener(this, a, 20_000, 100_000, on)
        s.getDefaultSensor(Sensor.TYPE_GYROSCOPE)?.let { s.registerListener(this, it, 20_000, 100_000, on) }
    }

    fun stop() {
        if (running) sensors?.unregisterListener(this)
        running = false
        count = 0
    }

    /** Hands over what has come since the last time. */
    fun give(filter: GpsFilter) {
        if (count > 0) filter.motion(held, count)
        count = 0
    }

    override fun onSensorChanged(e: SensorEvent) = take(e.timestamp, e.sensor.type == Sensor.TYPE_GYROSCOPE, e.values)

    internal fun take(nanos: Long, gyro: Boolean, v: FloatArray) {
        if (count + 5 > held.size) return // nobody takes them
        held[count++] = nanos / 1e9 // the same clock as the fixes
        held[count++] = if (gyro) 1.0 else 0.0
        for (k in 0 until 3) held[count++] = v[k].toDouble()
    }

    override fun onAccuracyChanged(s: Sensor, accuracy: Int) = Unit
}
