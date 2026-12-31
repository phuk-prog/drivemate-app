package com.drivemate.app.whole

import android.content.Intent
import com.drivemate.app.DriveMateApp
import com.drivemate.app.NavigationService
import com.drivemate.app.Notices
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Navigation
import com.drivemate.app.routing.TripKeeper
import com.drivemate.app.voice.HeardTts
import com.drivemate.app.whole.RealApp.Companion.title
import com.drivemate.app.whole.RealApp.Companion.words
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.Robolectric
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** Drives through the whole app, from the GPS chip to the speaker and the notification, and what can go wrong on the way. */
@RunWith(RobolectricTestRunner::class)
@Config(application = DriveMateApp::class, sdk = [34])
class RealAppTest {
    private val r = RealApp()
    private val app get() = r.app

    @Test fun a_drive_from_the_gps_to_the_speaker_and_the_notification() {
        val d = r.drive()
        val titles = linkedSetOf<String>()
        r.along(d) { r.notices()[Notices.DRIVE]?.let { n -> titles += n.title }; true }
        assertTrue(d.ui.value.state!!.arrived)
        assertEquals("You have arrived", titles.last())
        val turns = d.ui.value.steps.filter { it.type !in listOf(Navigation.Maneuver.Depart, Navigation.Maneuver.Continue, Navigation.Maneuver.Arrive) }
        for (t in turns) {
            assertTrue("shown: ${t.text}", titles.any { it.endsWith("yds · ${t.text}") })
            val said = r.heard.indexOfFirst { it.contains(t.text, ignoreCase = true) || it.startsWith("Take the next ${t.type.name.lowercase()}") }
            assertTrue("said: ${t.text}", said > 0)
        }
        // Two soft notes right before the last full call of each turn, and nowhere else.
        val after = r.heard.zipWithNext().filter { it.first == "[Turn]" }.map { it.second }
        assertEquals(r.heard.toString(), turns.size, after.size)
        assertTrue(after.toString(), after.none { it.startsWith("In ") })
        assertEquals("You have arrived", r.heard.last { !it.startsWith("[") })
        assertFalse("nothing cut off", "(cut off)" in r.heard)
        r.app.endDrive(); r.pass(1_000)
        assertNull(app.routing.drive.value)
        assertNull("nothing to carry on with", TripKeeper(app).left())
    }

    @Test fun too_fast_is_one_note_each_time_and_not_when_it_is_off() {
        val d = r.drive()
        r.along(d) { it < 3 }; app.correctLimit(30)
        r.along(d, mps = 19.0) { it < 12 } // 42 mph in a 30
        assertTrue(d.ui.value.overLimit)
        assertEquals(1, r.heard.count { it == "[Fast]" })
        // About the limit, under and over again: that is no new warning. Half a minute later it is.
        r.along(d, mps = 12.0) { it < 3 }; r.along(d, mps = 16.0) { it < 4 }
        assertEquals(1, r.heard.count { it == "[Fast]" })
        r.along(d, mps = 11.0) { it < 20 }; r.along(d, mps = 17.0) { it < 5 }
        assertEquals(2, r.heard.count { it == "[Fast]" })
        app.settings.update { it.copy(speedWarning = com.drivemate.app.data.SpeedWarning.Off) }; r.pass(100)
        app.endDrive(); HeardTts.heard.clear()
        r.drive().let { x -> r.along(x) { it < 3 }; app.correctLimit(30); r.along(x, mps = 19.0) { it < 12 } }
        assertEquals(0, r.heard.count { it == "[Fast]" })
    }

    @Test fun a_wrong_turn_brings_a_new_way_without_a_word_and_it_still_gets_there() {
        val d = r.drive()
        val first = d.routePoints()
        r.along(d) { it < 20 }
        // On along the first road where the route turned off: away from it to the south.
        val e = app.gps.state.value.estimate!!
        HeardTts.heard.clear()
        val other = SavedPlace("", "", 53.5205, -2.0975)
        repeat(40) { i -> if (d.routePoints().contentEquals(first)) r.fix(e.lat + (other.lat - e.lat) * i / 40, e.lon + (other.lon - e.lon) * i / 40, 9.0, 40.0) }
        assertFalse("a new way", d.routePoints().contentEquals(first))
        assertTrue("nobody is told off: ${r.heard}", r.heard.none { it.contains("route", ignoreCase = true) || it.contains("wrong", ignoreCase = true) })
        r.along(d)
        assertTrue(d.ui.value.state!!.arrived)
    }

