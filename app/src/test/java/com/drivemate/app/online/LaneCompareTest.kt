package com.drivemate.app.online

import com.drivemate.app.online.LaneCompare.Mark
import java.io.File
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class LaneCompareTest {
    private val c = LaneCompare(File("src/main/assets/roadside/lane-compare.tsv").readText())

    /** The lanes that are truly there, up to the junction. */
    private fun truth(j: LaneCompare.Junction, spoil: (List<Boolean>) -> List<Boolean> = { it }): RoadFacts {
        if (j.need == "no" || j.use == "?") return RoadFacts(j.path, emptyList(), emptyList())
        val here = (0 until j.path.size / 2).minBy { Math.hypot(j.path[2 * it] - j.lat, (j.path[2 * it + 1] - j.lon) * 0.6) }
        val m = j.use.trimStart('N', 'L', 'R').toInt()
        val size = j.total ?: (m + 2)
        val on = List(size) { i -> when (j.use[0]) { 'L' -> i < m; 'N' -> i >= m; else -> i >= size - m } }
        val lanes = spoil(on).joinToString("|") { if (it) "through*through" else "left" }
        return RoadFacts(j.path, emptyList(), listOf(RoadFacts.Piece(maxOf(0, here - 1), maxOf(1, here), lanes = lanes)))
    }

    @Test fun the_true_lanes_are_right_everywhere() {
        assertEquals(117, c.junctions.size)
        for (j in c.junctions) assertEquals("${j.n} ${j.road}", Mark.Right, LaneCompare.mark(j, truth(j)))
    }

    @Test fun other_lanes_are_wrong_and_none_are_missing() {
        for (j in c.junctions.filter { it.need == "yes" }) {
            assertEquals("${j.n}", Mark.Wrong, LaneCompare.mark(j, truth(j) { on -> on.map { !it } }))
            assertEquals("${j.n}", Mark.Missing, LaneCompare.mark(j, RoadFacts(j.path, emptyList(), emptyList())))
            // Every lane going our way is nothing to show.
            assertEquals("${j.n}", Mark.Missing, LaneCompare.mark(j, truth(j) { on -> on.map { true } }))
        }
    }

    @Test fun lanes_where_none_are_needed_count_against_it() {
        val j = c.junctions.first { it.need == "no" }
        val f = RoadFacts(j.path, emptyList(), listOf(RoadFacts.Piece(0, j.path.size / 2 - 1, lanes = "left|through*through")))
        assertEquals(Mark.NotNeeded, LaneCompare.mark(j, f))
    }

    @Test fun the_report_says_both_scores_and_where_they_differ() = runBlocking {
        var k = 0
        val text = c.run({ truth(c.junctions[k++]) })
        assertTrue(text, "DriveMate: 108 right, 7 wrong lanes, 2 missing" in text && "TomTom: 117 right" in text)
        assertTrue(text, "Different at: 9 M74 (DriveMate wrong lanes, TomTom right)" in text)
    }

    @Test fun a_key_without_lanes_is_said_not_scored() = runBlocking {
        val text = c.run({ RoadFacts(it, emptyList(), emptyList()) })
        assertTrue(text, "gave no lanes" in text && "right" !in text)
    }

    @Test fun a_refused_key_stops_it() {
        assertThrows(Http.Refused::class.java) { runBlocking { c.run({ throw Http.Refused(403, "The key was not accepted") }) } }
    }
}
