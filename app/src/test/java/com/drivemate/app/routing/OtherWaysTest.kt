package com.drivemate.app.routing

import com.drivemate.app.routing.SharedHazards.Hazard
import com.drivemate.app.routing.SharedHazards.Kind
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** Hazards as messages, texts about a trip, and when a break is due: no phone needed. */
class OtherWaysTest {
    private val now = 1_782_000_000_000L // a whole minute
    private val flood = Hazard(Kind.Flood, "A361", 51.20911, -2.64712, 352.0, now)

    @Test fun a_hazard_comes_back_as_it_was_sent() = assertEquals(flood, SharedHazards.read("Look at this!\n" + SharedHazards.text(flood), now + 60_000))

    @Test fun what_is_no_hazard_is_not_taken_for_one() {
        assertNull(SharedHazards.read("See you at 5", now))
        assertNull("over", SharedHazards.read(SharedHazards.text(flood), now + 25 * 3_600_000L))
        assertNull("not in the UK", SharedHazards.read(SharedHazards.text(flood.copy(lat = 40.0)), now))
        assertNull("from the future", SharedHazards.read(SharedHazards.text(flood), now - 3_600_000))
        val odd = SharedHazards.read(SharedHazards.text(flood).replace("A361", "A361 <b>http://x.y</b>").replace("Flood", "Free money"), now)
        assertEquals(Kind.Other, odd?.kind)
        assertFalse(odd!!.road.contains('<') || odd.road.contains(':'))
    }

    @Test fun met_on_the_way_and_only_going_its_way() {
        val north = doubleArrayOf(51.200, -2.647, 51.220, -2.647)
        val south = doubleArrayOf(51.220, -2.647, 51.200, -2.647)
        val hole = Hazard(Kind.Pothole, "", 51.210, -2.647, 0.0, now)
        assertEquals(1113.0, SharedHazards.along(north, listOf(hole)).single().first, 10.0)
        assertTrue(SharedHazards.along(south, listOf(hole)).isEmpty())
        assertEquals("a flood is there both ways", 1, SharedHazards.along(south, listOf(hole.copy(kind = Kind.Flood))).size)
        assertTrue("on another road", SharedHazards.along(north, listOf(hole.copy(lon = -2.640))).isEmpty())
    }

    @Test fun texts_only_when_the_arrival_really_changes() {
        val p = TripTexts.Plan()
        val min = 60_000L
        assertNull("nothing before the first", p.later(now, now))
        p.start(now, now + 60 * min)
        assertNull("too soon", p.later(now + 5 * min, now + 90 * min))
        assertNull("too little", p.later(now + 20 * min, now + 65 * min))
        assertNotNull(p.later(now + 20 * min, now + 75 * min))
        assertNotNull(p.later(now + 40 * min, now + 95 * min))
        assertNotNull(p.later(now + 60 * min, now + 120 * min))
        assertNull("the last is kept for the end", p.later(now + 80 * min, now + 160 * min))
        p.end(arrived = true)
        assertEquals(TripTexts.MOST, p.sent)
    }

    @Test fun a_break_after_two_hours_and_a_queue_is_none() {
        fun run(c: BreakClock, from: Long, minutes: Int, mps: Double): Pair<Long, Int> { var t = from; var said = 0; repeat(minutes * 20) { t += 3_000; if (c.tick(t, mps)) said++ }; return t to said }
        val c = BreakClock()
        val (a, none) = run(c, 1_000, 100, 20.0)
        val (b, still) = run(c, a, 10, 0.0)
        val (d, one) = run(c, b, 15, 20.0)
        assertEquals(listOf(0, 0, 1), listOf(none, still, one))
        val (e, _) = run(c, d, 16, 0.0)
        assertEquals("rested", 0, run(c, e, 100, 20.0).second)
    }
}
