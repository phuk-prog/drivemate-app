package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.theme.DriveMateTheme
import androidx.compose.ui.test.assertIsOn
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * The route preview in the two states that need no native route plan: "Planning routes…" and "no route".
 * (A plan with route cards needs road data, so it is checked on the emulator and in the drive checks.)
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = BIG_WINDOW)
class PreviewLayoutTest {
    @get:Rule val rule = createComposeRule()

    private val to = SavedPlace("Wells Cathedral", "Wells", 51.2091, -2.6461)

    private fun setScreen(w: Int, h: Int, content: @Composable () -> Unit) {
        rule.setContent { DriveMateTheme { Box(Modifier.size(w.dp, h.dp)) { content() } } }
    }

    private fun assertNoGoButton() =
        assertTrue("Go must not show without a route", rule.onAllNodesWithText("GO").fetchSemanticsNodes().isEmpty())

    @Composable
    private fun preview(planning: Boolean, error: String?) =
        PreviewScreen(
            map = { m, _ -> Box(m) },
            preview = RoutingController.Preview(to = to, plan = null, planning = planning, error = error),
            startError = null,
            onSelect = {},
            onGo = {},
            onBack = {},
        )

    @Test fun planning_portrait() = planning(0)
    @Test fun planning_landscape() = planning(1)
    @Test fun planning_wide() = planning(2)

    private fun planning(i: Int) {
        val (w, h) = SCREEN_SIZES[i]
        setScreen(w, h) { preview(planning = true, error = null) }
        rule.onNodeWithText("Wells Cathedral").assertIsDisplayed()
        rule.onNodeWithText("Planning routes…").assertIsDisplayed()
        rule.onNodeWithText("GO").assertIsNotEnabled() // there, and grey, until there is a way
        rule.assertNoSidewaysOverflow("preview planning ${w}x$h")
    }

    @Test fun noRoute_portrait() = noRoute(0)
    @Test fun noRoute_landscape() = noRoute(1)
    @Test fun noRoute_wide() = noRoute(2)

    private fun noRoute(i: Int) {
        val (w, h) = SCREEN_SIZES[i]
        setScreen(w, h) { preview(planning = false, error = "No route to Wells Cathedral by car") }
        rule.onNodeWithText("No route to Wells Cathedral by car").assertIsDisplayed()
        assertNoGoButton()
        rule.assertNoSidewaysOverflow("preview no route ${w}x$h")
    }

    /** No way without a ferry: the switch that says so must still be there to take back. */
    @Test fun noRoute_canStillBeChanged() {
        var tolls = 0
        var stop = 0
        setScreen(360, 640) {
            PreviewScreen(map = { m, _ -> Box(m) }, preview = RoutingController.Preview(to = to, error = "No route", planning = false), startError = null, onSelect = {}, onGo = {}, onBack = {},
                choices = listOf(RouteChoice("Avoid tolls", true) { tolls++ }, RouteChoice("Avoid ferries", true) {}), onAddStop = { stop++ })
        }
        rule.onNodeWithText("Avoid tolls").assertIsOn().performClick()
        rule.onNodeWithText("Add stop").performClick()
        assertEquals(1 to 1, tolls to stop)
        rule.onNodeWithText("Avoid ferries").assertDoesNotExist()
        rule.onNodeWithText("Options").performClick()
        rule.onNodeWithText("Avoid ferries").assertIsDisplayed()
        assertNoGoButton()
    }

    @Test fun back_callsOnBack() {
        var back = 0
        setScreen(360, 800) {
            PreviewScreen(
                map = { m, _ -> Box(m) },
                preview = RoutingController.Preview(to = to, plan = null, planning = true),
                startError = null, onSelect = {}, onGo = {}, onBack = { back++ },
            )
        }
        rule.onNodeWithContentDescription("Back").performClick()
        assertTrue("Back should call onBack", back == 1)
    }
}
