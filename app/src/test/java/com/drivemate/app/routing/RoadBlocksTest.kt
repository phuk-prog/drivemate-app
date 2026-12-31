package com.drivemate.app.routing

import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.engine.Engine
import com.drivemate.app.map.Heat
import com.drivemate.app.map.MapEngine
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.ui.theme.Sunlight
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class RoadBlocksTest {
    private val route = doubleArrayOf(51.50, -0.10, 51.51, -0.10, 51.51, -0.08, 51.52, -0.08) // 1,112 m, 1,384 m, 1,112 m

    private fun length(p: DoubleArray) = (1 until p.size / 2).sumOf { Engine.distanceM(p[2 * it - 2], p[2 * it - 1], p[2 * it], p[2 * it + 1]) }

    @Test fun the_road_ahead_and_no_more() {
        val a = RoadBlocks.ahead(route, 800.0, 805.0)
        assertEquals(805.0, length(a), 3.0)
        assertEquals("the corner is in it", 3, a.size / 2)
        assertTrue("near the end: what is left", length(RoadBlocks.ahead(route, 3300.0, 1609.0)) in 200.0..300.0)
        assertEquals(0, RoadBlocks.ahead(route, 3650.0, 500.0).size)
    }

    @Test fun kept_for_an_hour_and_taken_back() {
        var now = 1_000_000L
        val context = ApplicationProvider.getApplicationContext<android.app.Application>()
        val b = RoadBlocks(context) { now }
        b.clear()
        b.add(route); b.add(RoadBlocks.ahead(route, 0.0, 500.0))
        assertEquals("the app may have been closed", 2, RoadBlocks(context) { now }.incidents().size)
        b.undo()
        assertEquals(1, b.incidents().size)
        now += RoadBlocks.FOR_MS + 1
        assertEquals(0, b.incidents().size)
        assertEquals(0, RoadBlocks(context) { now }.all.value.size)
    }

    @Test fun a_hot_phone_draws_less_but_never_stops() {
        assertEquals(60, Heat.fps(MapEngine.Pace.Busy, false, 0, false))
        assertEquals(60, Heat.fps(MapEngine.Pace.Straight, false, 0, false))
        assertEquals("saving the battery", 30, Heat.fps(MapEngine.Pace.Driving, false, 0, true))
        assertEquals(15, Heat.fps(MapEngine.Pace.Busy, false, 3, false))
        assertEquals(10, Heat.fps(MapEngine.Pace.Still, false, 3, true))
        assertEquals("moved by hand", 60, Heat.fps(MapEngine.Pace.Still, true, 1, false))
    }

    @Test fun sunshine_that_lasts() {
        val s = Sunlight(ApplicationProvider.getApplicationContext())
        for (t in 1..3) s.seen(40_000f, t * 1000L)
        s.seen(3_000f, 4_000L) // a tree
        for (t in 5..8) s.seen(40_000f, t * 1000L)
        assertFalse(s.bright.value)
        s.seen(40_000f, 9_000L)
        assertTrue(s.bright.value)
        for (t in 10..20) s.seen(3_000f, t * 1000L) // under a bridge
        assertTrue(s.bright.value)
        s.seen(3_000f, 26_000L)
        assertFalse(s.bright.value)
    }
}
