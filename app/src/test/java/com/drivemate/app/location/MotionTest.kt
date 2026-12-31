package com.drivemate.app.location

import android.os.Handler
import android.os.Looper
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.ui.ScreenTestApp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.util.Random
import kotlin.math.cos
import kotlin.math.sin

/** The way from the sensors to the estimate: a car that stops where there is no GPS is known to have stopped. How well: dm_motion_eval. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class MotionTest {
    /** Five minutes of town driving north with bends, then half a minute without GPS in which the car brakes and stands. */
    private fun speedAfter(sensors: Boolean): GpsFilter.Estimate {
        val rnd = Random(3)
        val source = MotionSource(null, Handler(Looper.getMainLooper()))
        return GpsFilter().use { f ->
            var v = 0.0; var heading = 0.0; var lat = 53.0; var lon = -2.0
            var last = GpsFilter.Estimate(lat, lon, 0.0, 0.0, 5.0, false, 0.0)
            val dt = 0.02
            for (i in 1..(330 * 50)) {
                val t = i * dt
                val dark = t > 300
                val a = if (dark) (if (t > 305 && v > 0) -2.5 else 0.0) else if (v < 1 && t % 60 < 8) 0.0 else 1.6 * sin(t * 2 * Math.PI / 30)
                val turn = if (!dark && v > 4) 0.15 * sin(t * 2 * Math.PI / 23) else 0.0
                val was = v
                v = (v + a * dt).coerceIn(0.0, 20.0)
                heading += turn * dt
                lat += v * cos(heading) * dt / 111_200; lon += v * sin(heading) * dt / 66_900
                if (sensors) {
                    val shake = if (v > 0.3) 0.25 else 0.03
                    fun n(s: Double) = (rnd.nextGaussian() * s).toFloat()
                    // The phone lies flat, its top to the front: x right, y ahead, z up. A turn to the right is a negative one about z.
                    source.take((t * 1e9).toLong(), false, floatArrayOf((v * turn).toFloat() + n(shake), ((v - was) / dt).toFloat() + n(shake), 9.81f + n(shake)))
                    source.take((t * 1e9).toLong(), true, floatArrayOf(n(0.003), n(0.003), (-turn).toFloat() + n(0.003)))
                }
                if (i % 50 == 0) {
                    source.give(f)
                    last = if (dark) f.predict(t) else f.update(t, lat, lon, 5.0, v, if (v > 1) (Math.toDegrees(heading) + 360) % 360 else Double.NaN)
                }
            }
            assertEquals("the car does stand", 0.0, v, 0.0)
            last
        }
    }

    @Test fun a_stop_without_gps_is_felt() {
        val with = speedAfter(sensors = true)
        assertTrue(with.coasting)
        assertEquals("felt", 0.0, with.sensedMps, 1.5)
        assertTrue("$with", with.speedMps < 2)
        val without = speedAfter(sensors = false)
        assertTrue("nothing felt", without.sensedMps.isNaN())
    }

    @Test fun nobody_takes_the_readings() {
        val s = MotionSource(null, Handler(Looper.getMainLooper()))
        repeat(5_000) { s.take(it * 20_000_000L, false, floatArrayOf(0f, 0f, 9.8f)) } // does not grow, does not fall over
        s.start(); s.stop()
    }
}
