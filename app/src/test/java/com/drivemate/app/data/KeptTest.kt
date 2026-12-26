package com.drivemate.app.data

import android.content.Context
import com.drivemate.app.online.Online
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.online.TomTom
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.ui.score
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** What the driver set stays set, what is private stays on the phone. */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class KeptTest {
    private val app = RuntimeEnvironment.getApplication()
    private val place = SavedPlace("1 High Street", "Wells", 51.2, -2.6)

    @Test fun after_a_restart() = score("Settings: every one kept after a restart") {
        val all = Settings.Values(ThemeChoice.Night, voice = false, recordDrives = true, setupDone = true, addresses = listOf(place), sectionFrom = place, sectionTo = place,
            avoidMotorways = true, avoidTolls = true, avoidFerries = true, home = place, work = place.copy(name = "Work"), recents = listOf(place, place.copy(name = "B", lat = 51.3)), driveRatios = listOf(1.1, 0.9))
        Settings(app).update { all }
        assertEquals(all, Settings(app).values.value)
    }

    @Test fun from_an_older_app() = score("Settings: an older app's settings are read, damaged ones are left out") {
        app.getSharedPreferences("settings", Context.MODE_PRIVATE).edit().clear().putString("theme", "Purple").putBoolean("voice", false)
            .putString("home", place.toJson().toString()).putString("work", "{broken").putString("recents", "[{]").commit()
        val v = Settings(app).values.value
        assertEquals(Settings.Values(voice = false, setupDone = true, home = place), v)
    }

    // Robolectric has no Android Keystore, which is just what a phone with a broken one looks like.
    @Test fun a_phone_whose_key_store_fails() = score("Settings: a phone whose key store fails does not crash") {
        val s = Settings(app)
        s.update { it.copy(tomtomKey = "test-only-1234") }
        s.update { it.copy(home = place) }
        assertEquals("the key works until the app closes", "test-only-1234", s.values.value.tomtomKey)
        assertFalse("never kept in the clear", app.getSharedPreferences("settings", Context.MODE_PRIVATE).all.values.any { "1234" in it.toString() })
        assertEquals("the rest is kept", place, Settings(app).values.value.home)
    }

    @Test fun without_a_key_nobody_is_asked() = score("Privacy: with no key nothing is asked online") {
        var made = 0
        val o = Online({ " " }, { "" }, { made++; TomTom(it, "http://127.0.0.1:1") })
        assertFalse(o.canSearch || o.canTraffic)
        assertTrue(o.search("tesco", 53.4, -2.2).isEmpty() && o.nearby(NearbyKind.Fuel, 53.4, -2.2).isEmpty())
        assertEquals(null, o.traffic(doubleArrayOf(53.4, -2.2, 53.5, -2.2)))
        assertEquals(null, o.incidents(53.0, -2.2, 53.1, -2.1))
        assertEquals(null, o.roadFacts(doubleArrayOf(53.4, -2.2, 53.5, -2.2)))
        assertEquals(0, made)
    }

    /** Every address in the app's code, so a new one is noticed. */
    @Test fun only_these_places_are_talked_to() = score("Privacy: the app's code names no other online service") {
        val src = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, "app/src/main/java") }.first { it.exists() }
        val hosts = src.walkTopDown().filter { it.extension == "kt" }.flatMap { Regex("https?://([a-z0-9.-]+)").findAll(it.readText()).map { m -> m.groupValues[1] } }.toSortedSet()
        println("HOSTS\t$hosts")
        val fine = setOf("api.tomtom.com", "github.com", "discover.search.hereapi.com", "browse.search.hereapi.com", "autosuggest.search.hereapi.com", "www.openstreetmap.org",
            "api.tfl.gov.uk", // London's news: only when the driver turns it on
            "api.data.nationalhighways.co.uk", // only with the driver's own key
            "www.topografix.com", // the name of the GPX format, in the file itself: nothing is asked of it
            "api.open-meteo.com") // the weather on the way: only when the driver turns it on
        assertFalse("off until then", Settings.Values().weather)
        assertTrue("${hosts - fine}", (hosts - fine).isEmpty())
    }

    @Test fun backups() = score("Privacy: places and keys do not go into phone backups") {
        assertEquals(0, app.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_ALLOW_BACKUP)
    }
}
