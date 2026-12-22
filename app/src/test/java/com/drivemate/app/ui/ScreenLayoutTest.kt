package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Text
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.Settings
import com.drivemate.app.ui.theme.DriveMateTheme
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * Screen checks on the JVM (Robolectric, no emulator). Each screen is drawn at three sizes: a phone in
 * portrait, a phone in landscape, and a wide strip like a car head unit. Every text must sit inside the
 * screen (no sideways overflow), and the controls must respond.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class ScreenLayoutTest {
    @get:Rule val rule = createComposeRule()

    private val sizes = listOf(360 to 800, 800 to 360, 1280 to 480)

    /** Every text node must lie inside the root's width (with 1 px of slack). */
    private fun assertNoSidewaysOverflow(label: String) {
        val root = rule.onRoot().fetchSemanticsNode().boundsInRoot
        val texts = rule.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsProperties.Text)).fetchSemanticsNodes()
        for (node: SemanticsNode in texts) {
            val b = node.boundsInRoot
            val text = node.config.getOrNull(SemanticsProperties.Text)?.joinToString { it.text } ?: ""
            assertTrue("$label: \"$text\" runs past the screen (${b.left}..${b.right} of ${root.right})",
                b.left >= root.left - 1f && b.right <= root.right + 1f)
        }
    }

    private fun setScreen(w: Int, h: Int, content: @androidx.compose.runtime.Composable () -> Unit) {
        rule.setContent {
            DriveMateTheme {
                Box(Modifier.size(w.dp, h.dp)) { content() }
            }
        }
    }

    // --- Settings ---

    @Test fun settings_portrait() = settingsAt(0)
    @Test fun settings_landscape() = settingsAt(1)
    @Test fun settings_wide() = settingsAt(2)

    private fun settingsAt(i: Int) {
        val (w, h) = sizes[i]
        var back = 0
        setScreen(w, h) {
            SettingsScreen(
                v = Settings.Values(),
                onChange = {},
                offlineCard = {},
                mapsCard = {},
                gpsCard = {},
                testTomTom = { "ok" },
                testHere = { "ok" },
                onBack = { back++ },
            )
        }
        rule.onNodeWithText("Settings").assertIsDisplayed()
        rule.onNodeWithContentDescription("Back").performClick()
        assertTrue("Back should call onBack", back == 1)
        assertNoSidewaysOverflow("settings ${w}x$h")
    }

    // --- Home ---

    @Test fun home_portrait() = homeAt(0)
    @Test fun home_landscape() = homeAt(1)
    @Test fun home_wide() = homeAt(2)

    private fun homeAt(i: Int) {
        val (w, h) = sizes[i]
        var allowed = 0
        setScreen(w, h) {
            HomeScreen(
                map = { Box(it.fillMaxSize()) },
                home = null,
                work = null,
                estimate = null,
                hasLocation = false,
                dataReady = true,
                offlineCard = {},
                whereLine = "",
                onAllowLocation = { allowed++ },
                onSearch = {},
                onSetHome = {},
                onSetWork = {},
                onGo = {},
                onSettings = {},
                onNearby = {},
                onZoom = {},
            )
        }
        rule.onNodeWithText("Allow location").assertIsDisplayed().performClick()
        assertTrue("Allow location should call onAllowLocation", allowed == 1)
        assertNoSidewaysOverflow("home ${w}x$h")
    }
}
