package com.drivemate.app.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeDown
import androidx.compose.ui.test.swipeUp
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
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

/** Home with places on it: everything whole and tappable at every size. DM_SHOTS saves pictures, as in [DriveLayoutTest]. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class HomeLayoutTest {
    @get:Rule val rule = createComposeRule()

    private val home = SavedPlace("Home", "Cheadle", 53.40, -2.19)
    private val work = SavedPlace("Work", "Manchester", 53.50, -2.20)
    private val shop = SavedPlace("Morrisons", "Edgeley Road, Stockport", 53.3999, -2.1872)
    private val cafe = SavedPlace("Costa Drive Thru", "Wythenshawe", 53.38, -2.26)
    private var went: SavedPlace? = null
    private var set = 0

    private var zoomed = 0
    private var asked = 0
    private val here = GpsFilter.Estimate(53.4025, -2.1905, 0.0, 0.0, 5.0, false, 0.0)
    private val many = listOf(shop, cafe) + List(5) { SavedPlace("Place $it", "", 53.0 + it, -2.0) }

    private fun show(w: Int = 412, h: Int = 915, night: Boolean = false, home: SavedPlace? = this.home, shot: String = "", black: Boolean = false, sunny: Boolean = false, moved: Boolean = true,
        at: GpsFilter.Estimate? = here, allowed: Boolean = true, old: Boolean = false, recents: List<SavedPlace> = listOf(home ?: work, shop, cafe)) {
        rule.setContent {
            DriveMateTheme(if (night) ThemeChoice.Night else ThemeChoice.Day, black = black, sunny = sunny) {
                Box(Modifier.size(w.dp, h.dp)) {
                    HomeScreen(
                        map = { m, _ ->
                            val f = System.getenv("DM_SHOTS")?.let { File(it, "$shot.png") }?.takeIf { shot.isNotEmpty() && it.exists() }
                            Box(m) { if (f != null) Image(BitmapFactory.decodeFile(f.path).asImageBitmap(), null, m, contentScale = ContentScale.FillBounds) }
                        },
                        home = home, work = work, recents = recents, moved = moved, mic = Mic(false) { asked++ }, roughOld = old, roughLine = if (at == null) "From where you last were" else "",
                        times = mapOf(this@HomeLayoutTest.home to TripTime(480.0, 3500.0), work to TripTime(2040.0, 18000.0), shop to TripTime(300.0, 1700.0), cafe to TripTime(90.0, 80.0)),
                        estimate = at,
                        hasLocation = allowed, dataReady = true, offlineCard = {}, whereLine = "Stockport Road",
                        onAllowLocation = {}, onSearch = {}, onSetHome = { set++ }, onSetWork = {}, onGo = { went = it }, onSettings = {}, onNearby = {}, onZoom = { zoomed += it },
                    )
                }
            }
        }
        rule.waitForIdle()
        val dir = System.getenv("DM_SHOTS") ?: return
        if (shot.isNotEmpty()) File(dir, "screen-$shot.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun check(label: String) {
        rule.assertNoSidewaysOverflow(label)
        val root = rule.onRoot().fetchSemanticsNode().boundsInRoot
        val b = listOf("Search for a place", "Settings", "Back to where I am", "Say where to", "Drive to Home", "Drive to Work")
            .associateWith { rule.onNodeWithContentDescription(it).fetchSemanticsNode().boundsInRoot }
        for ((name, r) in b) {
            assertTrue("$label: $name is cut off", r.left >= 0 && r.top >= 0 && r.right <= root.right + 1 && r.bottom <= root.bottom + 1)
            for ((other, o) in b) if (name != other && setOf(name, other) != setOf("Search for a place", "Say where to")) assertFalse("$label: $name overlaps $other", r.overlaps(o))
        }
        for (k in listOf("Fuel", "Parking", "Charging")) rule.onNodeWithText(k).assertIsDisplayed()
        rule.badButtons().let { assertTrue("$label: $it", it.isEmpty()) }
        // Docked: nothing of the map under the sheet, and search in the lower half.
        if (root.height > root.width) assertTrue("$label: search is within reach of the thumb", b.getValue("Search for a place").top > root.height * 0.45f)
    }

    @Test fun day() { show(shot = "home-d"); check("day"); rule.onNodeWithText("8 min").assertIsDisplayed(); rule.onNodeWithText("Morrisons").assertIsDisplayed() }
    @Test fun night() { show(night = true, shot = "home-n"); check("night") }
    @Test fun small_phone() { show(360, 640); check("360x640") }
    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun landscape() { show(800, 360, shot = "home-l"); check("800x360") }
    @Test @Config(qualifiers = "w1280dp-h480dp-160dpi") fun wide() { show(1280, 480); check("1280x480") }

    @Test fun black() { show(night = true, black = true, shot = "home-b"); check("black") }
    @Test fun sun() { show(sunny = true, shot = "home-s"); check("sun") }
    @Test @Config(qualifiers = "w412dp-h915dp-420dpi", fontScale = 2f) fun largest_text() { show(shot = "home-t"); rule.assertNoSidewaysOverflow("2x"); for (t in listOf("Fuel", "Parking", "Charging")) assertFalse(t, rule.cutTexts(scrolls = true).any { t in it }); rule.badButtons(scrolls = true).let { assertTrue("$it", it.isEmpty()) } }

    @Test fun the_way_back_shows_only_once_the_map_is_moved() { show(moved = false); rule.onNodeWithContentDescription("Back to where I am").assertDoesNotExist() }

    @Test fun without_zoom_buttons_the_map_can_still_be_zoomed() {
        show()
        rule.onNodeWithContentDescription("Zoom in").assertDoesNotExist()
        val does = rule.onNodeWithContentDescription("Map").fetchSemanticsNode().config[SemanticsActions.CustomActions]
        assertEquals(listOf("Zoom in", "Zoom out", "Back to where I am"), does.map { it.label })
        does[0].action(); does[0].action(); does[1].action()
        assertEquals(1, zoomed)
    }

    @Test fun gps_says_how_it_is() {
        show(); rule.onNodeWithText("GPS Ready").assertIsDisplayed(); rule.onNodeWithText("DriveMate").assertIsDisplayed()
    }
    @Test fun gps_searching() { show(at = null, shot = "home-g"); rule.onNodeWithText("Finding GPS").assertIsDisplayed(); rule.onNodeWithText("DriveMate").assertIsDisplayed() }
    @Test fun gps_old() { show(at = null, old = true); rule.onNodeWithText("Last place, finding GPS").assertIsDisplayed() }
    @Test fun gps_off() { show(at = null, allowed = false); rule.onNodeWithText("Location is off").assertIsDisplayed(); rule.onNodeWithText("Allow location").assertIsDisplayed() }

    @Test fun pulled_up_it_shows_every_recent_place_and_pulled_down_the_map() {
        show(recents = many)
        rule.onNodeWithText("Place 4").assertDoesNotExist()
        rule.onNodeWithContentDescription("Search for a place").performTouchInput { swipeUp(startY = centerY, endY = centerY - 400f) }
        rule.onNodeWithText("Place 4").performScrollTo().assertIsDisplayed()
        rule.onNodeWithContentDescription("Show less").performClick()
        rule.onNodeWithText("Place 4").assertDoesNotExist()
        rule.onNodeWithContentDescription("Drive to Home").performTouchInput { swipeDown(startY = centerY, endY = centerY + 400f) }
        rule.onNodeWithContentDescription("Drive to Home").assertDoesNotExist()
        rule.onNodeWithContentDescription("Search for a place").assertIsDisplayed()
        rule.onNodeWithContentDescription("Show more").performClick()
        rule.onNodeWithContentDescription("Drive to Home").assertIsDisplayed()
    }

    @Test fun the_microphone_is_a_button_of_its_own() { show(); rule.onNodeWithContentDescription("Say where to").performClick(); assertEquals(1, asked) }

    @Test fun one_tap_home() {
        show()
        rule.onNodeWithContentDescription("Drive to Home").performClick()
        assertEquals(home, went)
    }

    @Test fun recent_places_go_too_and_home_is_not_listed_twice() {
        show()
        rule.onNodeWithText("Morrisons").performClick()
        assertEquals(shop, went)
        rule.onNodeWithText("Cheadle").assertDoesNotExist()
    }

    @Test fun no_home_yet_asks_for_it() {
        show(home = null)
        rule.onNodeWithContentDescription("Set Home").performClick()
        assertEquals(1, set)
    }
}
