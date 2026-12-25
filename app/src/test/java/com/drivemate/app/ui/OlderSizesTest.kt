package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.unit.dp
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

/** A check on the older screen tests: is a box of 800 by 360 in a window of the usual test size really that big? */
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class OlderSizesTest {
    @get:Rule val rule = createComposeRule()

    @Test fun a_box_wider_than_the_window() = score("Older tests: 800 by 360 is drawn at 800 by 360", known = "the window is narrower and cuts it: ScreenLayoutTest, PreviewLayoutTest and the drive tests with no qualifiers of their own") {
        rule.setContent { Box(Modifier.size(800.dp, 360.dp).testTag("box")) }
        val b = rule.onNodeWithTag("box").fetchSemanticsNode().size
        assertEquals("800 x 360", "${(b.width / rule.density.density).toInt()} x ${(b.height / rule.density.density).toInt()}")
    }
}
