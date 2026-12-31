package com.drivemate.app.online

import com.drivemate.app.data.RoadReviews
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.ui.ScreenTestApp
import com.sun.net.httpserver.HttpServer
import java.io.File
import java.net.InetSocketAddress
import org.json.JSONArray
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * A whole drive on real Oldham roads with a stand-in for TomTom (its documented format, no key, no internet):
 * its limit is shown, the difference is asked about afterwards, and the driver's answer counts on the next drive.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class RoadFactsTest {
    private val app = RuntimeEnvironment.getApplication()
    private val asked = java.util.Collections.synchronizedList(mutableListOf<String>())
    private lateinit var server: HttpServer
    private lateinit var tomtom: TomTom
    private var refuse: (String) -> Boolean = { false }
    /** Every road is 64 km/h (40 mph), with two lanes before the end. */
    private var kmh = 64

    @Before fun start() {
        File(app.filesDir, "road-reviews.json").delete()
        Navigation.setAnswers(emptyList())
        server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x ->
            val url = x.requestURI.toString()
            asked += url
            val pts = JSONObject(String(x.requestBody.readBytes())).getJSONArray("supportingPoints")
            val sections = JSONArray()
            if ("speedLimit" in url) sections.put(JSONObject().put("sectionType", "SPEED_LIMIT").put("startPointIndex", 0)
                .put("endPointIndex", pts.length() - 1).put("maxSpeedLimitInKmh", kmh))
            if ("lanes" in url) sections.put(JSONObject("""{"sectionType":"LANES","startPointIndex":0,"endPointIndex":1,
                "lanes":[{"directions":["LEFT"],"follow":"LEFT"},{"directions":["STRAIGHT","SLIGHT_RIGHT"]}],"laneSeparators":["SINGLE_SOLID"]}"""))
            val body = JSONObject().put("routes", JSONArray().put(JSONObject().put("sections", sections)
                .put("legs", JSONArray().put(JSONObject().put("points", pts))))).toString().toByteArray()
            x.sendResponseHeaders(if (refuse(url)) 403 else 200, body.size.toLong())
            x.responseBody.use { it.write(body) }
        }
        server.start()
        tomtom = TomTom("test-only", "http://127.0.0.1:${server.address.port}")
    }

    @After fun stop() {
        server.stop(0)
        Navigation.setAnswers(emptyList())
    }


    private class Drive(val limits: Set<Int>, val differences: List<Navigation.Difference>, val metres: Double)

    /** Drives the route at 25 mph, a fix a second, straight along its points. */
    private fun drive(online: Boolean): Drive = RoutingCore.open(old("uk.dmcore")).use { core ->
        WayDetails.open(old("uk.dmcore.ways")).use { ways ->
            Planner.plan(core, ways, 53.517, -2.105, 53.512, -2.100, Double.NaN, 0).use { plan ->
                Navigation(core, ways).use { nav ->
                    nav.startWith(plan, 0, 0)
                    val pts = nav.routePoints()
                    if (online) nav.setProvider(TrafficLayer.layFacts(pts, tomtom.roadFacts(pts, listOf("speedLimit", "lanes"))))
                    val limits = mutableSetOf<Int>()
                    var t = 0.0
                    var total = 0.0
                    for (i in 1 until pts.size / 2) {
                        val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_195.0
                        val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_195.0 * Math.cos(Math.toRadians(pts[2 * i]))
                        val len = Math.hypot(dx, dy)
                        val heading = (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360
                        var at = 11.0 - total % 11.0
                        while (at < len) {
                            val f = at / len
                            val s = nav.update(GpsFilter.Estimate(pts[2 * i - 2] + (pts[2 * i] - pts[2 * i - 2]) * f,
                                pts[2 * i - 1] + (pts[2 * i + 1] - pts[2 * i - 1]) * f, 11.0, heading, 5.0, false, t))
                            assertFalse("no reroute", s.rerouted)
                            if (s.speedLimitMph > 0) limits += s.speedLimitMph
                            t += 1
                            at += 11
                        }
                        total += len
                    }
                    Drive(limits, nav.differences(), total)
                }
            }
        }
    }

    private fun old(name: String) = File(javaClass.classLoader!!.getResource("update/old/$name")!!.path).path

    @Test fun limits_are_shown_in_mph_asked_about_and_corrected_by_the_driver() {
        val plain = drive(online = false)
        assertTrue("our map's limits: ${plain.limits}", plain.limits.isNotEmpty() && 40 !in plain.limits)
        assertTrue(plain.differences.isEmpty())

        val live = drive(online = true)
        assertEquals("TomTom's 64 km/h is a 40 sign", setOf(40), live.limits)
        assertTrue("differences: ${live.differences}", live.differences.isNotEmpty())
        val ours = live.differences.filter { !it.lanes && it.mapMph > 0 }
        assertTrue(ours.all { it.road.isNotBlank() && it.way > 0 && it.mapMph in plain.limits })

        // The questions are kept, without TomTom's figure anywhere in them.
        val reviews = RoadReviews(app)
        reviews.driven(1000L, live.differences, "2026-12-22")
        assertTrue(reviews.waiting.isNotEmpty() && reviews.waiting.size <= RoadReviews.A_DRIVE)
        val kept = JSONArray(File(app.filesDir, "road-reviews.json").readText())
        for (i in 0 until kept.length()) for (k in kept.getJSONObject(i).keys())
            if (k in listOf("mph", "mapMph")) assertFalse(kept.getJSONObject(i).getInt(k) == 40)
        // Not asked twice for the next drive along the same roads.
        val before = RoadReviews(app).all.value.size
        RoadReviews(app).apply { driven(2000L, live.differences, "2026-12-22"); assertEquals(before, all.value.size) }

        // The driver saw 20 on the first one: that is what counts next time, whatever TomTom says.
        val first = reviews.waiting.first { !it.place.lanes }
        reviews.answer(first, mph = 20)
        assertEquals(20, RoadReviews(app).all.value.first { it.place.points == first.place.points }.mph)
        Navigation.setAnswers(reviews.answers())
        val next = drive(online = true)
        assertTrue("both limits: ${next.limits}", next.limits == setOf(20, 40))
        assertTrue("not asked again", next.differences.none { !it.lanes && it.way == first.place.way })
    }

    @Test fun a_key_without_lanes_still_gives_limits_and_is_not_asked_for_lanes_again() {
        val online = Online({ "test-only" }, { "" }, tomtom = { tomtom })
        val route = doubleArrayOf(53.517, -2.105, 53.518, -2.103, 53.519, -2.101)
        refuse = { "lanes" in it }
        val f = online.roadFacts(route)!!
        assertEquals(listOf(40), f.limits.map { it.mph })
        assertTrue(f.lanes.isEmpty())
        asked.clear()
        assertNotNull(online.roadFacts(route))
        assertEquals(1, asked.size)
        assertFalse(asked[0], "lanes" in asked[0])
        // Neither: an empty answer, and then no asking at all.
        refuse = { true }
        assertTrue(online.roadFacts(route)!!.limits.isEmpty())
        asked.clear()
        assertTrue(online.roadFacts(route)!!.limits.isEmpty())
        assertEquals(0, asked.size)
        // No signal is not "this key cannot".
        server.stop(0)
        assertNull(Online({ "test-only" }, { "" }, tomtom = { tomtom }).roadFacts(route))
    }

    @Test fun lanes_come_in_our_words() {
        val f = tomtom.roadFacts(doubleArrayOf(53.517, -2.105, 53.518, -2.103, 53.519, -2.101), listOf("lanes"))
        assertEquals("left*left|through;slight_right", f.lanes.single().lanes)
    }
}
