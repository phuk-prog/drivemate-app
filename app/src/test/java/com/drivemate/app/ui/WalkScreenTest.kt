package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.engine.WalkPaths
import com.drivemate.app.engine.WalkProgress
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** From the car to the door: 111 m north, then 69 m east. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class WalkScreenTest {
    @get:Rule val rule = createComposeRule()

    private val way = WalkPaths.Way(
        doubleArrayOf(51.5, -1.0, 51.501, -1.0, 51.501, -0.999),
        listOf(WalkPaths.Step(0.0, 0.0, "Go north on High Street"), WalkPaths.Step(111.2, 90.0, "Turn right onto the path"), WalkPaths.Step(180.4, 0.0, "You are there")),
        180.4, 135.0, 40.0,
    )

    @Test fun progress_goes_forward_only() {
        val p = WalkProgress(way)
        val start = p.at(51.5001, -1.0)
        assertEquals("Turn right onto the path", start.step.text)
        assertEquals(100.0, start.toStepM, 2.0)
        assertEquals(169.0, start.leftM, 2.0)
        assertFalse(start.arrived)
        assertEquals("You are there", p.at(51.501, -0.9997).step.text)
        // A poor fix a street away changes nothing, and is known for what it is.
        val poor = p.at(51.503, -1.0)
        assertTrue(poor.offM > 150)
        assertTrue(poor.leftM < 60)
        assertTrue(p.at(51.501, -0.99902).arrived)
    }

    private fun at(lat: Double, lon: Double) = GpsFilter.Estimate(lat, lon, 1.2, 0.0, 6.0, false, 0.0)

    @Test fun the_screen_says_what_to_do_and_when_it_is_done() {
        var here by mutableStateOf<GpsFilter.Estimate?>(at(51.5001, -1.0))
        var there = 0
        var ended = 0
        var lost = 0
        rule.setContent {
            DriveMateTheme(ThemeChoice.Day, true) {
                WalkScreen({ m -> Box(m) }, SavedPlace("Town Hall", "", 51.5013, -0.999), way, here, { lost++ }, { there++ }, {}, { ended++ })
            }
        }
        rule.onNodeWithText("Turn right onto the path").assertIsDisplayed()
        rule.onNodeWithText("Walk to Town Hall").assertIsDisplayed()
        rule.runOnIdle { here = at(51.501, -0.99901) }
        rule.waitForIdle()
        rule.onNodeWithText("You are there").assertIsDisplayed()
        assertEquals(1, there)
        rule.onNodeWithText("The map has no path for the last part", substring = true).assertIsDisplayed()
        rule.onNodeWithText("Done").performClick()
        assertEquals(1, ended)
        assertEquals(0, lost)
    }

    @Test fun well_off_the_way_for_a_while_asks_for_another() {
        var here by mutableStateOf<GpsFilter.Estimate?>(at(51.5001, -1.0))
        var lost = 0
        rule.setContent { DriveMateTheme(ThemeChoice.Night, false) { WalkScreen({ m -> Box(m) }, SavedPlace("Your car", "Level 3, bay 42", 51.501, -0.999), way, here, { lost++ }, {}, {}, {}) } }
        rule.onNodeWithText("Level 3, bay 42").assertIsDisplayed()
        rule.onNodeWithText("Walk to your car").assertIsDisplayed()
        repeat(9) { i -> rule.runOnIdle { here = at(51.5001, -1.002 - i * 1e-6) }; rule.waitForIdle() }
        assertEquals(0, lost)
        repeat(4) { i -> rule.runOnIdle { here = at(51.5001, -1.003 - i * 1e-6) }; rule.waitForIdle() }
        assertEquals(1, lost)
    }
}
