package com.drivemate.app.ui

import android.graphics.Bitmap
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.ComposeContentTestRule
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.text.TextLayoutResult
import java.io.File
import org.junit.Assert.assertTrue
import org.junit.rules.ExternalResource
import org.robolectric.RuntimeEnvironment

/** A phone as the driver holds and sets it. [w] and [h] are the whole window. */
enum class Look(val w: Int, val h: Int, val night: Boolean = false, val text: Float = 1f) {
    Day(412, 915), Night(412, 915, night = true), Small(360, 640), SmallNight(360, 640, night = true), Sideways(915, 412), SmallSideways(640, 360),
    LargeText(412, 915, text = 1.3f), LargestText(412, 915, text = 2f), SmallLargeText(360, 640, text = 1.3f), SidewaysLargeText(915, 412, text = 1.3f);

    /** The phone's own size and text size, set before the screen opens: a box bigger than the window would be cut to it. */
    fun phone() = object : ExternalResource() {
        override fun before() {
            RuntimeEnvironment.setQualifiers("w${w}dp-h${h}dp-${if (w > h) "land" else "port"}-420dpi")
            RuntimeEnvironment.setFontScale(text)
        }
    }
}

/** While looking for faults for the first time: write them all down, stop at none. */
private const val LOOKING = true

/**
 * One line of the score. A [known] fault must still be there: when it is mended the test says so, and its reason here goes.
 * Every line is printed, so a run gives the whole table.
 */
fun score(what: String, known: String? = null, check: () -> Unit) {
    val error = runCatching(check).exceptionOrNull()
    println("SCORE\t${if (error == null) "pass" else "FAULT"}\t$what\t${error?.message.orEmpty().replace('\n', ' ').take(600)}")
    if (LOOKING) return
    if (known == null) error?.let { throw AssertionError("$what: ${it.message}", it) }
    else assertTrue("$what works now: take its known fault away ($known)", error != null)
}

private fun SemanticsNode.words() = config.getOrNull(SemanticsProperties.Text)?.joinToString { it.text }
    ?: config.getOrNull(SemanticsProperties.ContentDescription)?.joinToString() ?: "?"

/** Texts that are not whole: ended with dots, cut by their own box, or partly outside what holds them. [scrolls]: what is below the edge can be scrolled to. */
fun ComposeContentTestRule.cutTexts(scrolls: Boolean = false): List<String> {
    val out = mutableListOf<String>()
    val nodes = onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult), useUnmergedTree = true).fetchSemanticsNodes()
    assertTrue("no text found, so nothing was checked", nodes.isNotEmpty())
    for (n in nodes) {
        val r = mutableListOf<TextLayoutResult>()
        n.config[SemanticsActions.GetTextLayoutResult].action?.invoke(r)
        val t = r.firstOrNull() ?: continue
        val seen = n.boundsInRoot
        when {
            (0 until t.lineCount).any(t::isLineEllipsized) -> out += "\"${n.words()}\" ends in dots"
            // Not hasVisualOverflow: the layout asked for here is as wide as the text was allowed to be, not as wide as it is, and always says yes.
            (0 until t.lineCount).any { t.getLineRight(it) - t.getLineLeft(it) > n.size.width + 2f } || t.didOverflowHeight || t.getLineBottom(t.lineCount - 1) > n.size.height + 2f -> out += "\"${n.words()}\" is cut by its box"
            !scrolls && (seen.width < n.size.width - 1.5f || seen.height < n.size.height - 1.5f) ->
                out += "\"${n.words()}\" is partly off the screen (${seen.width.toInt()} of ${n.size.width} wide, ${seen.height.toInt()} of ${n.size.height} high)"
        }
    }
    return out
}

/** Things to press that are under 48 dp, off the screen, or on top of one another. */
fun ComposeContentTestRule.badButtons(scrolls: Boolean = false): List<String> {
    val out = mutableListOf<String>()
    val dp = density.density
    val nodes = onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsActions.OnClick)).fetchSemanticsNodes()
    fun within(a: SemanticsNode, b: SemanticsNode): Boolean = generateSequence(a.parent) { it.parent }.any { it.id == b.id }
    for (n in nodes) {
        val touch = n.touchBoundsInRoot
        val seen = n.boundsInRoot
        if (seen.width == 0f && scrolls) continue
        if (touch.width / dp < 47.5f || touch.height / dp < 47.5f) out += "\"${n.words()}\" is ${(touch.width / dp).toInt()} by ${(touch.height / dp).toInt()} dp to press"
        if (!scrolls && (seen.width < n.size.width - 1.5f || seen.height < n.size.height - 1.5f)) out += "\"${n.words()}\" is partly off the screen"
        for (o in nodes) if (o.id > n.id && !within(o, n) && !within(n, o)) {
            val a = n.boundsInRoot
            val b = o.boundsInRoot
            if (Rect(a.left + 1, a.top + 1, a.right - 1, a.bottom - 1).overlaps(b)) out += "\"${n.words()}\" is over \"${o.words()}\""
        }
    }
    return out
}

/** Keeps a picture of the screen beside the test report. */
fun ComposeContentTestRule.picture(name: String) {
    runCatching {
        val dir = File("build/reports/tests/testDebugUnitTest/shots").apply { mkdirs() }
        File(dir, "$name.png").outputStream().use { onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }.onFailure { println("no picture $name: $it") }
}
