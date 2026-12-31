package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.unit.dp
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** The screen tests that draw in a box of their own: is it really as big as they say? */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = BIG_WINDOW)
class OlderSizesTest {
    @get:Rule val rule = createComposeRule()

    @Test fun a_box_in_its_window() = score("Screen tests: each size is drawn at that size") {
        var size by mutableStateOf(SCREEN_SIZES[0])
        rule.setContent { Box(Modifier.size(size.first.dp, size.second.dp).testTag("box")) }
        for (s in SCREEN_SIZES) {
            size = s
            rule.waitForIdle()
            val b = rule.onNodeWithTag("box").fetchSemanticsNode().size
            assertEquals("${s.first} x ${s.second}", "${(b.width / rule.density.density).toInt()} x ${(b.height / rule.density.density).toInt()}")
        }
    }
}
