package com.drivemate.app.data

import com.drivemate.app.engine.TripConditions
import com.drivemate.app.online.TrafficLayer
import com.drivemate.app.online.Tfl
import com.drivemate.app.ui.ScreenTestApp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File
import java.time.LocalDate
import java.time.LocalDateTime

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class ArrivalsTest {
    @get:Rule val tmp = TemporaryFolder()

    /** gov.uk's bank holidays for England and Wales, but for one-off ones. */
    @Test fun bank_holidays() {
        val real = mapOf(
            2021 to "01-01 04-02 04-05 05-03 05-31 08-30 12-27 12-28", 2022 to "01-03 04-15 04-18 05-02 08-29 12-26 12-27",
            2024 to "01-01 03-29 04-01 05-06 05-27 08-26 12-25 12-26", 2025 to "01-01 04-18 04-21 05-05 05-26 08-25 12-25 12-26",
            2026 to "01-01 04-03 04-06 05-04 05-25 08-31 12-25 12-28", 2027 to "01-01 03-26 03-29 05-03 05-31 08-30 12-27 12-28",
        )
        for ((y, days) in real) {
            for (d in days.split(' ')) assertTrue("$y-$d", TripConditions.bankHoliday(LocalDate.parse("$y-$d")))
            val weekdays = generateSequence(LocalDate.of(y, 1, 1)) { it.plusDays(1) }.takeWhile { it.year == y }.filter { it.dayOfWeek.value < 6 && TripConditions.bankHoliday(it) }.map { "%02d-%02d".format(it.monthValue, it.dayOfMonth) }.toList()
            // In 2022 the spring one was moved for the Jubilee: we have it in its usual place.
            assertEquals("$y", days.split(' ').toSet(), weekdays.toSet() - (if (y == 2022) setOf("05-30") else emptySet()))
        }
    }

    @Test fun a_bank_holiday_is_as_quiet_as_a_sunday() {
        val monday = TripConditions.now(1.0, LocalDateTime.of(2026, 12, 21, 8, 30))
        val holiday = TripConditions.now(1.0, LocalDateTime.of(2026, 12, 28, 8, 30))
        assertTrue(holiday.busyness < 0.6 * monday.busyness)
        assertEquals(8.5 * 60, monday.minute, 0.0)
        assertEquals(6 * 1440 + 8.5 * 60, holiday.minute, 0.0)
        assertTrue("live traffic: no clock", TripConditions.quiet(1.1).minute < 0)
    }

    private fun drive(said: Int, took: Int, miles: Double, live: Boolean = false, one: Boolean = true) = ArrivalLog.Drive(1, said * 60.0, took * 60.0, miles * 1609.344, live, one)

    @Test fun how_right_the_times_were() {
        val log = ArrivalLog(File(tmp.root, "a.jsonl"))
        assertTrue(ArrivalLog.lines(log.read()).isEmpty())
        repeat(6) { log.add(drive(22, 20, 6.0)) }       // town, 10% too long
        repeat(6) { log.add(drive(90, 100, 90.0, live = true)) } // fast, 10% too short
        log.add(drive(20, 200, 5.0))  // left running: not counted
        log.add(drive(30, 60, 12.0, one = false)) // went another way: kept, but not in the score
        assertEquals(13, log.read().size)
        assertEquals(listOf("Arrival times: 10% out over 12 drives", "In town: 10% out over 6 drives, mostly said too long", "Mostly fast roads: 10% out over 6 drives, mostly said too short",
            "With live traffic: 10% out over 6 drives, mostly said too short", "Without it: 10% out over 6 drives, mostly said too long"), ArrivalLog.lines(log.read()))
        assertFalse("no places are kept", File(tmp.root, "a.jsonl").readText().contains("lat"))
    }

    private val now = java.time.Instant.parse("2026-12-26T12:00:00Z").toEpochMilli()
    private fun entry(status: String = "Active", from: String = "2026-12-26T08:00:00Z", to: String = "2026-12-26T18:00:00Z", severity: String = "Serious", category: String = "Works", streets: String = "") =
        """{"id":"TIMS-1","point":"[-0.0884,51.4943]","severity":"$severity","category":"$category","subCategory":"","status":"$status","startDateTime":"$from","endDateTime":"$to"$streets}"""
    private fun street(closure: String, ways: String) = ""","streets":[{"name":"[A3] X","closure":"$closure","directions":"$ways","segments":[{"toid":"1","lineString":"[[-0.10,51.50],[-0.11,51.51]]"}]}]"""

    @Test fun london_closures() {
        val both = Tfl.read("[${entry(streets = street("Closed", "Both directions"))}]", now)
        assertEquals("each way", listOf(8, 8), both.map { it.category })
        assertEquals(listOf(51.50, -0.10, 51.51, -0.11), both[0].points.toList())
        assertEquals(listOf(51.51, -0.11, 51.50, -0.10), both[1].points.toList())
        assertEquals(listOf(8, 8), Tfl.read("[${entry(streets = street("Closed", "All approaches"))}]", now).map { it.category })
        // The line is drawn to the north-west: that way for northbound, and turned round for southbound.
        assertEquals(listOf(8 to 51.50), Tfl.read("[${entry(streets = street("Closed", "Northbound"))}]", now).map { it.category to it.points[0] })
        assertEquals(listOf(8 to 51.51), Tfl.read("[${entry(streets = street("Closed", "Southbound"))}]", now).map { it.category to it.points[0] })
        assertEquals("which way is not said: no road is shut", listOf(7, 7), Tfl.read("[${entry(streets = street("Closed", "One way"))}]", now).map { it.category })
        assertTrue("open", Tfl.read("[${entry(streets = street("Open", "Both directions"))}]", now).isEmpty())
        assertTrue("not yet", Tfl.read("[${entry(from = "2026-12-27T08:00:00Z", to = "2026-12-28T08:00:00Z", streets = street("Closed", "Both directions"))}]", now).isEmpty())
        assertTrue("over", Tfl.read("[${entry(to = "2026-12-26T11:00:00Z", streets = street("Closed", "Both directions"))}]", now).isEmpty())
        assertTrue("planned", Tfl.read("[${entry(status = "Scheduled", streets = street("Closed", "Both directions"))}]", now).isEmpty())
        assertTrue("one bad entry does not spoil the rest", Tfl.read("[{\"status\":\"Active\",\"startDateTime\":\"x\"},${entry(category = "Collisions")}]", now).size == 1)
        assertEquals(listOf(14), Tfl.read("[${entry(category = "Breakdowns", severity = "Moderate")}]", now).map { it.category })
        assertTrue("roadworks known as a place only are no news", Tfl.read("[${entry(category = "Works", severity = "Minimal")}]", now).isEmpty())
    }

    @Test fun london_only_and_not_too_often() {
        var t = now; var asked = 0; var works = true
        val tfl = Tfl({ t }) { asked++; if (!works) throw java.io.IOException("no signal"); "[${entry(streets = street("Closed", "Both directions"))}]" }
        val london = TrafficLayer.Box(51.4, -0.2, 51.6, 0.0)
        assertEquals(0, tfl.incidents(TrafficLayer.Box(53.3, -2.4, 53.6, -2.0))!!.size)
        assertEquals("Manchester is not asked about", 0, asked)
        assertEquals(2, tfl.incidents(london)!!.size)
        t += 60_000; tfl.incidents(london)
        assertEquals(1, asked)
        works = false; t += 6 * 60_000
        assertEquals("the last news still counts", 2, tfl.incidents(london)!!.size)
        t += 20 * 60_000
        assertNull("but not for ever", tfl.incidents(london))
    }

    @Test fun a_crash_known_as_a_place() {
        val crash = Tfl.read("[${entry(category = "Traffic Incidents", severity = "Severe")},${entry(category = "Collisions")}]", now)
        assertEquals(listOf(3, 1), crash.map { it.category })
        val route = doubleArrayOf(51.4900, -0.0884, 51.4960, -0.0884, 51.4960, -0.0800)
        assertEquals("the bit of road beside it", listOf(51.4900, -0.0884, 51.4960, -0.0884), Tfl.onRoute(crash, route)[0].points.toList())
        assertTrue("another road", Tfl.onRoute(crash, doubleArrayOf(51.4900, -0.0890, 51.4960, -0.0890)).isEmpty())
    }
}
