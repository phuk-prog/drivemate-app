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

    private fun show(w: Int = 412, h: Int = 915, night: Boolean = false, home: SavedPlace? = this.home, shot: String = "") {
        rule.setContent {
            DriveMateTheme(if (night) ThemeChoice.Night else ThemeChoice.Day) {
                Box(Modifier.size(w.dp, h.dp)) {
                    HomeScreen(
                        map = { m, _ ->
                            val f = System.getenv("DM_SHOTS")?.let { File(it, "$shot.png") }?.takeIf { shot.isNotEmpty() && it.exists() }
                            Box(m) { if (f != null) Image(BitmapFactory.decodeFile(f.path).asImageBitmap(), null, m, contentScale = ContentScale.FillBounds) }
                        },
                        home = home, work = work, recents = listOf(home ?: work, shop, cafe),
                        times = mapOf(this@HomeLayoutTest.home to TripTime(480.0, 3500.0), work to TripTime(2040.0, 18000.0), shop to TripTime(300.0, 1700.0), cafe to TripTime(90.0, 80.0)),
                        estimate = GpsFilter.Estimate(53.4025, -2.1905, 0.0, 0.0, 5.0, false, 0.0),
                        hasLocation = true, dataReady = true, offlineCard = {}, whereLine = "Stockport Road",
                        onAllowLocation = {}, onSearch = {}, onSetHome = { set++ }, onSetWork = {}, onGo = { went = it }, onSettings = {}, onNearby = {}, onZoom = {},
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
        val b = listOf("Search for a place", "Settings", "Zoom in", "Zoom out", "Back to where I am", "Drive to Home", "Drive to Work")
            .associateWith { rule.onNodeWithContentDescription(it).fetchSemanticsNode().boundsInRoot }
        for ((name, r) in b) {
            assertTrue("$label: $name is cut off", r.left >= 0 && r.top >= 0 && r.right <= root.right + 1 && r.bottom <= root.bottom + 1)
            for ((other, o) in b) if (name != other) assertFalse("$label: $name overlaps $other", r.overlaps(o))
        }
        for (k in listOf("Fuel", "Parking", "Charging")) rule.onNodeWithText(k).assertIsDisplayed()
    }

    @Test fun day() { show(shot = "home-d"); check("day"); rule.onNodeWithText("8 min").assertIsDisplayed(); rule.onNodeWithText("Morrisons").assertIsDisplayed() }
    @Test fun night() { show(night = true, shot = "home-n"); check("night") }
    @Test fun small_phone() { show(360, 640); check("360x640") }
    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun landscape() { show(800, 360, shot = "home-l"); check("800x360") }
    @Test @Config(qualifiers = "w1280dp-h480dp-160dpi") fun wide() { show(1280, 480); check("1280x480") }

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