    @Test fun with_no_signal_it_goes_on_by_itself_says_so_on_the_screen_and_comes_back() {
        val d = r.drive()
        val pts = d.routePoints()
        r.along(d) { it < 15 }
        val was = d.alongM()
        r.pass(12_000)
        assertTrue("it knows that it is guessing", d.ui.value.gpsLost)
        assertTrue("and goes on: ${d.alongM() - was} m", d.alongM() - was in 60.0..160.0)
        assertTrue("on the same way", d.routePoints().contentEquals(pts))
        r.along(d)
        assertFalse(d.ui.value.gpsLost)
        assertTrue(d.ui.value.state!!.arrived)
    }

    @Test fun location_turned_off_is_said_once() {
        val d = r.drive()
        r.along(d) { it < 8 }
        r.location(false); r.pass(15_000)
        assertEquals(1, r.heard.count { it == "Location is off. Turn it on to keep your place." })
        assertTrue(d.ui.value.gpsOff)
        r.location(true); r.along(d) { it < 4 }
        assertFalse(d.ui.value.gpsOff)
    }

    @Test fun a_drive_cut_off_goes_on_when_the_app_is_opened() {
        val now = System.currentTimeMillis()
        TripKeeper(app).save(TripKeeper.Trip(SavedPlace("Work", "", 53.517, -2.105), emptyList(), 0, now - 60_000, now - 20_000, 53.512, -2.100))
        // Android has only started the service again: the driver is told, and nothing drives by itself.
        Robolectric.buildService(NavigationService::class.java).create().get().onStartCommand(null, 0, 1)
        assertTrue(r.until { Notices.STOPPED in r.notices() })
        assertEquals("Your drive to Work is still here", r.notices().getValue(Notices.STOPPED).words)
        assertNull(app.routing.drive.value)
        r.at(53.512, -2.100)
        app.resumeTrip()
        assertTrue(r.until { app.routing.drive.value != null })
        r.pass(500)
        assertEquals("Work", app.routing.drive.value!!.destinationName)
        assertFalse("told no more", Notices.STOPPED in r.notices())
        r.along(app.routing.drive.value!!)
        assertTrue(app.routing.drive.value!!.ui.value.state!!.arrived)
    }

    @Test fun before_the_drive_a_flat_phone_and_what_is_still_to_pay() {
        r.at(53.512, -2.100)
        app.routing.showPreview(SavedPlace("Work", "", 53.517, -2.105), 53.512, -2.100, null, 0)
        assertTrue(r.until { app.routing.preview.value?.plan != null })
        val o = app.routing.preview.value!!.plan!!.options.first()
        fun says(pct: Int, plugged: Boolean, owed: List<String> = emptyList(), hours: Double = 1.0) = com.drivemate.app.data.Ready.items(o, hours * 3600, java.time.LocalDate.of(2026, 12, 31), "2026-12-29", pct, plugged, owed = owed).map { it.text }
        assertEquals(listOf("The phone is at 14%. Plug it in for this drive"), says(14, false))
        assertEquals(emptyList<String>(), says(14, true)); assertEquals(emptyList<String>(), says(80, false))
        assertEquals(listOf("Still to pay from Monday: Dartford Crossing, by today, before midnight"), says(80, false, listOf("Still to pay from Monday: Dartford Crossing, by today, before midnight")))
        assertEquals(listOf("Over two hours of driving: plan a stop on the way"), says(90, false, hours = 2.4))
    }

    @Test fun a_drive_is_kept_every_ten_seconds() {
        r.along(r.drive()) { it < 14 }
        assertTrue(r.until { TripKeeper(app).left() != null })
        TripKeeper(app).left()!!.let { assertEquals("Work", it.to.name); assertTrue(it.lat in 53.5..53.53) }
    }

    @Test fun after_two_hours_a_break_is_said_once() {
        r.at(53.512, -2.100)
        app.startFreeDrive()
        assertTrue(r.until { app.free.value != null })
        // Up and down a street, for two hours and a bit.
        for (i in 0 until 750) { r.fix(53.512 + (i % 2) * 0.0002, -2.100, 9.0, if (i % 2 == 0) 0.0 else 180.0); r.pass(9_000) }
        val said = r.heard.filter { it.startsWith("You have driven") }
        assertEquals(listOf("You have driven for 2 hours. Stop for 15 minutes when you can."), said)
    }

    @Test fun driving_with_no_destination_has_a_notification_and_ends() {
        r.at(53.512, -2.100)
        app.startFreeDrive()
        assertTrue(r.until { app.free.value != null })
        val s = Robolectric.buildService(NavigationService::class.java, Intent()).create().startCommand(0, 1)
        assertTrue(r.until { Notices.DRIVE in r.notices() || org.robolectric.Shadows.shadowOf(s.get()).lastForegroundNotification != null })
        assertEquals("Driving with no destination", org.robolectric.Shadows.shadowOf(s.get()).lastForegroundNotification.title)
        app.stopFreeDrive(); r.pass(500)
        assertNull(app.free.value)
    }
}
