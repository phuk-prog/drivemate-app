package com.drivemate.app.routing

import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.online.Online
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.ui.score
import com.drivemate.app.voice.Voice
import java.io.File
import kotlin.random.Random
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Drives (DM_DRIVES of them; 5 if it is not set, 100 in the last round) one after the other in one run of the app, with stops added, signal lost and drives given up half way: no crash, and each is done. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class HundredDrivesTest {
    private val drives = System.getenv("DM_DRIVES")?.toIntOrNull() ?: 5

    @Test fun drives_one_after_the_other() = score("Phone: $drives pretend drives, no crash") {
        val app = RuntimeEnvironment.getApplication()
        val dir = File(app.filesDir, "routing/map-2026-12-14").apply { mkdirs() }
        for (n in listOf("uk.dmcore", "uk.dmcore.ways")) File(javaClass.classLoader!!.getResource("update/old/$n")!!.path).copyTo(File(dir, n), overwrite = true)
        File(dir, CoreDownloader.MARKER).writeText("x")
        File(app.filesDir, "routing/current.txt").writeText("map-2026-12-14")
        val r = RoutingController(app, CoroutineScope(Dispatchers.Unconfined), Online({ "" }, { "" }))
        val rng = Random(9001)
        var arrived = 0
        var given = 0
        var stops = 0
        var tried = 0
        val voice = Voice(app)
        var t = 100.0
        while (arrived + given < drives && tried++ < drives * 4) {
            fun lat() = rng.nextDouble(53.512, 53.527)
            fun lon() = rng.nextDouble(-2.107, -2.088)
            r.showPreview(SavedPlace("Drive $tried", "", lat(), lon()), lat(), lon(), null, 0)
            val until = System.currentTimeMillis() + 10_000
            while (r.preview.value?.planning != false && System.currentTimeMillis() < until) Thread.sleep(2)
            val p = r.preview.value?.plan ?: continue
            if (p.options.first().metres < 300) continue
            r.select(tried % p.options.size)
            if (r.startDrive(voice, 0) { _, _, _ -> } != null) continue
            val d = r.drive.value!!
            val giveUp = tried % 10 == 0
            if (giveUp) ++given
            val gps = GpsFilter()
            var pts = d.routePoints()
            var i = 1
            var done = false
            var added = false
            while (i < pts.size / 2 && !done) {
                val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_195.0
                val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_195.0 * Math.cos(Math.toRadians(pts[2 * i]))
                val len = Math.hypot(dx, dy)
                var at = 0.0
                while (at < len) {
                    val f = at / len
                    t += 1
                    val lost = tried % 5 == 0 && t.toInt() % 40 in 0..9
                    val e = if (lost && d.ui.value.state != null) gps.predict(t) else gps.update(t, pts[2 * i - 2] + (pts[2 * i] - pts[2 * i - 2]) * f, pts[2 * i - 1] + (pts[2 * i + 1] - pts[2 * i - 1]) * f, 5.0, 8.0,
                        (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360)
                    d.onEstimate(e, System.currentTimeMillis())
                    at += 8.0
                }
                if (tried % 7 == 0 && !added && i == pts.size / 6 && d.addStop(com.drivemate.app.data.SavedPlace("Stop", "", lat(), lon())) == null) { added = true; ++stops; pts = d.routePoints(); i = 0 }
                if (giveUp && i > pts.size / 4) done = true
                ++i
            }
            if (!done) {
                repeat(15) { t += 1; d.onEstimate(gps.update(t, pts[pts.size - 2], pts[pts.size - 1], 5.0, 0.0, Double.NaN), System.currentTimeMillis()) }
                if (d.ui.value.state?.arrived == true) ++arrived else println("DRIVE $tried did not arrive: ${d.ui.value.state?.remainingM} m left, ${d.ui.value.state?.offRoute}")
            }
            gps.close()
            r.endDrive()
            t += 100
        }
        r.close()
        println("DRIVES\t$arrived arrived, $given given up half way, $stops with a stop added, $tried tried")
        assertEquals("drives", drives, arrived + given)
        assertTrue("arrived: $arrived of ${drives - given}", arrived + given >= drives - drives / 100)
    }
}
