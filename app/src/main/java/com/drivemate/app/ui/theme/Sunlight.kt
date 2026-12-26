package com.drivemate.app.ui.theme

import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.os.SystemClock
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Whether the sun is on the screen, from the phone's light sensor. A bridge or a shadow does not change it, nor does one flash of sun. */
class Sunlight(context: Context) : SensorEventListener {
    private val sensors = context.getSystemService(SensorManager::class.java)
    private val light = sensors?.getDefaultSensor(Sensor.TYPE_LIGHT)
    private val _bright = MutableStateFlow(false)
    val bright: StateFlow<Boolean> = _bright.asStateFlow()
    private var wanted = false
    private var shown = false
    private var on = false
    private var since = 0L

    fun watch(want: Boolean) { wanted = want; apply() }
    fun onScreen(show: Boolean) { shown = show; apply() }

    private fun apply() {
        val run = wanted && shown && light != null
        if (run == on) return
        on = run
        if (run) sensors?.registerListener(this, light, 500_000) else {
            sensors?.unregisterListener(this)
            _bright.value = false
            since = 0L
        }
    }

    override fun onSensorChanged(e: SensorEvent) = seen(e.values[0], SystemClock.elapsedRealtime())
    override fun onAccuracyChanged(s: Sensor?, accuracy: Int) {}

    /** [lux]: 15,000 is a screen in the sun; an overcast day is some 5,000. */
    internal fun seen(lux: Float, nowMs: Long) {
        val other = if (_bright.value) lux < 8_000 else lux > 15_000
        if (!other) { since = 0L; return }
        if (since == 0L) since = nowMs
        if (nowMs - since >= if (_bright.value) 15_000 else 4_000) { _bright.value = !_bright.value; since = 0L }
    }
}
