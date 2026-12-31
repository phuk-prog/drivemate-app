package com.drivemate.app.whole

import android.Manifest
import android.app.Application
import android.app.Notification
import android.app.NotificationManager
import android.content.Context
import android.location.Location
import android.location.LocationManager
import android.os.Looper
import android.os.SystemClock
import android.speech.tts.TextToSpeech
import com.drivemate.app.DriveMateApp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.routing.DriveController
import java.io.File
import java.time.Duration
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.ShadowTextToSpeech

/**
 * The app itself, not a stand-in: its own start, GPS, voice, drive, notifications. Only the map's pictures are missing, as they need a
 * graphics chip: tests that use it have `application = DriveMateApp::class`, and the roads are a few streets of Oldham.
 */
internal class RealApp {
    val app = RuntimeEnvironment.getApplication() as DriveMateApp
    private val gps = shadowOf(app.getSystemService(LocationManager::class.java))

    init {
        val dir = app.routing.core.folder.apply { mkdirs() }
        for (n in listOf("uk.dmcore", "uk.dmcore.ways")) File(javaClass.classLoader!!.getResource("update/old/$n")!!.path).copyTo(File(dir, n), overwrite = true)
        File(dir, CoreDownloader.MARKER).writeText(CoreDownloader.MANIFEST_SHA256)
        app.routing.reopen()
        shadowOf(app as Application).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.POST_NOTIFICATIONS)
        gps.setProviderEnabled(LocationManager.GPS_PROVIDER, true)
        app.settings.update { it.copy(offlineOnly = true) }
        app.startGpsIfAllowed()
        shadowOf(ShadowTextToSpeech.getLastTextToSpeechInstance()).onInitListener.onInit(TextToSpeech.SUCCESS)
        pass(500)
    }

    private val main get() = shadowOf(Looper.getMainLooper())

    /** Lets the app's own clock run on, no more than a second at a time: the drive is worked out on another thread, which has to keep up as it does on a phone. */
    fun pass(ms: Long) {
        var left = ms
        while (left > 0) {
            val step = minOf(left, 1_000L)
            main.idleFor(Duration.ofMillis(step))
            left -= step
            val d = app.routing.drive.value ?: continue
            val end = System.currentTimeMillis() + 3_000
            while (app.routing.drive.value === d && app.gps.state.value.estimate.let { it != null && d.place?.tSeconds != it.tSeconds } && System.currentTimeMillis() < end) { Thread.sleep(1); main.idle() }
            main.idle()
        }
        // One that nobody sees: the app writes it down, and here it is a fault.
        val crash = com.drivemate.app.data.CrashLog.file(app)
        check(!crash.exists()) { "The app crashed: " + crash.readText().take(1_500) }
    }

    /** Lets other threads work (a route, a search) for so long of a real clock, and the app take in what they have found. Its own clock stands still. */
    fun others(ms: Long) { val end = System.currentTimeMillis() + ms; do { main.idle(); Thread.sleep(10) } while (System.currentTimeMillis() < end); main.idle() }

    /** Runs the app until it is so; false: it never was. */
    fun until(seconds: Int = 20, what: () -> Boolean): Boolean {
        val end = System.currentTimeMillis() + seconds * 1000
        while (!what()) {
            if (System.currentTimeMillis() > end) return false
            Thread.sleep(5)
            pass(50)
        }
        return true
    }

    fun fix(lat: Double, lon: Double, mps: Double, bearing: Double) {
        gps.simulateLocation(Location(LocationManager.GPS_PROVIDER).apply {
            latitude = lat; longitude = lon; accuracy = 5f; speed = mps.toFloat()
            if (mps > 0.5) this.bearing = bearing.toFloat()
            time = System.currentTimeMillis(); elapsedRealtimeNanos = SystemClock.elapsedRealtimeNanos()
        })
        pass(1_000)
    }

    /** Stands at a place until the GPS has it. */
    fun at(lat: Double, lon: Double) { repeat(3) { fix(lat, lon, 0.0, 0.0) }; check(until { app.gps.state.value.estimate != null }) { "no position" } }

    fun drive(to: SavedPlace = SavedPlace("Work", "", 53.517, -2.105), lat: Double = 53.512, lon: Double = -2.100): DriveController {
        at(lat, lon)
        app.routing.showPreview(to, lat, lon, null, 0)
        check(until { app.routing.preview.value?.plan != null }) { "no route: ${app.routing.preview.value}" }
        check(app.routing.startDrive(app.voice, 0) { _, _, _ -> } == null) { "did not start" }
        pass(100)
        return app.routing.drive.value!!
    }

    /** Along the route from where the car is, at [mps], a place a second. [each] is asked after every one: false ends it there. */
    fun along(d: DriveController, mps: Double = 9.0, each: (Int) -> Boolean = { true }) {
        val pts = d.routePoints()
        val start = d.alongM()
        var before = 0.0
        var at = start
        var s = 0
        for (i in 1 until pts.size / 2) {
            val dy = (pts[2 * i] - pts[2 * i - 2]) * 111_195.0
            val dx = (pts[2 * i + 1] - pts[2 * i - 1]) * 111_195.0 * Math.cos(Math.toRadians(pts[2 * i]))
            val len = Math.hypot(dx, dy)
            while (len > 0 && at < before + len) {
                val f = (at - before) / len
                fix(pts[2 * i - 2] + (pts[2 * i] - pts[2 * i - 2]) * f, pts[2 * i - 1] + (pts[2 * i + 1] - pts[2 * i - 1]) * f, mps, (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360)
                if (!each(s++)) return
                at += mps
            }
            before += len
        }
        repeat(15) { fix(pts[pts.size - 2], pts[pts.size - 1], 0.0, 0.0); if (!each(s++)) return }
    }

    /** All that came out of the speaker so far, sounds as "[Turn]". */
    val heard get() = com.drivemate.app.voice.HeardTts.heard.toList()

    fun location(on: Boolean) = gps.setProviderEnabled(LocationManager.GPS_PROVIDER, on)

    fun notices(): Map<Int, Notification> = notices(app)

    companion object {
        fun notices(c: Context): Map<Int, Notification> = c.getSystemService(NotificationManager::class.java).activeNotifications.associate { it.id to it.notification }
        val Notification.title get() = extras.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
        val Notification.words get() = (extras.getCharSequence(Notification.EXTRA_BIG_TEXT) ?: extras.getCharSequence(Notification.EXTRA_TEXT))?.toString().orEmpty()
    }
}
