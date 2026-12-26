package com.drivemate.app.online

import com.drivemate.app.ui.ScreenTestApp
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.time.Instant

/** In the shape of a real answer of 26 December 2026, with places made up. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class NationalHighwaysTest {
    private val now = Instant.parse("2026-12-26T15:00:00Z").toEpochMilli()
    private val south = "51.90 -2.15 51.89 -2.15 51.88 -2.15"

    private fun line(pos: String, bound: String = "southBound") =
        """{"locLinearLocation":{"gmlLineString":{"locGmlLineString":{"srsName":"ESPG::4326","posList":"$pos"}},"supplementaryPositionalDescription":{"carriageway":[{"carriagewayExtensionG":{"impactOnCarriageway":{"numberOfLanesRestricted":4,"numberOfOperationalLanes":4}}}]}},"locSingleRoadLinearLocation":{"linearWithinLinearElement":[{"directionOnLinearSection":"$bound"}]}}"""

    private fun record(type: String = "carriagewayClosures", status: String = "active", start: String = "2026-12-26T12:49:31.31Z", end: String = "2026-12-26T13:04:31.31Z",
                       heard: String = "2026-12-26T14:58:44.44Z", where: String = line(south)) =
        """{"sitRoadOrCarriagewayOrLaneManagement":{"idG":"x","situationRecordVersionTime":"$heard","validity":{"validityStatus":"$status","validityTimeSpecification":{"overallStartTime":"$start","overallEndTime":"$end"}},"roadOrCarriagewayOrLaneManagementType":{"value":"$type"},"locationReference":$where}}"""

    private fun page(vararg records: String) = """{"D2Payload":{"situation":[{"idG":"s","situationRecord":[${records.joinToString(",")}]}]}}"""
    private fun kinds(planned: Boolean, vararg r: String) = NationalHighways.read(page(*r), planned, now).map { it.category }

    @Test fun a_road_closed_without_warning() {
        val l = NationalHighways.read(page(record()), false, now)
        // "Four lanes restricted, four operational" is all of them shut; and its end, a quarter of an hour on, is no end.
        assertEquals(listOf(8), l.map { it.category })
        assertEquals("latitude first, the way the traffic goes", listOf(51.90, -2.15, 51.89, -2.15, 51.88, -2.15), l[0].points.toList())
        assertEquals("over", emptyList<Int>(), kinds(false, record(status = "suspended")))
        assertEquals("not heard of since the morning before", emptyList<Int>(), kinds(false, record(heard = "2026-12-25T14:00:00Z")))
        assertEquals("only lanes", listOf(7), kinds(false, record(type = "laneClosures")))
        assertEquals("something else", emptyList<Int>(), kinds(false, record(type = "speedLimit")))
        assertEquals("drawn against the way it is said to go: no road is shut", listOf(7), kinds(false, record(where = line(south, "northBound"))))
        assertEquals("a ring road's way says nothing", listOf(8), kinds(false, record(where = line(south, "clockwise"))))
    }

    @Test fun works() {
        fun night(status: String, start: String, end: String) = record(status = status, start = start, end = end)
        assertEquals("on now, and confirmed", listOf(8), kinds(true, night("active", "2026-12-26T14:00:00Z", "2026-12-26T20:00:00Z")))
        assertEquals("not confirmed: a warning", listOf(9), kinds(true, night("planned", "2026-12-26T14:00:00Z", "2026-12-26T20:00:00Z")))
        assertEquals("tonight", emptyList<Int>(), kinds(true, night("planned", "2026-12-26T21:00:00Z", "2026-12-27T05:00:00Z")))
        assertEquals("over, though it stays active for a week", emptyList<Int>(), kinds(true, night("active", "2026-12-25T21:00:00Z", "2026-12-26T05:00:00Z")))
    }

    @Test fun many_pieces_and_bad_ones() {
        val group = """{"locLocationGroupByList":{"locationContainedInGroup":[${line(south)},${line("51.80 -2.2 51.79 -2.2")},${line(south)}]}}"""
        assertEquals("each once", listOf(8, 8), kinds(false, record(where = group)))
        assertEquals("a bad entry does not spoil the rest", listOf(8), kinds(false, "{\"sitRoadOrCarriagewayOrLaneManagement\":{\"validity\":5}}", record()))
        assertEquals("not in this country, or the wrong way round", emptyList<Int>(), kinds(false, record(where = line("-2.15 51.9 -2.15 51.8"))))
        assertTrue(runCatching { NationalHighways.read("{\"error\":1}", false, now) }.isFailure)
        assertTrue(NationalHighways.read("""{"D2Payload":{}}""", false, now).isEmpty())
    }

    private val england = TrafficLayer.Box(51.5, -2.5, 52.0, -2.0)

    @Test fun pages_and_how_often() {
        var t = now; val asked = mutableListOf<String>(); var fail: Exception? = null
        val nh = NationalHighways("k", { t }) { a, k ->
            assertEquals("k", k); assertFalse("the key is in no address", "k=" in a && "key" in a.lowercase()); asked += a; fail?.let { throw it }
            if ("planned&" in a && "unplanned" !in a) NationalHighways.Page(page(), null)
            else if ("pageCursor" in a) NationalHighways.Page(page(record(where = line("51.80 -2.2 51.79 -2.2"))), null) else NationalHighways.Page(page(record()), "abc")
        }
        assertEquals(2, nh.incidents(england)!!.size)
        assertEquals(3, asked.size)
        assertTrue(asked[0], asked[0].endsWith("closureType=unplanned&startDateTime=2026-12-25T15:00:00&endDateTime=2026-12-26T17:00:00"))
        assertEquals("${NationalHighways.URL}?pageCursor=abc", asked[1])
        t += 60_000; nh.incidents(england)
        assertEquals("kept", 3, asked.size)
        assertEquals("only what is there", 0, nh.incidents(TrafficLayer.Box(53.0, -2.5, 53.5, -2.0))!!.size)
        assertEquals("Scotland is not England", 0, nh.incidents(TrafficLayer.Box(57.0, -4.5, 57.5, -4.0))!!.size)
        // A refused key is left alone for half an hour, and what is known lasts an hour.
        fail = Http.Refused(401, "no"); t += 6 * 60_000; assertEquals(2, nh.incidents(england)!!.size)
        val n = asked.size
        t += 20 * 60_000; nh.incidents(england); assertEquals(n, asked.size)
        t += 40 * 60_000; assertNull(nh.incidents(england))
        assertEquals("no", nh.trouble)
    }

    @Test fun the_key_goes_nowhere_else() {
        assertEquals("${NationalHighways.URL}?pageCursor=2", NationalHighways.follow("${NationalHighways.URL}?pageCursor=2"))
        for (bad in listOf("http://${NationalHighways.HOST}/roads/v2.0/closures?pageCursor=2", "https://example.com/x", "https://${NationalHighways.HOST}.example.com/x", "https://${NationalHighways.HOST}@example.com/x", "https://${NationalHighways.HOST}:8443/x"))
            assertNull(bad, NationalHighways.follow(bad))
    }

    @Test fun beside_the_other_news() {
        val calls = mutableListOf<String>()
        fun online(tomtom: String, highways: String) = Online({ tomtom }, { "" }, { TomTom(it, "http://127.0.0.1:1") }, highwaysKey = { highways },
            highways = { k -> calls += k; NationalHighways(k, { now }) { _, _ -> NationalHighways.Page(page(record(), record(type = "laneClosures", where = line("51.80 -2.2 51.79 -2.2"))), null) } })
        assertNull("no key, nobody asked", online("", "").incidents(51.5, -2.5, 52.0, -2.0)); assertFalse(online("", "").canTrouble)
        val o = online("", "abc")
        assertTrue(o.canTrouble && !o.canTraffic)
        assertEquals(setOf(8, 7), o.incidents(51.5, -2.5, 52.0, -2.0)!!.map { it.category }.toSet())
        o.incidents(51.5, -2.5, 52.0, -2.0)
        assertEquals("one for a key", listOf("abc"), calls)
        // TomTom has no answer here: the closures still count, and only those.
        assertEquals(setOf(8), online("t", "abc").incidents(51.5, -2.5, 52.0, -2.0)!!.map { it.category }.toSet())
    }

    @Test fun ways() {
        assertEquals(180.0, Compass.of("southBound")!!, 0.0); assertEquals(45.0, Compass.of("North Eastbound")!!, 0.0); assertNull(Compass.of("Both directions")); assertNull(Compass.of(""))
        assertEquals(0.0, Compass.apart(doubleArrayOf(51.9, -2.0, 51.8, -2.0), 180.0), 0.01)
    }

    @Test fun the_test_button() {
        assertEquals("Works. Closed now without warning: 1 stretch of road, and lanes shut on 0 more.", NationalHighways("k", { now }) { _, _ -> NationalHighways.Page(page(record()), null) }.test())
        assertTrue(runCatching { NationalHighways("k", { now }) { _, _ -> NationalHighways.Page("<html>", null) }.test() }.exceptionOrNull() is java.io.IOException)
    }
}
