package com.drivemate.app.whole

import android.app.AlarmManager
import android.app.Notification
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Canvas
import androidx.test.core.app.ApplicationProvider
import com.drivemate.app.DriveNotice
import com.drivemate.app.Notices
import com.drivemate.app.PayLater
import com.drivemate.app.TripAlarm
import com.drivemate.app.data.PlannedDrive
import com.drivemate.app.data.RouteCharge
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.SavedRoute
import com.drivemate.app.data.TripBook
import com.drivemate.app.engine.Navigation
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.whole.RealApp.Companion.notices
import com.drivemate.app.whole.RealApp.Companion.title
import com.drivemate.app.whole.RealApp.Companion.words
import java.time.LocalDateTime
import java.time.ZoneId
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Every notification: what it says, when it comes, what a tap does, and what happens when notifications are off. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class NoticeTest {
    private val c: Context get() = ApplicationProvider.getApplicationContext()
    private val nm get() = c.getSystemService(NotificationManager::class.java)
    private fun allow(on: Boolean) = shadowOf(nm).setNotificationsEnabled(on)
    private fun at(month: Int, day: Int, hour: Int, minute: Int = 0) = LocalDateTime.of(2026, month, day, hour, minute).atZone(ZoneId.systemDefault()).toInstant().toEpochMilli()

    // ---- the drive

    private val step = Navigation.Step(Navigation.Maneuver.Left, 0, "Mill Lane", "", Navigation.RefStyle.None, "", "Turn left onto Mill Lane", emptyList(), emptyList(), -90.0, 1000.0)
    private val state = Navigation.State(active = true, stepIndex = 0, toStepM = 183.0, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 30, remainingM = 7_500.0, remainingS = 600.0, offRoute = false, rerouted = false, arrived = false,
        roadName = "", roadRef = "", roadRefStyle = Navigation.RefStyle.None, say = emptyList(), snappedLat = 53.4, snappedLon = -2.2, alongM = 2_500.0, onRoute = true, laneRangeM = 1000.0)
    private fun words(s: Navigation.State?) = DriveNotice.words(DriveController.Ui(state = s, steps = listOf(step)), "Mum")

    /** Nothing over the turn card while driving, when the driver wants that; and the phone as it was afterwards, whatever happens. */
    @Test fun do_not_disturb_lasts_as_long_as_the_drive() {
        val all = NotificationManager.INTERRUPTION_FILTER_ALL; val some = NotificationManager.INTERRUPTION_FILTER_PRIORITY
        val quiet = com.drivemate.app.QuietDrive(c)
        nm.setInterruptionFilter(all)
        shadowOf(nm).setNotificationPolicyAccessGranted(false)
        quiet.begin(true); assertEquals("not allowed", all, nm.currentInterruptionFilter)
        shadowOf(nm).setNotificationPolicyAccessGranted(true)
        quiet.begin(false); assertEquals("not wanted", all, nm.currentInterruptionFilter)
        quiet.begin(true); assertEquals(some, nm.currentInterruptionFilter)
        com.drivemate.app.QuietDrive(c).end(); assertEquals("the app was stopped in the middle of the drive", all, nm.currentInterruptionFilter)
        nm.setInterruptionFilter(some)
        quiet.begin(true); quiet.end(); assertEquals("on already: the driver's own", some, nm.currentInterruptionFilter)
        nm.setInterruptionFilter(all); quiet.begin(true)
        nm.setInterruptionFilter(NotificationManager.INTERRUPTION_FILTER_NONE); quiet.end()
        assertEquals("changed by hand on the way", NotificationManager.INTERRUPTION_FILTER_NONE, nm.currentInterruptionFilter)
        nm.setInterruptionFilter(all)
    }

    @Test fun the_drive_says_what_is_next() {
        words(state).let { assertEquals("0.1 mi · Turn left onto Mill Lane", it.title); assertEquals("0.1 mi", it.short); assertEquals(25, it.done); assertTrue(it.text, it.text.matches(Regex("Arrive \\d\\d:\\d\\d · Mum"))) }
        assertEquals("100 yds · Turn left onto Mill Lane", words(state.copy(toStepM = 95.0)).title)
        assertEquals("an exit: to where its lane opens", "100 yds · Turn left onto Mill Lane", words(state.copy(toStepM = 295.0, readyBeforeM = 200.0)).title)
        assertEquals("Finding your position", words(null).text)
        assertEquals("Finding a new route", words(state.copy(offRoute = true)).title)
        assertEquals("Turn round where it is safe", words(state.copy(turnRound = true)).title)
        assertEquals("Driving to Mum", words(state.copy(stepIndex = 5)).title)
        words(state.copy(arrived = true)).let { assertEquals("You have arrived", it.title); assertEquals("Mum", it.text); assertEquals(100, it.done) }
    }

    @Test fun it_is_quiet_stays_and_opens_the_app() {
        val n = DriveNotice.build(c, words(state))
        assertTrue(n.flags and Notification.FLAG_ONGOING_EVENT != 0)
        assertTrue("no sound each second", n.flags and Notification.FLAG_ONLY_ALERT_ONCE != 0)
        assertEquals(NotificationManager.IMPORTANCE_LOW, nm.getNotificationChannel(n.channelId).importance)
        assertEquals(Notification.CATEGORY_NAVIGATION, n.category)
        assertEquals("seen on the lock screen", Notification.VISIBILITY_PUBLIC, n.visibility)
        assertTrue("asks for the status bar (Live Updates)", n.extras.getBoolean("android.requestPromotedOngoing"))
        assertEquals("com.drivemate.app.MainActivity", shadowOf(n.contentIntent).savedIntent.component!!.className)
    }

    @Test fun a_drive_that_stopped_by_itself_is_told_loudly_and_goes_when_it_goes_on() {
        DriveNotice.stopped(c, "Mum")
        val n = notices(c).getValue(Notices.STOPPED)
        assertEquals("DriveMate stopped. Tap to carry on", n.title); assertEquals("Your drive to Mum is still here", n.words)
        assertEquals(NotificationManager.IMPORTANCE_HIGH, nm.getNotificationChannel(n.channelId).importance)
        assertEquals("com.drivemate.app.MainActivity", shadowOf(n.contentIntent).savedIntent.component!!.className)
        DriveNotice.going(c)
        assertTrue(notices(c).isEmpty())
    }

    @Test fun no_two_share_a_number_and_all_have_the_plain_picture() {
        val ids = listOf(Notices.DRIVE, Notices.CAR, Notices.STOPPED, Notices.DASHCAM)
        assertEquals(ids.size, ids.toSet().size)
        assertEquals(Notices.ICON, DriveNotice.build(c, words(state)).smallIcon.resId)
        // Android takes only its shape: something, on nothing.
        val b = Bitmap.createBitmap(96, 96, Bitmap.Config.ARGB_8888)
        c.getDrawable(Notices.ICON)!!.apply { setBounds(0, 0, 96, 96) }.draw(Canvas(b))
        val all = IntArray(96 * 96).also { b.getPixels(it, 0, 96, 0, 0, 96, 96) }
        val solid = all.count { it ushr 24 > 200 } / all.size.toDouble()
        assertTrue("a shape, not a square: $solid", solid in 0.10..0.6)
        assertTrue(listOf(0, 95).all { x -> listOf(0, 95).all { y -> b.getPixel(x, y) ushr 24 == 0 } })
    }

    // ---- time to leave

    private fun plan(leave: Long, id: String = "a", arrive: Long? = null) = PlannedDrive(id, SavedRoute("Work", null, emptyList(), SavedPlace("Work", "", 53.4, -2.2)), leave, arrive)
    private val alarms get() = shadowOf(c.getSystemService(AlarmManager::class.java)).scheduledAlarms

    @Test fun time_to_leave_comes_a_quarter_of_an_hour_before_and_once() {
        val book = TripBook(c); val leave = at(12, 31, 17)
        allow(true); book.plan(plan(leave, arrive = at(12, 31, 17, 40)))
        TripAlarm.schedule(c, book, leave - 16 * 60_000L)
        assertTrue(notices(c).isEmpty())
        assertEquals(leave - 15 * 60_000L, alarms.single().triggerAtMs)
        TripAlarm.schedule(c, book, leave - 15 * 60_000L)
        val n = notices(c).getValue("a".hashCode())
        assertEquals("Time to leave for Work", n.title)
        assertEquals("Leave at 17:00 to be there at 17:40, by the usual traffic. Tap to see the way now.", n.words)
        assertEquals("a", shadowOf(n.contentIntent).savedIntent.getStringExtra(TripAlarm.PLAN))
        nm.cancelAll(); TripAlarm.schedule(c, book, leave - 14 * 60_000L)
        assertTrue("once", notices(c).isEmpty())
    }

    @Test fun time_to_leave_is_not_lost_while_notifications_are_off_nor_told_too_late() {
        val book = TripBook(c); val leave = at(12, 31, 17)
        book.plan(plan(leave)); allow(false)
        TripAlarm.schedule(c, book, leave - 10 * 60_000L)
        assertFalse("not marked as told", book.all.value.planned.single().said)
        allow(true); TripAlarm.schedule(c, book, leave - 5 * 60_000L)
        assertEquals(1, notices(c).size)
        nm.cancelAll(); book.plan(plan(leave, "b")); TripAlarm.schedule(c, book, leave + 31 * 60_000L)
        assertTrue("half an hour late is no use", notices(c).isEmpty())
    }

    // ---- remember to pay

    private fun charge(name: String, low: Int = 350, high: Int = 350) = RouteCharge(name, low, high, false, "")
    private val noon = at(12, 28, 12) // a Monday

    /** From the official pages, looked up on 31 December 2026: tools/check/facts.tsv says which. */
    private val days = mapOf("Dartford Crossing" to 1, "Mersey Gateway and Silver Jubilee Bridge" to 1, "Tyne Tunnels" to 1, "Silvertown and Blackwall tunnels" to 3, "London Congestion Charge" to 3,
        "London clean air zone (ULEZ, LEZ)" to 3, "Birmingham Clean Air Zone" to 6, "Bristol Clean Air Zone" to 6, "Bath Clean Air Zone" to 6, "Sheffield Clean Air Zone" to 6, "Newcastle and Gateshead Clean Air Zone" to 6, "Oxford Zero Emission Zone" to 6)

    @Test fun each_has_its_own_last_day() {
        val said = mapOf(1 to "tomorrow, before midnight", 3 to "Thursday 31 December, before midnight", 6 to "Sunday 3 January, before midnight")
        for ((name, n) in days) {
            allow(true); PayLater.forget(c); PayLater.drove(c, charge(name), noon)
            PayLater.due(c, wanted = true, driving = false, nowMs = noon + 60_000)
            val x = notices(c).values.single()
            assertEquals("Remember to pay: $name", x.title)
            assertTrue("$name: ${x.words}", x.words.contains("Pay by ${said.getValue(n)}. Nothing to do if you have an account"))
            assertTrue(x.words, x.words.startsWith("You went through on Monday. About £3.50"))
            assertEquals(listOf("Pay", "Paid"), x.actions.map { it.title.toString() })
            assertTrue(shadowOf(x.contentIntent).savedIntent.dataString!!.startsWith("https://"))
        }
    }

    @Test fun told_after_the_drive_again_on_the_last_day_and_then_no_more() {
        allow(true); PayLater.drove(c, charge("Birmingham Clean Air Zone", 800, 800), noon)
        PayLater.due(c, true, driving = true, nowMs = noon + 1); assertTrue("not on a drive", notices(c).isEmpty())
        PayLater.due(c, false, driving = false, nowMs = noon + 1); assertTrue("not unless wanted", notices(c).isEmpty())
        PayLater.due(c, true, false, noon + 1); assertEquals(1, notices(c).size)
        assertEquals("the next is on the last day, with the evening still to do it", at(12, 31, 16, 30) + 3 * 86_400_000L, alarms.last().triggerAtMs)
        nm.cancelAll()
        PayLater.due(c, true, false, noon + 86_400_000L); assertTrue("not every day", notices(c).isEmpty())
        val last = noon + 6 * 86_400_000L
        PayLater.due(c, true, false, last); assertTrue("not in the morning", notices(c).isEmpty())
        PayLater.due(c, true, false, last + 5 * 3_600_000L); assertTrue(notices(c).values.single().words.contains("Pay by today, before midnight"))
        nm.cancelAll()
        PayLater.due(c, true, false, last + 6 * 3_600_000L); assertTrue(notices(c).isEmpty())
        PayLater.due(c, true, false, last + 86_400_000L); assertEquals("over: forgotten", 0, PayLater.count(c))
    }

    @Test fun a_zone_is_paid_by_the_day_and_a_crossing_each_time() {
        allow(true)
        repeat(2) { PayLater.drove(c, charge("Dartford Crossing"), noon + it * 5 * 3_600_000L); PayLater.drove(c, charge("Birmingham Clean Air Zone"), noon + it * 5 * 3_600_000L) }
        PayLater.drove(c, charge("Dartford Crossing"), noon + 5 * 3_600_000L + 60_000) // a new route on the way through: the same crossing
        PayLater.due(c, true, false, noon + 6 * 3_600_000L)
        val by = notices(c).values.associate { it.title.substringAfter(": ") to it.words }
        assertTrue(by.getValue("Dartford Crossing").startsWith("You went through 2 times on Monday. About £3.50 each time."))
        assertTrue(by.getValue("Birmingham Clean Air Zone").startsWith("You went through on Monday. About £3.50 for the day."))
        PayLater.drove(c, charge("M6 Toll"), noon); assertEquals("paid at the barrier: nothing to remember", 2, PayLater.count(c))
    }

    @Test fun with_notifications_off_it_is_on_the_screen_and_told_once_they_are_on() {
        allow(false); PayLater.drove(c, charge("Dartford Crossing"), noon)
        PayLater.due(c, true, false, noon + 1); assertTrue(notices(c).isEmpty())
        val day = java.time.LocalDate.of(2026, 12, 28)
        assertEquals(listOf("Still to pay from today: Dartford Crossing, by tomorrow, before midnight"), PayLater.untold(c, true, day))
        assertEquals(emptyList<String>(), PayLater.untold(c, false, day))
        allow(true); PayLater.due(c, true, false, noon + 2); assertEquals(1, notices(c).size)
        assertEquals("told: no need for the screen", emptyList<String>(), PayLater.untold(c, true, day))
    }

    @Test fun one_kind_turned_off_counts_as_off() {
        allow(true); assertTrue(PayLater.seen(c))
        nm.getNotificationChannel("remember-to-pay").let { it.importance = NotificationManager.IMPORTANCE_NONE; nm.deleteNotificationChannel(it.id); nm.createNotificationChannel(it) }
        assertFalse(PayLater.seen(c))
    }
}
