package com.drivemate.app.online

import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.ui.ScreenTestApp
import com.sun.net.httpserver.HttpServer
import java.io.File
import java.io.IOException
import java.net.InetSocketAddress
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.assertThrows
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The driver's key is looked after: no hammering when it is refused or there is no signal, and no waste. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class KeyUseTest {
    private var clock = 1_766_534_400_000L // 24 Dec 2025
    private var kept: String? = null
    private fun use() = KeyUse({ clock }, { kept }, { kept = it })

    /** Asks every five seconds for [forMs]; how many requests really went out. */
    private fun asked(u: KeyUse, s: KeyUse.Service, forMs: Long, fail: () -> IOException?): Int {
        var n = 0
        val end = clock + forMs
        while (clock < end) {
            runCatching { u.ask(s) { n++; fail()?.let { throw it } } }
            clock += 5_000
        }
        return n
    }

    @Test fun refusals_and_lost_signal_are_not_hammered() {
        val hour = 3_600_000L
        val over = asked(use(), KeyUse.Service.Route, hour) { Http.Refused(403, "") }
        assertTrue("used up: $over an hour", over in 2..4)
        val busy = asked(use(), KeyUse.Service.Route, hour) { Http.Refused(429, "") }
        assertTrue("too many at once: $busy an hour", busy in 5..9)
        val down = asked(use(), KeyUse.Service.Route, hour) { Http.Refused(503, "") }
        assertTrue("service down: $down an hour", down in 15..30)
        val signal = asked(use(), KeyUse.Service.Route, hour) { IOException("no signal") }
        assertTrue("no signal: $signal an hour", signal in 15..30)
        // A question that made no sense says nothing about the key.
        assertEquals(12, asked(use(), KeyUse.Service.Route, 60_000) { Http.Refused(400, "") })
    }

    @Test fun it_starts_again_as_soon_as_it_works_and_one_service_does_not_stop_another() {
        val u = use()
        assertThrows(IOException::class.java) { u.ask(KeyUse.Service.Incidents) { throw IOException("tunnel") } }
        assertThrows(KeyUse.Waiting::class.java) { u.ask(KeyUse.Service.Incidents) { } }
        u.ask(KeyUse.Service.Route) { }
        clock += 15_000
        u.ask(KeyUse.Service.Incidents) { }
        u.ask(KeyUse.Service.Incidents) { }
        // Pressing Test forgets a refusal.
        assertThrows(IOException::class.java) { u.ask(KeyUse.Service.Search) { throw Http.Refused(403, "") } }
        u.forgetRefusals()
        u.ask(KeyUse.Service.Search) { }
    }

    @Test fun requests_are_counted_by_the_month_and_routine_checks_slow_down_near_the_free_limit() {
        val u = use()
        repeat(1_000) { u.ask(KeyUse.Service.Incidents) { } }
        assertEquals("1,000 traffic reports", u.summary())
        assertEquals(1, u.stretch(KeyUse.Service.Incidents))
        repeat(900) { u.ask(KeyUse.Service.Incidents) { } }
        assertEquals(2, u.stretch(KeyUse.Service.Incidents))
        val later = use() // the app was closed and opened again
        assertEquals(1_900, later.used(KeyUse.Service.Incidents))
        repeat(500) { later.ask(KeyUse.Service.Incidents) { } }
        assertEquals(4, later.stretch(KeyUse.Service.Incidents))
        clock += 9 * 86_400_000L // January
        assertEquals(0, later.used(KeyUse.Service.Incidents))
        assertEquals("", later.summary())
    }

    @Test fun answers_that_make_no_sense_are_no_answer() {
        var body = ""
        var code = 200
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x ->
            x.requestBody.readBytes()
            val b = body.toByteArray()
            x.sendResponseHeaders(code, if (b.isEmpty()) -1 else b.size.toLong())
            x.responseBody.use { it.write(b) }
        }
        server.start()
        try {
            val online = Online({ "test-only" }, { "" }, { TomTom("test-only", "http://127.0.0.1:${server.address.port}") })
            val route = doubleArrayOf(53.517, -2.105, 53.518, -2.103, 53.519, -2.101)
            val pts = """{"latitude":53.517,"longitude":-2.105},{"latitude":53.519,"longitude":-2.101}"""
            fun answer(summary: String, sections: String = "") =
                """{"routes":[{"summary":{$summary},"legs":[{"points":[$pts]}],"sections":[$sections]}]}"""
            for (bad in listOf("", "<html>Sign in to the car park Wi-Fi</html>", "{", "[]", "{}", """{"routes":[]}""", """{"routes":[{}]}""",
                answer(""), answer(""""travelTimeInSeconds":-5,"trafficDelayInSeconds":0"""),
                answer(""""travelTimeInSeconds":60,"trafficDelayInSeconds":10""", """{"sectionType":"TRAFFIC","startPointIndex":0,"endPointIndex":99}"""))) {
                body = bad
                online.use.forgetRefusals()
                assertNull(bad, online.traffic(route))
                online.use.forgetRefusals()
                assertTrue(bad, online.incidents(53.0, -2.2, 53.6, -2.0).isNullOrEmpty())
            }
            // The whole delay is what the drive takes over the same road clear, wherever it is named.
            body = answer(""""travelTimeInSeconds":900,"trafficDelayInSeconds":120,"noTrafficTravelTimeInSeconds":600""",
                """{"sectionType":"TRAFFIC","startPointIndex":0,"endPointIndex":1,"delayInSeconds":120,"magnitudeOfDelay":2}""")
            online.use.forgetRefusals()
            val t = online.traffic(route)!!
            assertEquals(300.0, t.delayS, 0.0)
            assertEquals(120.0, t.delays.single(), 0.0)
        } finally {
            server.stop(0)
        }
    }

    @Test fun a_delay_counts_down_through_its_queue_and_a_new_route_drops_it() {
        fun file(name: String) = File(javaClass.classLoader!!.getResource("update/old/$name")!!.path).path
        RoutingCore.open(file("uk.dmcore")).use { core ->
            WayDetails.open(file("uk.dmcore.ways")).use { ways ->
                Planner.plan(core, ways, 53.517, -2.105, 53.512, -2.100, Double.NaN, 0).use { plan ->
                    Navigation(core, ways).use { nav ->
                        nav.startWith(plan, 0, 0)
                        val pts = nav.routePoints()
                        val n = pts.size / 2
                        fun at(i: Int, t: Double) = nav.update(GpsFilter.Estimate(pts[2 * i], pts[2 * i + 1], 1.5, Double.NaN, 5.0, false, t))
                        assertNull("nothing known", at(0, 0.0).liveDelayS)
                        val a = n / 3
                        val b = n / 2
                        nav.setDelays(TrafficResult(900.0, 600.0, 300.0, pts, intArrayOf(a), intArrayOf(b), intArrayOf(2), doubleArrayOf(240.0)), 0.0)
                        val seen = (1 until n - 1).asSequence().map { at(it, it * 5.0) }.takeWhile { !it.rerouted && !it.arrived }.take(n * 4 / 5).mapNotNull { it.liveDelayS }.toList()
                        assertEquals(300.0, seen.first(), 15.0)
                        assertTrue("only ever down: $seen", seen.zipWithNext().all { (x, y) -> y <= x + 0.01 })
                        assertTrue("the queue is behind: ${seen.last()}", seen.size > b && seen.last() < 45.0)
                        assertTrue(nav.replan(pts[0], pts[1], Double.NaN))
                        assertNull(at(0, 9_000.0).liveDelayS)
                    }
                }
            }
        }
    }
}
