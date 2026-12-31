package com.drivemate.app.online

import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.routing.DriveController
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.ui.score
import com.drivemate.app.voice.Voice
import com.sun.net.httpserver.HttpServer
import java.io.File
import java.net.InetSocketAddress
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import org.json.JSONArray
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Planning, rerouting and the faster way with live trouble, on real Oldham roads and with a stand-in for TomTom. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class LiveRoutingTest {
    private val from = doubleArrayOf(53.517, -2.105)
    private val to = doubleArrayOf(53.512, -2.110)
    private fun file(name: String) = File(javaClass.classLoader!!.getResource("update/old/$name")!!.path)

    @After fun clear() { TrafficLayer.clearLive() }

    /** The middle fifth of a route, as a provider draws it. */
    private fun middle(pts: DoubleArray): DoubleArray {
        val n = pts.size / 2
        return pts.copyOfRange(2 * (n * 2 / 5), 2 * (n * 3 / 5))
    }

    private fun roads(use: (RoutingCore, WayDetails) -> Unit) = RoutingCore.open(file("uk.dmcore").path).use { c ->
        WayDetails.open(file("uk.dmcore.ways").path).use { w -> use(c, w) }
    }
    private fun plan(c: RoutingCore, w: WayDetails) = Planner.plan(c, w, from[0], from[1], to[0], to[1], Double.NaN, 0)

    @Test fun plans_and_reroutes_go_round_a_closed_road() = roads { c, w ->
        val usual = plan(c, w).use { it.options.first() }
        assertFalse(usual.closed)
        val shut = OnlineIncident(middle(usual.points), 8, 0.0)
        plan(c, w).use { before ->
            Navigation(c, w).use { nav ->
                nav.startWith(before, 0, 0)
                assertTrue("on some roads", TrafficLayer.setLive(c, listOf(shut)) > 0)
                plan(c, w).use { p ->
                    val best = p.options.first()
                    assertFalse("the best way is open", best.closed)
                    assertTrue("it is another way: ${TrafficLayer.newRoadM(usual.points, best.points)} m", TrafficLayer.newRoadM(usual.points, best.points) > 50)
                    assertTrue("the usual way is marked, and not first", p.options.drop(1).any { it.closed })
                    assertEquals(0, TrafficLayer.layIncidents(best.points, listOf(shut)).size)
                }
                // The drive under way: on its next plan it goes round too.
                nav.useLive()
                assertTrue(nav.replan(from[0], from[1], Double.NaN))
                assertEquals(0, TrafficLayer.layIncidents(nav.routePoints(), listOf(shut)).size)
                // The other side of the road being shut changes nothing.
                val back = shut.points.toList().chunked(2).reversed().flatten().toDoubleArray()
                TrafficLayer.setLive(c, listOf(OnlineIncident(back, 8, 0.0)))
                plan(c, w).use { assertEquals(usual.metres, it.options.first().metres, 1.0) }
                TrafficLayer.clearLive()
                plan(c, w).use { assertEquals(usual.metres, it.options.first().metres, 1.0) }
            }
        }
    }

    @Test fun a_long_queue_is_gone_round_and_a_short_one_is_not() = roads { c, w ->
        val usual = plan(c, w).use { it.options.first() }
        TrafficLayer.setLive(c, listOf(OnlineIncident(middle(usual.points), 6, 5.0)))
        plan(c, w).use { assertEquals(usual.metres, it.options.first().metres, 1.0) }
        TrafficLayer.setLive(c, listOf(OnlineIncident(middle(usual.points), 6, 1500.0)))
        plan(c, w).use { assertTrue(TrafficLayer.newRoadM(usual.points, it.options.first().points) > 100) }
    }

    private fun installed(): android.app.Application {
        val app = RuntimeEnvironment.getApplication()
        val dir = File(app.filesDir, "routing/map-2026-12-14").apply { mkdirs() }
        for (n in listOf("uk.dmcore", "uk.dmcore.ways")) file(n).copyTo(File(dir, n), overwrite = true)
        File(dir, CoreDownloader.MARKER).writeText("x")
        File(app.filesDir, "routing/current.txt").writeText("map-2026-12-14")
        return app
    }

    /** From the preview to a drive with its first positions. */
    private fun drive(r: RoutingController, app: android.app.Application): Pair<DriveController, GpsFilter.Estimate> {
        r.showPreview(SavedPlace("Work", "", to[0], to[1]), from[0], from[1], null, 0)
        val until = System.currentTimeMillis() + 20_000
        while (r.preview.value?.planning != false && System.currentTimeMillis() < until) Thread.sleep(10)
        assertNotNull("a route", r.preview.value?.plan)
        Thread.sleep(500) // the questions online have their answer, or none
        assertNull(r.startDrive(Voice(app), 0) { _, _, _ -> })
        val d = r.drive.value!!
        val pts = d.routePoints()
        val heading = Math.toDegrees(Math.atan2((pts[3] - pts[1]) * Math.cos(Math.toRadians(pts[0])), pts[2] - pts[0]))
        val e = GpsFilter.Estimate(pts[0], pts[1], 5.0, (heading + 360) % 360, 5.0, false, 1.0)
        d.onEstimate(e, 0)
        d.onEstimate(e.copy(tSeconds = 2.0), 1000)
        return d to e
    }

    /** What was still at work for a preview that is gone must not wipe what is known now: the list of live roads is one for the whole app. */
    @Test fun a_closed_controller_leaves_the_live_roads_alone() = roads { c, w ->
        val app = installed()
        val gone = RoutingController(app, CoroutineScope(Dispatchers.Unconfined), Online({ "" }, { "" }))
        gone.goRound(emptyList())
        gone.close()
        val usual = plan(c, w).use { it.options.first() }
        TrafficLayer.setLive(c, listOf(OnlineIncident(middle(usual.points), 8, 0.0)))
        gone.goRound(emptyList())
        plan(c, w).use { assertTrue(TrafficLayer.newRoadM(usual.points, it.options.first().points) > 50) }
    }

    @Test fun a_queue_is_on_the_line_of_the_drive_only_with_live_traffic() {
        val app = installed()
        val r = RoutingController(app, CoroutineScope(Dispatchers.Unconfined), Online({ "" }, { "" }))
        try {
            val (d, e) = drive(r, app)
            val quiet = d.ui.value.rail!!
            assertTrue("the car has only just left: ${quiet.car}", quiet.car in 0.0..0.2)
            assertTrue("no traffic known, none shown", quiet.marks.all { it.camera })
            val pts = d.routePoints()
            val n = pts.size / 2
            d.setTraffic(pts, TrafficResult(600.0, 120.0, 300.0, pts, intArrayOf(n / 2), intArrayOf(n * 3 / 4), intArrayOf(2), doubleArrayOf(300.0)), 0.0, 2000)
            d.onEstimate(e.copy(tSeconds = 3.0), 2000)
            val queue = d.ui.value.rail!!.marks.single { !it.camera }
            assertEquals(5, queue.minutes)
            assertTrue("where it is: $queue", queue.from > 0.2 && queue.to > queue.from && queue.to < 1.0)
            d.clearTraffic()
            d.onEstimate(e.copy(tSeconds = 4.0), 3000)
            assertTrue(d.ui.value.rail!!.marks.all { it.camera })
        } finally {
            r.close()
        }
    }

    @Test fun round_a_closed_road_only_on_a_yes() = score("Live traffic: closed road ahead, a way round is taken only on a yes") {
        val app = installed()
        val r = RoutingController(app, CoroutineScope(Dispatchers.Unconfined), Online({ "" }, { "" }))
        try {
            val (d, e) = drive(r, app)
            val was = d.routePoints()
            val shut = OnlineIncident(middle(was), 8, 0.0)
            r.goRound(listOf(shut))
            d.useLive()
            val f = r.fasterWay(e, to, DoubleArray(0), 0, was, null, closedAhead = true, nowMs = 1000)
            assertTrue("offered", f != null && f.closed)
            d.offer(f!!, 2000)
            d.onEstimate(e.copy(tSeconds = 3.0), 2000)
            assertNotNull("asked", d.ui.value.faster)
            assertTrue("not changed without a yes", was.contentEquals(d.routePoints()))
            d.onEstimate(e.copy(tSeconds = 60.0), 60_000)
            assertNull("the question goes", d.ui.value.faster)
            assertTrue("no answer is a no", was.contentEquals(d.routePoints()))
            d.offer(f, 61_000)
            d.stay()
            assertTrue("Stay stays", was.contentEquals(d.routePoints()))
            d.offer(f, 62_000)
            d.takeFaster()
            assertFalse("Take it takes it", was.contentEquals(d.routePoints()))
            assertEquals("round the closed road", 0, TrafficLayer.layIncidents(d.routePoints(), listOf(shut)).size)
        } finally {
            r.close()
        }
    }

    @Test fun no_key_a_refused_key_and_no_signal() {
        val app = installed()
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x -> x.requestBody.readBytes(); x.sendResponseHeaders(403, -1); x.close() }
        server.start()
        val nobody = java.net.ServerSocket(0).use { it.localPort }
        try {
            for ((what, key, port, says) in listOf(listOf("no key", "", "$nobody", ""), listOf("a refused key", "test-only", "${server.address.port}", "The key was not accepted"),
                listOf("no signal", "test-only", "$nobody", "No answer: check the signal"))) score("Live traffic: $what: said, and routes and directions work on") {
                val tomtom = TomTom("test-only", "http://127.0.0.1:$port")
                if (says.isNotEmpty()) assertEquals(says, runCatching { tomtom.test() }.exceptionOrNull()?.message)
                val r = RoutingController(app, CoroutineScope(Dispatchers.Unconfined), Online({ key }, { "" }, { tomtom }))
                try {
                    val ui = drive(r, app).first.ui.value
                    // Null is what the screen shows as "Traffic unavailable".
                    assertNull(ui.trafficDelayS)
                    assertTrue("on the route", ui.state!!.onRoute && ui.steps.size > 1 && ui.state!!.remainingS > 0)
                } finally {
                    r.close()
                }
            }
        } finally {
            server.stop(0)
        }
    }

    @Test fun a_faster_way_is_offered_only_when_it_is_worth_it() {
        val app = installed()
        var otherWayS = 500
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x ->
            val pts = JSONObject(String(x.requestBody.readBytes())).getJSONArray("supportingPoints")
            val body = JSONObject().put("routes", JSONArray().put(JSONObject()
                .put("summary", JSONObject().put("travelTimeInSeconds", otherWayS).put("trafficDelayInSeconds", 0))
                .put("legs", JSONArray().put(JSONObject().put("points", pts))))).toString().toByteArray()
            x.sendResponseHeaders(200, body.size.toLong())
            x.responseBody.use { it.write(body) }
        }
        server.start()
        try {
            val tomtom = TomTom("test-only", "http://127.0.0.1:${server.address.port}")
            val r = RoutingController(app, CoroutineScope(Dispatchers.Unconfined), Online({ "test-only" }, { "" }, { tomtom }))
            roads { c, w ->
                val rest = plan(c, w).use { it.options.first().points }
                val e = GpsFilter.Estimate(rest[0], rest[1], 0.0, Double.NaN, 5.0, false, 0.0)
                fun now(s: Double) = TrafficResult(s, s, 0.0, rest, IntArray(0), IntArray(0), IntArray(0))
                fun ask(travelS: Double, closed: Boolean = false) = r.fasterWay(e, to, DoubleArray(0), 0, rest, now(travelS), closed, 1000L)
                assertNull("the same way is no other way", ask(5000.0))
                // The app's own copy of the roads learns of a queue.
                val field = OnlineIncident(middle(rest), 6, 1500.0)
                r.goRound(listOf(field))
                val offer = ask(1100.0)
                assertNotNull(offer)
                assertEquals(600.0, offer!!.savesS!!, 1.0)
                assertNull("two minutes is not worth a change", ask(620.0))
                assertTrue("a closed road is, whatever the time", ask(400.0, closed = true)!!.closed)
                otherWayS = 9000
                assertNull(ask(1100.0))
            }
        } finally {
            server.stop(0)
        }
    }

    @Test fun news_replaces_old_news_and_old_news_goes() {
        var clock = 0L
        var answer: List<OnlineIncident>? = listOf(OnlineIncident(doubleArrayOf(53.51, -2.10, 53.511, -2.10), 1, 0.0))
        var asked = 0
        val t = LiveTrouble({ clock }) { asked++; answer }
        // A trip of about 110 miles: several areas.
        val long = DoubleArray(400) { if (it % 2 == 0) 53.51 - (it / 2) * 0.008 else -2.10 }
        assertNotNull(t.refresh(long, whole = true))
        assertTrue("areas asked: $asked", asked in 3..8)
        val all = asked
        t.refresh(long)
        assertEquals("then only the road ahead", all + 1, asked)
        answer = emptyList()
        t.refresh(long)
        assertEquals("the crash is cleared", 0, t.current().count { it.points[0] == 53.51 && it.points[1] == -2.10 })
        answer = listOf(OnlineIncident(doubleArrayOf(53.51, -2.10, 53.511, -2.10), 1, 0.0))
        t.refresh(long)
        answer = null
        assertNull("no signal", t.refresh(long))
        assertEquals("the last news still counts", 1, t.current().size)
        clock += LiveTrouble.OLD_MS
        assertEquals("until it is old", 0, t.current().size)
    }
}
