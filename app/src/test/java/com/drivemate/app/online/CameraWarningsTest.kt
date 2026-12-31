package com.drivemate.app.online

import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.ui.ScreenTestApp
import java.io.File
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** "Speed camera warnings" in Settings: a camera on real Oldham roads, with it on and with it off. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class CameraWarningsTest {
    private fun old(name: String) = File(javaClass.classLoader!!.getResource("update/old/$name")!!.path).path
    @After fun none() { Navigation.setRoadside(ByteArray(0)) }

    /** What was said, and how often a camera was on the screen, driving the route at 25 mph. */
    private fun drive(on: Boolean): Pair<List<String>, Int> = RoutingCore.open(old("uk.dmcore")).use { core -> WayDetails.open(old("uk.dmcore.ways")).use { ways ->
        Planner.plan(core, ways, 53.517, -2.105, 53.512, -2.100, Double.NaN, 0).use { plan ->
            val p = plan.options.first().points
            val k = p.size / 4 * 2
            val heading = { i: Int -> (Math.toDegrees(Math.atan2((p[i + 1] - p[i - 1]) * Math.cos(Math.toRadians(p[i])), p[i] - p[i - 2])) + 360) % 360 }
            Navigation.setRoadside("C\t${(p[k] + p[k - 2]) / 2}\t${(p[k + 1] + p[k - 1]) / 2}\t${heading(k).toInt()}\t0\t30\n".toByteArray())
            Navigation(core, ways).use { nav ->
                nav.setSpeech(0.0, true, on)
                nav.startWith(plan, 0, 0)
                val said = mutableListOf<String>()
                var shown = 0
                var t = 0.0
                for (i in 2 until p.size step 2) {
                    val n = maxOf(1, (com.drivemate.app.engine.Engine.distanceM(p[i - 2], p[i - 1], p[i], p[i + 1]) / 11).toInt())
                    for (j in 0 until n) {
                        val f = j.toDouble() / n
                        val s = nav.update(GpsFilter.Estimate(p[i - 2] + (p[i] - p[i - 2]) * f, p[i - 1] + (p[i + 1] - p[i - 1]) * f, 11.0, heading(i), 5.0, false, t++))
                        said += s.say
                        if (s.camerasAhead > 0) shown++
                    }
                }
                said to shown
            }
        }
    } }

    @Test fun on_it_is_said_once_and_shown_off_it_is_neither() {
        val on = drive(true)
        assertEquals("${on.first}", 1, on.first.count { "camera" in it })
        assertTrue(on.second > 0)
        val off = drive(false)
        assertEquals("${off.first}", 0, off.first.count { "camera" in it })
        assertEquals(0, off.second)
        assertEquals("nothing else changes", on.first.filter { "camera" !in it }.size, off.first.size)
    }
}
