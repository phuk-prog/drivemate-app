package com.drivemate.app.diagnostics

import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Navigation
import com.drivemate.app.map.Tidying
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.ScreenTestApp
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class ReplayTest {
    @get:Rule val rule = createComposeRule()
    @get:Rule val tmp = TemporaryFolder()
    private var now = 1_798_000_000_000L

    private fun state(along: Double) = Navigation.State(
        active = true, stepIndex = 1, toStepM = 500.0, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 30, remainingM = 5000 - along, remainingS = 600.0,
        offRoute = false, rerouted = false, arrived = false, roadName = "Mill Lane", roadRef = "", roadRefStyle = Navigation.RefStyle.entries[0], say = emptyList(),
        snappedLat = 53.4 + along / 111_000, snappedLon = -2.2, alongM = along, onRoute = true,
    )

    private val phone = DriveLog.Phone(30.0, 41.0, 0, 80)

    private fun drive(log: DriveLog) {
        log.start()
        for (i in 0..120) {
            if (i == 20) log.event("Said: In 300 yards, turn left")
            val s = state(i * 13.0)
            val ui = DriveController.Ui(state = if (i == 60) s.copy(rerouted = true) else if (i in 55..59) s.copy(offRoute = true) else s, speedMph = 29, gpsLost = i in 80..99)
            log.put(ui, s.snappedLat + 0.00003, -2.20004, 6.0, phone)
            now += 1000
        }
        log.stop()
    }

    @Test fun a_drive_is_kept_and_read_back() {
        drive(DriveLog(tmp.root) { now })
        val f = DriveLog.all(tmp.root).single()
        val m = DriveLog.read(f)
        assertEquals(121, m.size)
        assertEquals(29, m[5].mph)
        assertEquals(53.4 + 5 * 13.0 / 111_000, m[5].shownLat, 1e-5)
        val events = m.flatMap { x -> x.events.map { x.t.toInt() to it } }
        assertEquals(listOf(20 to "Said: In 300 yards, turn left", 55 to "Off the route", 60 to "New route: off the route", 80 to "GPS lost", 100 to "GPS back"), events)
        assertEquals("2 min · 1 new route · no GPS for 20 s", DriveLog.summary(m))
        // The app died in the middle of a line.
        f.appendText("{\"t\":121,\"lat\":53.")
        assertEquals(121, DriveLog.read(f).size)
    }

    @Test fun what_tidying_memory_cost_is_kept_second_by_second() {
        val log = DriveLog(tmp.root) { now }
        log.start()
        assertTrue(log.on)
        val counts = listOf(Tidying.Count(0, 7, 20, 900_000), Tidying.Count(1000, 7, 20, 900_000 + 2048), Tidying.Count(2000, 9, 26, 900_000 + 4096))
        for (c in counts) {
            val s = state(1.0)
            log.put(DriveController.Ui(state = s, speedMph = 29), 53.4, -2.2, 6.0, phone.copy(answerMs = 34.0, memory = c))
            now += 1000
        }
        log.stop()
        assertTrue(!log.on)
        val m = DriveLog.read(DriveLog.all(tmp.root).single())
        assertEquals(listOf(0, 0, 2), m.map { it.tidied })
        assertEquals(listOf(0, 0, 6), m.map { it.heldUpMs })
        assertEquals(listOf(0, 2, 2), m.map { it.madeKb })
        assertEquals(34.0, m[0].answerMs, 0.0)
        assertEquals("Memory tidied 60.0 times a minute, held up 6 ms, 0.1 MB made a minute (last 2 s)", Tidying.words(counts.first(), counts.last()))
        assertEquals("", Tidying.words(counts.first(), counts.first()))
    }

    @Test fun nothing_is_written_unless_it_was_started() {
        val log = DriveLog(tmp.root) { now }
        log.event("Said: hello")
        log.put(DriveController.Ui(state = state(1.0)), 53.0, -2.0, 5.0, phone)
        assertTrue(tmp.root.listFiles()!!.isEmpty())
        assertFalse("off by default", Settings.Values().recordDrives)
    }

    @Test fun ten_drives_for_two_weeks() {
        repeat(14) { val l = DriveLog(tmp.root) { now }; l.start(); l.stop(); now += 60_000 }
        assertEquals(10, DriveLog.all(tmp.root).size)
        now += 15 * 86_400_000L
        val l = DriveLog(tmp.root) { now }; l.start(); l.stop()
        assertEquals(1, DriveLog.all(tmp.root).size)
    }

    @Test fun the_screen_goes_to_what_happened_and_deletes() {
        drive(DriveLog(tmp.root) { now })
        var shared: File? = null
        rule.setContent { DriveMateTheme(ThemeChoice.Night) { ReplayScreen(tmp.root, { shared = it }, {}) } }
        fun there(words: String) = rule.waitUntil(5_000) { rule.onAllNodesWithText(words, substring = true).fetchSemanticsNodes().isNotEmpty() }
        there("1 new route")
        rule.onNodeWithText("1 new route", substring = true).performClick()
        there("GPS lost")
        rule.onNodeWithText("29 mph in a 30", substring = true).assertIsDisplayed()
        rule.onNodeWithText("GPS lost").performClick()
        there("no GPS")
        System.getenv("DM_SHOTS")?.let { dir -> // a picture to look at
            File(dir, "replay.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it) }
        }
        rule.onNodeWithText("Share").performClick()
        assertEquals(DriveLog.all(tmp.root).single(), shared)
        rule.onNodeWithText("Delete").performClick()
        there("No drives yet")
        rule.onAllNodesWithText("1 new route", substring = true).assertCountEquals(0)
        assertTrue(DriveLog.all(tmp.root).isEmpty())
    }
}
