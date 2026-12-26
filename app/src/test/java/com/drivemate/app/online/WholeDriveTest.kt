package com.drivemate.app.online

import android.os.SystemClock
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.routing.DriveController
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.voice.Voice
import com.sun.net.httpserver.HttpServer
import java.io.File
import java.net.InetSocketAddress
import java.time.Duration
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import org.robolectric.shadows.ShadowSystemClock

/**
 * The app's own way from the route preview to arrival, on real Oldham roads: GPS drops out on the way, and the
 * stand-in for TomTom stops answering. The last live delay is kept for a while, then the usual delay counts again.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class WholeDriveTest {
    private var asked = 0
    private var up = true

    @Test fun from_preview_to_arrival_with_gps_and_traffic_failing_on_the_way() {
        val app = RuntimeEnvironment.getApplication()
        val dir = File(app.filesDir, "routing/map-2026-12-14").apply { mkdirs() }
        for (n in listOf("uk.dmcore", "uk.dmcore.ways"))
            File(javaClass.classLoader!!.getResource("update/old/$n")!!.path).copyTo(File(dir, n), overwrite = true)
        File(dir, CoreDownloader.MARKER).writeText("x")
        File(app.filesDir, "routing/current.txt").writeText("map-2026-12-14")
        val server = HttpServer.create(InetSocketAddress("127.0.0.1", 0), 0)
        server.createContext("/") { x ->
            asked++
            val sent = String(x.requestBody.readBytes())
            val body = if (sent.isEmpty()) """{"incidents":[]}""" else {
                val pts = JSONObject(sent).getJSONArray("supportingPoints")
                JSONObject().put("routes", JSONArray().put(JSONObject()
                    .put("summary", JSONObject("""{"travelTimeInSeconds":420,"trafficDelayInSeconds":180,"noTrafficTravelTimeInSeconds":240}"""))
                    .put("sections", JSONArray().put(JSONObject("""{"sectionType":"TRAFFIC","startPointIndex":0,"endPointIndex":1,"delayInSeconds":120,"magnitudeOfDelay":2}""")))
                    .put("legs", JSONArray().put(JSONObject().put("points", pts))))).toString()
            }
            x.sendResponseHeaders(if (up) 200 else 503, body.length.toLong())
            x.responseBody.use { it.write(body.toByteArray()) }
        }
        server.start()
        val r = RoutingController(app, CoroutineScope(Dispatchers.Unconfined),
            Online({ "test-only" }, { "" }, { TomTom("test-only", "http://127.0.0.1:${server.address.port}") }))
        try {
            r.showPreview(SavedPlace("Work", "", 53.512, -2.100), 53.517, -2.105, null, 0)
            val end = System.currentTimeMillis() + 20_000
            while (System.currentTimeMillis() < end && r.preview.value.let { it?.plan == null || it.traffic.size < it.plan.options.size }) Thread.sleep(20)
            val p = r.preview.value!!
            assertEquals("traffic on every route offered", p.plan!!.options.size, p.traffic.size)
            assertNull(r.startDrive(Voice(app), 0) { _, _, _ -> })
            val d: DriveController = r.drive.value!!

            val pts = d.routePoints()
            val n = pts.size / 2
            var t = 100.0
            GpsFilter().use { gps ->
                var tried = false
                for (i in 1 until n) {
                    val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_195.0
                    val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_195.0 * Math.cos(Math.toRadians(pts[2 * i]))
                    val len = Math.hypot(dx, dy)
                    var at = 0.0
                    while (at < len) {
                        val f = at / len
                        // No GPS for the third quarter-minute.
                        val e = if (t in 130.0..145.0) gps.predict(t) else gps.update(t, pts[2 * i - 2] + (pts[2 * i] - pts[2 * i - 2]) * f,
                            pts[2 * i - 1] + (pts[2 * i + 1] - pts[2 * i - 1]) * f, 5.0, 8.0, (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360)
                        d.onEstimate(e, System.currentTimeMillis())
                        val ui = d.ui.value
                        if (t == 110.0) assertTrue("the preview's delay is on the screen: ${ui.trafficDelayS}", ui.trafficDelayS!! > 60)
                        if (t > 150 && !tried) {
                            tried = true
                            up = false
                            val now = SystemClock.elapsedRealtime()
                            val before = asked
                            assertNull(r.let { onlineOf(it).traffic(pts) })
                            assertNull("not asked again at once", onlineOf(r).traffic(pts))
                            assertEquals(before + 1, asked)
                            d.setTraffic(pts, null, d.alongM(), now)
                            assertTrue("the last news still counts", d.hasTraffic)
                            ShadowSystemClock.advanceBy(Duration.ofMinutes(11))
                            d.setTraffic(pts, null, d.alongM(), SystemClock.elapsedRealtime())
                            assertTrue("until it is old", !d.hasTraffic)
                        }
                        if (tried && !ui.state!!.arrived && t > 152) assertNull(ui.trafficDelayS)
                        t += 1
                        at += 8.0
                    }
                }
                repeat(12) {
                    d.onEstimate(gps.update(t, pts[2 * n - 2], pts[2 * n - 1], 5.0, 0.0, Double.NaN), System.currentTimeMillis())
                    t += 1
                }
            }
            val ui = d.ui.value
            assertTrue("arrived", ui.state!!.arrived)
            assertTrue("on the route it was given", !ui.routeChanged)
            assertNotNull(ui.actualS)
        } finally {
            r.close()
            server.stop(0)
            TrafficLayer.clearLive()
        }
    }

    private fun onlineOf(r: RoutingController) = RoutingController::class.java.getDeclaredField("online").apply { isAccessible = true }.get(r) as Online
}
