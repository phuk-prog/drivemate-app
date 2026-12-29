package com.drivemate.app.ui

import android.graphics.Bitmap
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.RoadReviews
import com.drivemate.app.engine.Navigation
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** The questions after a drive. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class RoadReviewScreenTest {
    @get:Rule val rule = createComposeRule()

    private fun item(lanes: Boolean, road: String, mph: Int = 0, arrows: String = "") = RoadReviews.Item(
        Navigation.Difference(lanes, 0, road, 1L, false, 268.0, mph, arrows, "53.4,-2.2;53.41,-2.2"), 1L, "2026-12-22")

    private fun shot(name: String) = System.getenv("DM_SHOTS")?.let { dir ->
        File(dir, "screen-$name.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun run(w: Int, h: Int, night: Boolean, shots: Boolean) {
        val left = mutableStateOf(listOf(item(false, "Stockport Road", 30), item(true, "Hollywood Way", arrows = "left|through|through"), item(false, "")))
        val said = mutableListOf<String>()
        fun next(what: String) { said += what; left.value = left.value.drop(1) }
        rule.setContent {
            DriveMateTheme(if (night) ThemeChoice.Night else ThemeChoice.Day) {
                Box(Modifier.size(w.dp, h.dp)) {
                    RoadReviewScreen(left.value, { _, m -> next("$m") }, { _, l -> next(l) }, onNotSure = { next("not sure") }, onDone = { said += "done" })
                }
            }
        }
        rule.onNodeWithText("1 of 3").assertIsDisplayed()
        rule.onNodeWithText("Going west. Our map says 30 mph, but the maps disagree.").assertIsDisplayed()
        rule.assertNoSidewaysOverflow("limit")
        if (shots) shot("review-limit")
        rule.onNodeWithContentDescription("40 mph").performClick()
        rule.onNodeWithText("2 of 3").assertIsDisplayed()
        rule.onNodeWithContentDescription("Lane 3: ahead").performClick() // left
        rule.onNodeWithContentDescription("Lane 3: left").performClick()  // right
        rule.assertNoSidewaysOverflow("lanes")
        if (shots) shot("review-lanes")
        rule.onNodeWithText("That is what I saw").performClick()
        rule.onNodeWithText("A road with no name").assertIsDisplayed()
        rule.onNodeWithText("Not sure").performClick()
        rule.onNodeWithText("Done").performClick()
        assertEquals(listOf("40", "left|through|right", "not sure", "done"), said)
    }

    @Test fun both_maps_side_by_side() {
        val a = item(false, "Stockport Road", 30).let { it.copy(place = it.place.copy(theirMph = 40)) }
        val b = item(true, "Hollywood Way").let { it.copy(place = it.place.copy(theirLanes = "left|through")) }
        val left = mutableStateOf(listOf(a, a.copy(timeMs = 2), b))
        val said = mutableListOf<String>()
        fun next(what: String) { said += what; left.value = left.value.drop(1) }
        rule.setContent { DriveMateTheme { Box(Modifier.size(360.dp, 640.dp)) { RoadReviewScreen(left.value, { _, m -> next("$m") }, { _, l -> next(l) }, onNotSure = { next("not sure") }, onDone = {}) } } }
        rule.onNodeWithText("Which is right?").assertIsDisplayed()
        rule.onNodeWithText("TomTom").performClick()
        rule.onNodeWithText("DriveMate's map").performClick()
        rule.onNodeWithText("No lanes").assertIsDisplayed()
        rule.assertNoSidewaysOverflow("both")
        rule.onNodeWithText("TomTom").performClick()
        assertEquals(listOf("40", "30", "left|through"), said)
    }

    @Test fun day() = run(412, 915, night = false, shots = true)
    @Test fun small_phone_at_night() = run(360, 640, night = true, shots = false)
    @Test fun the_compass_word() = assertEquals(listOf("north", "north", "east", "south-west"), listOf(0.0, 350.0, 90.0, 225.0).map(::compassWord))
}
