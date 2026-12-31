package com.drivemate.app.ui

import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.TripConditions
import com.drivemate.app.ui.theme.DriveMateTheme
import java.time.LocalDateTime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE) // one sandbox for all, so the engine loads once
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp")
class ArrivalTimesTest {
    @get:Rule val rule = createComposeRule()

    @Test fun rush_hour_is_busier_than_the_evening() {
        val monday = LocalDateTime.of(2026, 12, 21, 17, 15)
        assertTrue(TripConditions.now(1.0, monday).busyness > 1.3)
        assertTrue(TripConditions.now(1.0, monday.withHour(22)).busyness < 0.5)
        assertTrue("a Sunday at eight is quiet", TripConditions.now(1.0, monday.minusDays(1).withHour(8)).busyness < 0.7)
    }

    @Test fun a_live_delay_is_added_to_clear_roads_not_on_top_of_the_usual_one() {
        val o = Planner.Option(0, 5000.0, 900.0, 0.0, false, false, emptyList(), DoubleArray(0), "", quietSeconds = 700.0)
        assertEquals(900.0, o.secondsWith(null), 0.0)
        assertEquals(760.0, o.secondsWith(60.0), 0.0)
    }

    @Test fun settings_say_what_was_learned_and_can_forget_it() {
        var v = Settings.Values(driveRatios = List(16) { 1.2 })
        rule.setContent {
            DriveMateTheme {
                SettingsScreen(v = v, onChange = { v = it(v) }, offlineCard = {}, mapsCard = {}, gpsCard = {}, testTomTom = { "" }, testHere = { "" }, start = SettingsPart.Navigation, startAdvanced = true, onBack = {})
            }
        }
        rule.onNodeWithText("Learned from your last 16 drives: 13% longer", substring = true).performScrollTo()
        rule.onNodeWithText("Start learning again").performScrollTo().performClick()
        assertTrue(v.driveRatios.isEmpty())
    }

    @Test fun lanes_can_be_compared_with_the_key_and_the_result_sent() {
        val held = androidx.compose.runtime.mutableStateOf(Settings.Values())
        rule.setContent {
            DriveMateTheme {
                SettingsScreen(v = held.value, onChange = { held.value = it(held.value) }, offlineCard = {}, mapsCard = {}, gpsCard = {}, testTomTom = { "" }, testHere = { "" },
                    compareLanes = { say -> say("1 of 117"); "117 real junctions" }, start = SettingsPart.Navigation, startAdvanced = true, onBack = {})
            }
        }
        rule.onNodeWithText("Compare").assertDoesNotExist()
        held.value = held.value.copy(tomtomKey = "test-only")
        rule.onNodeWithText("Compare").performScrollTo().performClick()
        rule.onNodeWithText("117 real junctions").performScrollTo()
        rule.onNodeWithText("Send the result").performScrollTo()
    }
}
