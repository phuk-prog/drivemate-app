package com.drivemate.app.ui

import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.junit4.ComposeContentTestRule
import androidx.compose.ui.test.onRoot
import org.junit.Assert.assertTrue

/** Phone portrait, phone landscape, and a wide strip like a car head unit (width x height, dp). */
val SCREEN_SIZES = listOf(360 to 800, 800 to 360, 1280 to 480)

/** A window that holds every one of [SCREEN_SIZES] whole; in a smaller one a box would be cut to it. */
const val BIG_WINDOW = "w1280dp-h1280dp-160dpi"

/** Every text node must lie inside the root's width (1 px of slack): no sideways overflow. */
fun ComposeContentTestRule.assertNoSidewaysOverflow(label: String) {
    val root = onRoot().fetchSemanticsNode().boundsInRoot
    val texts = onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsProperties.Text)).fetchSemanticsNodes()
    assertTrue("$label: no text found, so nothing was checked", texts.isNotEmpty())
    for (node: SemanticsNode in texts) {
        val b = node.boundsInRoot
        val text = node.config.getOrNull(SemanticsProperties.Text)?.joinToString { it.text } ?: ""
        assertTrue("$label: \"$text\" runs past the screen (${b.left}..${b.right} of ${root.right})",
            b.left >= root.left - 1f && b.right <= root.right + 1f)
    }
}

/** Where a test leaves a picture, to be looked at: DM_SHOTS, or build/shots. */
internal fun shot(name: String) = java.io.File(System.getenv("DM_SHOTS") ?: "build/shots", name).also { it.parentFile?.mkdirs() }
