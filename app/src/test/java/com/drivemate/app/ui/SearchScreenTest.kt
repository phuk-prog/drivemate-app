package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasScrollToIndexAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollToIndex
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.text.TextLayoutResult
import androidx.compose.ui.unit.Density
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Search
import com.drivemate.app.online.OnlinePlace
import com.drivemate.app.ui.theme.Day
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.NightBlue
import com.drivemate.app.ui.theme.ThemeChoice
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

/** The search screen in use: typing, choosing, clearing, nothing found, no signal, house numbers and large text. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w360dp-h800dp")
class SearchScreenTest {
    @get:Rule val rule = createComposeRule()

    private var picked: SavedPlace? = null
    private var backs = 0
    private var theme by mutableStateOf(ThemeChoice.Day)
    private var fontScale by mutableStateOf(1f)

    private fun place(name: String, area: String = "", kind: Search.Kind = Search.Kind.Poi, lat: Double = 50.37, lon: Double = -4.14) =
        Search.Result(name, area, kind, lat, lon, 1200.0)

    private fun online(name: String, lat: Double = 50.371, lon: Double = -4.141) = OnlinePlace(name, "Plymouth", lat, lon, 900.0, source = "TomTom")

    private fun show(
        recents: List<SavedPlace> = emptyList(), title: String = "Where to?",
        online: ((String) -> List<OnlinePlace>)? = null, search: (String) -> List<Search.Result>,
    ) = rule.setContent {
        val d = LocalDensity.current
        CompositionLocalProvider(LocalDensity provides Density(d.density, fontScale)) {
            DriveMateTheme(theme) {
                Box(Modifier.fillMaxSize()) {
                    SearchScreen(title, recents, search, online, onBack = { backs++ }, onPick = { picked = it })
                }
            }
        }
    }

    private fun type(s: String) = rule.onNode(hasSetTextAction()).performTextReplacement(s)

    /** [s] anywhere on the screen but in the box being typed in. */
    private fun words(s: String) = hasText(s, substring = true) and !hasSetTextAction()
    private fun shown(s: String) = rule.onAllNodes(words(s), useUnmergedTree = true).fetchSemanticsNodes().isNotEmpty()

    /** The searches run off the main thread, which waitForIdle does not wait for. */
    private fun waitFor(s: String) = rule.waitUntil(5000) { shown(s) }
    private fun top(s: String) = rule.onNode(words(s), useUnmergedTree = true).fetchSemanticsNode().positionInRoot.y

    // --- Typing, choosing, clearing, going back, nothing found ---

    @Test fun clearing_brings_the_recent_places_back() {
        show(recents = listOf(SavedPlace("Mum's", "Yelverton", 50.49, -4.08))) { listOf(place("Drake Circus")) }
        rule.onNodeWithText("Mum's").assertIsDisplayed()
        type("drake")
        waitFor("Drake Circus")
        assertFalse(shown("Mum's"))
        rule.onNodeWithContentDescription("Clear").performClick()
        rule.waitForIdle()
        assertFalse("the old answer is still up", shown("Drake Circus"))
        rule.onNodeWithText("Mum's").assertIsDisplayed().performClick()
        assertEquals("Mum's", picked?.name)
    }

    @Test fun back_goes_back() {
        show { emptyList() }
        rule.onNodeWithContentDescription("Back").performClick()
        assertEquals(1, backs)
    }

    @Test fun nothing_found_is_said_only_after_looking() {
        val gate = CountDownLatch(1)
        val asked = CountDownLatch(1)
        show { asked.countDown(); gate.await(10, TimeUnit.SECONDS); emptyList() }
        type("zzzz")
        rule.waitUntil(5000) { asked.count == 0L }
        assertFalse("said before the search was done", shown("Nothing found"))
        gate.countDown()
        waitFor("Nothing found offline")
    }

    @Test fun nothing_found_is_said_with_a_house_number_too() {
        show { emptyList() }
        type("12 zzzz road")
        waitFor("Nothing found offline")
    }

    @Test fun a_new_search_starts_at_the_top_of_the_list() {
        show { q -> List(40) { place("$q place $it") } }
        type("ab")
        waitFor("ab place 0")
        rule.onNode(hasScrollToIndexAction()).performScrollToIndex(30)
        type("abc")
        waitFor("abc place")
        rule.waitForIdle()
        rule.onNodeWithText("abc place 0").assertIsDisplayed()
    }

    // --- Results stay up between key presses, and never go back to an older answer ---

    @Test fun results_stay_up_while_the_next_search_runs() {
        val gate = CountDownLatch(1)
        val asked = CountDownLatch(1)
        show { q -> if (q == "well") { asked.countDown(); gate.await(10, TimeUnit.SECONDS) }; listOf(place("Wells for $q")) }
        type("wel")
        waitFor("Wells for wel")
        type("well")
        rule.waitForIdle()
        assertTrue("the list went empty on a key press", shown("Wells for wel"))
        rule.waitUntil(5000) { asked.count == 0L }
        assertTrue("the list went empty while searching", shown("Wells for wel"))
        gate.countDown()
        rule.waitUntil(5000) { rule.onAllNodesWithText("Wells for well").fetchSemanticsNodes().isNotEmpty() }
    }

    @Test fun a_late_answer_to_an_old_search_is_dropped() {
        val gate = CountDownLatch(1)
        val asked = CountDownLatch(1)
        val answered = CountDownLatch(1)
        show { q ->
            if (q == "old") { asked.countDown(); gate.await(10, TimeUnit.SECONDS); answered.countDown() }
            listOf(place("Place $q"))
        }
        type("old")
        rule.waitUntil(5000) { asked.count == 0L }
        type("newer")
        waitFor("Place newer")
        gate.countDown()
        assertTrue(answered.await(5, TimeUnit.SECONDS))
        settle()
        assertFalse("the old answer came back", shown("Place old"))
        assertTrue(shown("Place newer"))
    }

    @Test fun a_late_online_answer_to_an_old_search_is_dropped() {
        val gate = CountDownLatch(1)
        val asked = CountDownLatch(1)
        show(online = { q ->
            if (q == "old") { asked.countDown(); gate.await(10, TimeUnit.SECONDS) }
            listOf(online("Online $q"))
        }) { q -> listOf(place("Place $q")) }
        type("old")
        rule.waitUntil(5000) { asked.count == 0L }
        type("newer")
        waitFor("Online newer")
        gate.countDown()
        settle()
        assertFalse("the old online answer came back", shown("Online old"))
        assertTrue(shown("Online newer"))
    }

    /** Time for something still running to do harm. */
    private fun settle() {
        repeat(5) { Thread.sleep(50); rule.mainClock.advanceTimeBy(200); rule.waitForIdle() }
    }

    // --- No signal ---

    @Test fun an_online_search_that_throws_leaves_the_offline_results() {
        val asked = CountDownLatch(1)
        show(online = { asked.countDown(); throw java.io.IOException("no signal") }) { listOf(place("Drake Circus")) }
        type("drake")
        waitFor("Drake Circus")
        rule.waitUntil(5000) { asked.count == 0L }
        settle()
        rule.onNodeWithText("Drake Circus").assertIsDisplayed().performClick()
        assertEquals("Drake Circus", picked?.name)
    }

    @Test fun an_online_search_that_hangs_leaves_the_offline_results() {
        val gate = CountDownLatch(1)
        val asked = CountDownLatch(1)
        show(online = { asked.countDown(); gate.await(20, TimeUnit.SECONDS); emptyList() }) { q -> listOf(place("Offline $q")) }
        type("drake")
        waitFor("Offline drake")
        rule.waitUntil(5000) { asked.count == 0L }
        rule.onNodeWithText("Offline drake").assertIsDisplayed()
        // The next search does not wait for the one that hangs.
        type("drake c")
        waitFor("Offline drake c")
        gate.countDown()
    }

    // --- House numbers ---

    private val street = place("South Milton Street", "Plymouth", Search.Kind.Street)
    private val typed = "12 South Milton Street Plymouth"

    @Test fun the_exact_house_comes_first() {
        val house = place("12 South Milton Street", "Plymouth", Search.Kind.Address, 50.3712, -4.1201)
        val next = place("120 South Milton Street", "Plymouth", Search.Kind.Address, 50.3722, -4.1211)
        show { q -> if (q.startsWith("12")) listOf(street, next, house) else listOf(street) }
        type(typed)
        waitFor("120 South Milton Street")
        rule.waitForIdle()
        assertTrue("the house is not first", top("12 South Milton Street") < top("Street only"))
        assertTrue("the house is not first", top("12 South Milton Street") < top("120 South Milton Street"))
        assertFalse(shown("only the street"))
        rule.onNodeWithText("12 South Milton Street").performClick()
        assertEquals(50.3712, picked!!.lat, 1e-9)
    }

    @Test fun only_the_street_found_is_said_plainly() {
        show { listOf(street) }
        type(typed)
        waitFor("Number 12 not found, only the street")
        assertTrue(shown("Street only · Plymouth"))
    }

    @Test fun a_house_found_only_online_comes_first() {
        show(online = { listOf(online("12 South Milton Street")) }) { listOf(street) }
        type(typed)
        waitFor("12 South Milton Street")
        rule.waitForIdle()
        assertTrue(top("12 South Milton Street") < top("Street only"))
        assertFalse(shown("only the street"))
    }

    @Test fun a_house_used_before_is_not_listed_twice() {
        val house = place("12 South Milton Street", "Plymouth", Search.Kind.Address, 50.3712, -4.1201)
        show(recents = listOf(SavedPlace(house.name, house.area, house.lat, house.lon))) { listOf(house, street) }
        type("12 South Milton")
        waitFor("Street only")
        assertEquals(1, rule.onAllNodesWithText("12 South Milton Street").fetchSemanticsNodes().size)
    }

    @Test fun a_name_that_starts_with_a_number_is_not_called_a_street() {
        show { listOf(place("5 Guys", "Plymouth")) }
        type("5 guys")
        waitFor("5 Guys")
        assertFalse(shown("not found"))
    }

    @Test fun house_numbers_match_whole() {
        assertTrue(isHouse("12 High Street", "12"))
        assertTrue(isHouse("12A High Street", "12a"))
        assertTrue(isHouse("12, High Street", "12"))
        assertFalse(isHouse("120 High Street", "12"))
        assertFalse(isHouse("12a High Street", "12"))
        assertFalse(isHouse("High Street", "12"))
    }

    // --- Every size, day and night, up to twice the text size: nothing cut off ---

    @Test @Config(qualifiers = "w320dp-h568dp") fun nothing_cut_off_small_phone() = nothingCutOff()
    @Test @Config(qualifiers = "w568dp-h320dp") fun nothing_cut_off_small_phone_sideways() = nothingCutOff()
    @Test @Config(qualifiers = "w360dp-h800dp") fun nothing_cut_off_portrait() = nothingCutOff()
    @Test @Config(qualifiers = "w800dp-h360dp") fun nothing_cut_off_landscape() = nothingCutOff()

    private fun nothingCutOff() {
        show(
            recents = listOf(SavedPlace("Derriford Hospital Main Entrance", "Derriford, Plymouth", 50.41, -4.11)),
            title = "Search for your home",
        ) { q ->
            when {
                q.startsWith("zz") -> emptyList()
                else -> listOf(street, place("Plymouth Railway Station", "Railway station · Plymouth"))
            }
        }
        for (t in listOf(ThemeChoice.Day, ThemeChoice.Night)) for (f in listOf(1f, 1.3f, 1.5f, 2f)) {
            rule.runOnIdle { theme = t; fontScale = f }
            type("")
            waitFor("Derriford Hospital")
            allTextWhole("recents, $t, text x$f")
            type("12 south milton")
            waitFor("Number 12")
            allTextWhole("results, $t, text x$f")
            type("zzz")
            waitFor("Nothing found")
            allTextWhole("nothing found, $t, text x$f")
        }
        assertEquals("", cut.joinToString("\n"))
    }

    private val cut = mutableListOf<String>()

    private fun allTextWhole(label: String) {
        rule.waitForIdle()
        rule.assertNoSidewaysOverflow(label)
        val nodes = rule.onAllNodes(
            // Not the box being typed in: long text there slides sideways, as it should.
            SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult) and !hasSetTextAction(), useUnmergedTree = true,
        ).fetchSemanticsNodes()
        assertTrue("$label: no text to check", nodes.isNotEmpty())
        rule.runOnUiThread {
            for (n in nodes) {
                val out = mutableListOf<TextLayoutResult>()
                n.config.getOrNull(SemanticsActions.GetTextLayoutResult)?.action?.invoke(out)
                // Not hasVisualOverflow: it also counts empty room beside a short line. This looks at the words themselves.
                for (r in out) {
                    val widest = (0 until r.lineCount).maxOfOrNull { r.getLineRight(it) - r.getLineLeft(it) } ?: 0f
                    if (r.multiParagraph.didExceedMaxLines || (0 until r.lineCount).any(r::isLineEllipsized) ||
                        widest > r.size.width + 1f || r.multiParagraph.height > r.size.height + 1f)
                        cut += "$label: \"${r.layoutInput.text}\" is cut off (${r.lineCount} lines, $widest x ${r.multiParagraph.height} in ${r.size})"
                }
            }
        }
    }

    @Test fun words_can_be_read_by_day_and_night() {
        fun contrast(a: Color, b: Color): Float {
            val (hi, lo) = listOf(a.luminance(), b.luminance()).sortedDescending()
            return (hi + 0.05f) / (lo + 0.05f)
        }
        for (c in listOf(Day, NightBlue)) for (words in listOf(c.text, c.textMuted)) for (behind in listOf(c.ground, c.surface))
            assertTrue("$words on $behind", contrast(words, behind) >= 4.5f)
    }
}
