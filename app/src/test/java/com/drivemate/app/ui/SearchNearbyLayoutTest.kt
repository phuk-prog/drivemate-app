package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Search
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.ui.theme.DriveMateTheme
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = BIG_WINDOW)
class SearchNearbyLayoutTest {
    @get:Rule val rule = createComposeRule()

    private fun setScreen(w: Int, h: Int, content: @Composable () -> Unit) {
        rule.setContent { DriveMateTheme { Box(Modifier.size(w.dp, h.dp)) { content() } } }
    }

    private val wells = Search.Result(
        name = "Wells Cathedral", area = "Wells", kind = Search.Kind.values()[0],
        lat = 51.2091, lon = -2.6461, distanceM = 1200.0,
    )

    // --- Search: type, see results, pick one ---

    @Test fun search_portrait() = searchAt(0)
    @Test fun search_landscape() = searchAt(1)
    @Test fun search_wide() = searchAt(2)

    private fun searchAt(i: Int) {
        val (w, h) = SCREEN_SIZES[i]
        var picked: SavedPlace? = null
        setScreen(w, h) {
            SearchScreen(
                title = "Where to",
                recents = emptyList(),
                search = { q -> if (q.isBlank()) emptyList() else listOf(wells) },
                onBack = {},
                onPick = { picked = it },
            )
        }
        rule.onNode(hasSetTextAction()).performTextInput("wells")
        // The search runs off the main thread, which waitForIdle does not wait for.
        rule.waitUntil(5000) { rule.onAllNodesWithText("Wells Cathedral").fetchSemanticsNodes().isNotEmpty() }
        rule.onNodeWithText("Wells Cathedral").assertIsDisplayed().performClick()
        assertEquals("Wells Cathedral", picked?.name)
        rule.assertNoSidewaysOverflow("search ${w}x$h")
    }

    // --- Nearby: fuel, parking, EV; one place, picked ---

    @Test fun nearby_portrait() = nearbyAt(0)
    @Test fun nearby_landscape() = nearbyAt(1)
    @Test fun nearby_wide() = nearbyAt(2)

    private fun nearbyAt(i: Int) {
        val (w, h) = SCREEN_SIZES[i]
        var picked: SavedPlace? = null
        setScreen(w, h) {
            NearbyScreen(
                first = NearbyKind.Fuel,
                title = "Nearby",
                offline = { listOf(NearbyPlace("Esso Wells", "Wells", 51.21, -2.65, 800.0, null)) },
                online = null,
                chargingNow = null,
                onBack = {},
                onPick = { picked = it },
            )
        }
        // The places are looked up in the background, which the test's clock knows nothing of.
        rule.waitUntil(10_000) { runCatching { rule.onNodeWithText("Esso Wells").assertIsDisplayed() }.isSuccess }
        rule.onNodeWithText("Esso Wells").assertIsDisplayed().performClick()
        assertEquals("Esso Wells", picked?.name)
        rule.assertNoSidewaysOverflow("nearby ${w}x$h")
    }
}
