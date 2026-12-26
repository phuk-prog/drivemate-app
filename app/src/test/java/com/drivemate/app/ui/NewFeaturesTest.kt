package com.drivemate.app.ui

import android.graphics.Bitmap
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver
import com.drivemate.app.engine.Navigation.RefStyle
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** What the master plan added to the driving screen: the motorway sign, bends, stops, reports, the head-up display, buttons on the other side. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class NewFeaturesTest {
    @get:Rule val rule = createComposeRule()

    private val exit = Navigation.Step(Maneuver.ExitLeft, 0, "", "A34", RefStyle.Primary, "Stoke-on-Trent, Stafford", "Take the exit at junction 14 towards Stafford",
        listOf("slight_left", "through", "through", "through"), listOf(true, false, false, false), -15.0, 1000.0, junction = "14", laneFollow = listOf("slight_left", "", "", ""))
    private val state = Navigation.State(
        active = true, stepIndex = 1, toStepM = 520.0, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 70, remainingM = 60_000.0, remainingS = 3_000.0,
        offRoute = false, rerouted = false, arrived = false, roadName = "M6", roadRef = "M6", roadRefStyle = RefStyle.Motorway, say = emptyList(),
        snappedLat = 52.8, snappedLon = -2.1, alongM = 480.0, onRoute = true, laneRangeM = 1600.0,
    )
    private val stops = listOf(SavedPlace("Tesco", "Stafford", 52.8, -2.1), SavedPlace("Mum", "", 52.9, -2.2), SavedPlace("Post office", "Stone", 52.9, -2.15))
    private fun ui(s: Navigation.State = state, stops: List<SavedPlace> = emptyList()) = DriveController.Ui(stops = stops, state = s, steps = listOf(exit, exit), speedMph = 68, headingDeg = 300.0)

    private val done = mutableListOf<String>()

    private fun show(ui: DriveController.Ui, w: Int, h: Int, shot: String, night: Boolean = true, right: Boolean = false, mic: Mic? = null) {
        rule.setContent {
            DriveMateTheme(if (night) ThemeChoice.Night else ThemeChoice.Day) {
                Box(Modifier.size(w.dp, h.dp)) {
                    DriveLayout(ui, "Mum", 0L, {}, true, {}, null, { emptyList() }, { null }, follow = {}, showRoute = {}, phoneOnRight = right, mic = mic,
                        onStops = { l -> done += l.joinToString { it.name }; null }, onBlock = { m -> done += "blocked ${m.toInt()}"; "There is no other way round" },
                        report = Report({ done += "limit $it"; "$it mph on M6, from now on" }, { done += "undo"; "As it was" }, { done += it; "Marked" }), onHud = { done += "hud" }) { }
                }
            }
        }
        picture(shot)
    }

    private fun picture(shot: String) {
        rule.waitForIdle()
        val dir = System.getenv("DM_SHOTS") ?: return
        File(dir, "new-$shot.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun box(d: String) = rule.onNodeWithContentDescription(d).fetchSemanticsNode().boundsInRoot

    @Test fun the_sign_over_the_motorway() {
        show(ui(), 412, 915, "gantry")
        rule.onNodeWithContentDescription("Road sign").assertExists()
        rule.onNodeWithText("Stoke-on-Trent, Stafford").assertExists()
        rule.onNodeWithText("14").assertExists()
        assertTrue("the lanes are in the strip under the sign", box("Lanes").top >= box("Road sign").bottom)
        rule.assertNoSidewaysOverflow("gantry")
    }

    @Test fun no_sign_too_early_or_on_a_street() {
        assertFalse(hasGantry(state.copy(toStepM = 1200.0), exit))
        assertFalse(hasGantry(state.copy(roadRefStyle = RefStyle.Other), exit))
        assertFalse("nothing is made up", hasGantry(state, exit.copy(towards = "")))
    }

    @Test fun a_sharp_bend() {
        show(ui(state.copy(toStepM = 3000.0, bendKind = 3, bendRight = true, bendInM = 180.0)), 360, 640, "bend", night = false)
        rule.onNodeWithContentDescription("Sharp bend to the right").assertExists()
        rule.assertNoSidewaysOverflow("bend")
    }

    @Test fun buttons_within_reach_of_the_other_hand() {
        show(ui(), 412, 915, "right", right = true, mic = Mic(true) {})
        assertTrue(box("Mute").right < box("Compass").left)
        rule.onNodeWithContentDescription("Listening").assertExists()
    }

    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun sideways_with_the_panel_on_the_right() {
        show(ui(), 915, 412, "right-sideways", right = true)
        assertTrue(box("Mute").right < box("End drive").left)
        rule.assertNoSidewaysOverflow("sideways")
    }

    @Test fun stops_in_another_order() {
        show(ui(state.copy(stopsLeft = 3, toStopM = 9000.0, toStopS = 700.0), stops), 412, 915, "stop-line")
        rule.onNodeWithText("Next stop 12 min · Tesco").assertExists()
        rule.onNodeWithText("Next stop 12 min · Tesco").performClick()
        rule.waitForIdle()
        rule.onNodeWithContentDescription("Mum earlier").performScrollTo().performClick()
        rule.onNodeWithContentDescription("Leave out Tesco").performClick()
        assertEquals(listOf("Mum, Tesco, Post office", "Mum, Post office"), done)
    }

    private val line = Navigation.Rail(0.12, listOf(Navigation.RailMark(true, 0.3, 0.3, 0.3, 0, 1), Navigation.RailMark(false, 0.5, 0.48, 0.6, 12, 1), Navigation.RailMark(true, 0.75, 0.75, 0.75, 0, 3)))
    private fun drives(right: Boolean, night: Boolean) = show(ui().copy(rail = line), 412, 915, "rail-${if (right) "left" else "right"}-${if (night) "night" else "day"}", night, right)

    @Test fun the_line_of_the_drive_on_the_right() {
        drives(false, true)
        val b = box(railWords(line))
        assertTrue(b.width / rule.density.density <= 28.5f)
        assertTrue("on the right", b.left > rule.onRoot().fetchSemanticsNode().boundsInRoot.width * 0.85f)
        assertTrue("under the buttons", b.top >= box("Overview").bottom)
    }
    @Test fun the_line_of_the_drive_on_the_left_when_the_phone_is_on_the_right() {
        drives(true, false)
        assertTrue("on the left", box(railWords(line)).right < rule.onRoot().fetchSemanticsNode().boundsInRoot.width * 0.15f)
        assertTrue("under the buttons", box(railWords(line)).top >= box("Overview").bottom)
    }
    @Test fun no_line_where_it_would_be_too_short_or_the_drive_is_over() {
        show(ui().copy(rail = line), 360, 480, "rail-none")
        assertEquals(0, rule.onAllNodesWithContentDescription(railWords(line)).fetchSemanticsNodes().size)
    }
    @Test fun the_line_in_words() {
        assertEquals("12% of the way, 4 speed cameras to come, 12 min of delays", railWords(line))
        assertEquals("50% of the way", railWords(Navigation.Rail(0.5, emptyList())))
        assertEquals("0% of the way, 1 speed camera to come", railWords(Navigation.Rail(0.0, line.marks.take(1))))
    }

    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun head_up() {
        val mirrored = mutableListOf<Boolean>()
        rule.setContent { Box(Modifier.size(915.dp, 412.dp)) { HudScreen(ui(state.copy(toStepM = 420.0)), false, { mirrored += it }) { done += "closed" } } }
        picture("hud")
        rule.onNodeWithText("68").assertExists()
        rule.onNodeWithText("Mirrored").performClick()
        rule.onNodeWithText("Map").performClick()
        assertEquals(listOf(true), mirrored)
        assertEquals(listOf("closed"), done)
        assertEquals(1, rule.onAllNodesWithContentDescription("Head-up display").fetchSemanticsNodes().size)
    }

    @Test fun the_bar_that_runs_out() {
        assertEquals(200.0, countdownFromM(5.0), 0.1)
        assertEquals(626.0, countdownFromM(31.3), 1.0)
        assertEquals("north-east", pointOfCompass(51.0, -1.0, 51.01, -0.985))
        assertEquals("west", pointOfCompass(51.0, -1.0, 51.0, -1.02))
    }
}
