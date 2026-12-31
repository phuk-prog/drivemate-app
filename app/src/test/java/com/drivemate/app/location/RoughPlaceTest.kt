package com.drivemate.app.location

import android.Manifest
import android.app.Application
import android.location.Location
import android.location.LocationManager
import android.os.SystemClock
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.roughWords
import com.drivemate.app.ui.ScreenTestApp
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import org.robolectric.shadows.ShadowLooper

/** Indoors: no satellites, but a place to plan from all the same. And the satellites win as soon as they are there. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34])
class RoughPlaceTest {
    private val context = ApplicationProvider.getApplicationContext<Application>()
    private val lm = context.getSystemService(LocationManager::class.java)
    private lateinit var gps: GpsSource

    private fun at(provider: String, lat: Double, lon: Double, acc: Float, agoS: Long = 0) = Location(provider).apply {
        latitude = lat; longitude = lon; accuracy = acc; time = System.currentTimeMillis() - agoS * 1000
        elapsedRealtimeNanos = SystemClock.elapsedRealtimeNanos() - agoS * 1_000_000_000L
    }
    private fun send(l: Location) { shadowOf(lm).simulateLocation(l); ShadowLooper.idleMainLooper() }

    @Before fun ready() {
        shadowOf(context).grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)
        context.getSharedPreferences("place", 0).edit().clear().commit()
        SystemClock.setCurrentTimeMillis(100_000_000)
        for (p in listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)) shadowOf(lm).setProviderEnabled(p, true)
        gps = GpsSource(context)
    }
    @After fun done() = gps.stop()

    @Test fun wifi_until_the_satellites() {
        gps.start()
        assertNull(gps.state.value.here)
        send(at(LocationManager.NETWORK_PROVIDER, 53.48, -2.24, 35f))
        val s = gps.state.value
        assertNull("guidance never uses it", s.estimate)
        assertEquals(53.48, s.here!!.lat, 1e-6)
        assertEquals("From about where you are. Finding GPS…", roughWords(s))
        send(at(LocationManager.GPS_PROVIDER, 53.481, -2.241, 6f))
        assertEquals(53.481, gps.state.value.here!!.lat, 1e-4)
        assertEquals("", roughWords(gps.state.value))
        ShadowLooper.idleMainLooper(6, java.util.concurrent.TimeUnit.SECONDS)
        send(at(LocationManager.NETWORK_PROVIDER, 53.40, -2.20, 30f))
        assertEquals("Wi-Fi no longer matters", 53.481, gps.state.value.here!!.lat, 1e-3)
    }

    @Test fun nothing_now_so_where_it_last_was() {
        gps.start()
        send(at(LocationManager.GPS_PROVIDER, 51.209, -2.647, 6f))
        gps.stop()
        SystemClock.setCurrentTimeMillis(SystemClock.uptimeMillis() + 20 * 60_000) // twenty minutes later
        gps = GpsSource(context).also { it.start() }
        val s = gps.state.value
        assertNull(s.estimate)
        assertEquals(51.209, s.here!!.lat, 1e-4)
        assertTrue(s.rough!!.old)
        assertEquals("From where you last were. Finding GPS…", roughWords(s))
        send(at(LocationManager.NETWORK_PROVIDER, 51.5, -2.6, 400f))
        assertFalse("where it is beats where it was", gps.state.value.rough!!.old)
        assertEquals(51.5, gps.state.value.here!!.lat, 1e-6)
    }

    @Test fun too_vague_to_start_from() {
        gps.start()
        send(at(LocationManager.NETWORK_PROVIDER, 53.0, -2.0, 5_000f))
        assertNull(gps.state.value.here)
    }
}
