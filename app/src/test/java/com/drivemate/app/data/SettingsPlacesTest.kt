package com.drivemate.app.data

import android.content.Context
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.ui.ScreenTestApp
import org.json.JSONArray
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Home, Work and recent places: kept over a restart, never listed twice, and safe when a saved value is damaged. */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class SettingsPlacesTest {
    private val context: Context get() = ApplicationProvider.getApplicationContext()
    private val prefs get() = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
    private val home = SavedPlace("12 South Milton Street", "Plymouth", 50.3712, -4.1201)
    private val work = SavedPlace("Derriford Hospital", "Plymouth", 50.4168, -4.1137)
    private val shop = SavedPlace("Drake Circus", "Plymouth", 50.3725, -4.1386)

    @Before fun fresh() { prefs.edit().clear().commit() }

    /** A new Settings reads what the last one wrote, as the app does when it starts. */
    private fun restart() = Settings(context).values.value

    @Test fun home_work_and_recents_are_there_after_a_restart() {
        val s = Settings(context)
        s.update { it.copy(home = home, work = work) }
        s.addRecent(shop)
        s.addRecent(work)
        val v = restart()
        assertEquals(home, v.home)
        assertEquals(work, v.work)
        assertEquals(listOf(work, shop), v.recents)
    }

    @Test fun changed_removed_and_cleared_places_stay_that_way() {
        val s = Settings(context)
        s.update { it.copy(home = home, work = work) }
        s.addRecent(shop)
        s.update { it.copy(home = shop, work = null, recents = emptyList()) }
        val v = restart()
        assertEquals(shop, v.home)
        assertNull(v.work)
        assertEquals(emptyList<SavedPlace>(), v.recents)
    }

    @Test fun a_place_gone_to_again_moves_to_the_top_and_is_not_repeated() {
        val s = Settings(context)
        s.addRecent(shop)
        s.addRecent(work)
        s.addRecent(shop)
        assertEquals(listOf(shop, work), s.values.value.recents)
    }

    @Test fun the_same_place_with_its_town_filled_in_later_is_not_repeated() {
        val s = Settings(context)
        s.addRecent(SavedPlace("PL4 0AA", "Plymouth", 50.37, -4.12))
        s.addRecent(SavedPlace("PL4 0AA", "", 50.37, -4.12))
        assertEquals(1, s.values.value.recents.size)
        s.addRecent(shop)
        s.addRecent(SavedPlace("DRAKE CIRCUS", "Plymouth City Centre", shop.lat + 0.0003, shop.lon))
        assertEquals(2, s.values.value.recents.size)
    }

    @Test fun two_places_with_one_name_in_different_towns_are_both_kept() {
        val s = Settings(context)
        s.addRecent(SavedPlace("High Street", "Plympton", 50.386, -4.05))
        s.addRecent(SavedPlace("High Street", "Totnes", 50.431, -3.69))
        assertEquals(2, s.values.value.recents.size)
    }

    @Test fun at_most_twelve_recents() {
        val s = Settings(context)
        repeat(20) { s.addRecent(SavedPlace("Place $it", "", 50.0 + it, -4.0)) }
        assertEquals((19 downTo 8).map { "Place $it" }, s.values.value.recents.map { it.name })
    }

    @Test fun repeats_saved_before_are_tidied_at_the_start() {
        prefs.edit().putString("recents", JSONArray(listOf(shop, work, shop).map { it.toJson() }).toString()).commit()
        assertEquals(listOf(shop, work), restart().recents)
    }

    @Test fun one_damaged_recent_does_not_lose_the_others() {
        for (key in listOf("recents", "addresses")) {
            val saved = JSONArray(listOf(shop.toJson(), "rubbish", org.json.JSONObject().put("name", "No spot"), work.toJson()))
            prefs.edit().putString(key, saved.toString()).commit()
            val v = restart()
            assertEquals(key, listOf(shop, work), if (key == "recents") v.recents else v.addresses)
        }
    }

    @Test fun damaged_values_do_not_stop_the_app_starting() {
        // "NaN" reads as a number but cannot be saved again, and the app saves its settings as it starts.
        val bad = listOf("", "{", "null", "[]", "{\"name\":\"X\"}", "{\"name\":\"X\",\"lat\":\"NaN\",\"lon\":\"NaN\"}", "{\"name\":\"X\",\"lat\":999,\"lon\":0}")
        for (b in bad) {
            prefs.edit().putString("home", b).putString("work", b).putString("recents", b).putString("addresses", b)
                .putString("sectionFrom", b).putString("theme", b).putString("driveRatios", b).commit()
            val v = restart()
            assertNull(b, v.home)
            assertNull(b, v.work)
            assertEquals(b, emptyList<SavedPlace>(), v.recents)
            prefs.edit().putString("recents", "[$b]").putString("addresses", "[$b]").commit()
            assertEquals(b, emptyList<SavedPlace>(), restart().recents)
        }
    }
}
