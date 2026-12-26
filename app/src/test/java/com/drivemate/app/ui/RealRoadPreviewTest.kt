package com.drivemate.app.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeUp
import com.drivemate.app.online.TrafficResult
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Planner
import com.drivemate.app.engine.RoutingCore
import com.drivemate.app.engine.WayDetails
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.theme.DriveMateTheme
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * The route preview with a real route planned on real roads (Wells, Somerset; OpenStreetMap data, see
 * src/test/resources/roads/README.md). Route cards, the choice of route and Go are checked at three sizes.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = BIG_WINDOW)
class RealRoadPreviewTest {
    @get:Rule val rule = createComposeRule()

    private lateinit var core: RoutingCore
    private lateinit var ways: WayDetails
    private lateinit var planner: Planner

    private val to = SavedPlace("Wells Station", "Wells", 51.2180, -2.6330)

    private fun road(name: String): String =
        requireNotNull(javaClass.classLoader!!.getResource("roads/$name")) { "missing test road data: $name" }.path

    @Before fun plan() {
        core = RoutingCore.open(road("wells.dmcore"))
        ways = WayDetails.open(road("wells.dmcore.ways"))
        planner = Planner.plan(core, ways, 51.2091, -2.6461, to.lat, to.lon, Double.NaN, 0)
    }

    @After fun close() {
        planner.close()
        ways.close()
        core.close()
    }

    private var picked by mutableStateOf(0)
    private var stop by mutableStateOf<SavedPlace?>(null)
    private var tolls by mutableStateOf(false)
    private var room = Triple(0f, 0f, 0f)

    private fun setScreen(w: Int, h: Int, onGo: () -> Unit, theme: ThemeChoice = ThemeChoice.Day, black: Boolean = false, sunny: Boolean = false, moved: Boolean = false, map: String = "", shot: String = "",
        traffic: Map<Int, TrafficResult> = emptyMap(), plan: Planner = planner, onSelect: (Int) -> Unit = { picked = it }) {
        rule.setContent {
            DriveMateTheme(theme, black = black, sunny = sunny) {
                Box(Modifier.size(w.dp, h.dp)) {
                    PreviewScreen(
                        map = { m, _ ->
                            val f = System.getenv("DM_SHOTS")?.let { File(it, "$map.png") }?.takeIf { map.isNotEmpty() && it.exists() }
                            Box(m) { if (f != null) Image(BitmapFactory.decodeFile(f.path).asImageBitmap(), null, m, contentScale = ContentScale.FillBounds) }
                        },
                        preview = RoutingController.Preview(to = to, plan = plan, selected = picked, planning = false, stops = listOfNotNull(stop), traffic = traffic),
                        startError = null,
                        onSelect = onSelect,
                        onGo = onGo,
                        onBack = {},
                        onRoom = { a, b, l -> room = Triple(a, b, l) }, moved = moved,
                        // A flat map of Wells: north up, 5 km across.
                        placeOf = { p -> FloatArray(p.size) { i -> ((if (i % 2 == 0) (p[i + 1] + 2.675) / 0.075 * w else (51.232 - p[i - 1]) / 0.047 * (h * 0.5)) * rule.density.density).toFloat() } },
                        turns = { plan.steps(picked, core, ways, 0) },
                        choices = listOf(RouteChoice("Avoid tolls", tolls) { tolls = !tolls }, RouteChoice("Avoid motorways", false) {}, RouteChoice("Avoid ferries", false) {}, RouteChoice("Keep out of paid zones", false) {}),
                        onAddStop = { stop = SavedPlace("Costa Drive Thru", "Wells", 51.21, -2.64) }, onStops = { stop = it.firstOrNull() },
                    )
                }
            }
        }
    }

    @Test fun realRoute_hasOptions_andGo() {
        assertTrue("the planner should return at least one route", planner.options.isNotEmpty())
        assertTrue("the first route should be a real length", planner.options[0].metres > 500.0)
        setScreen(360, 800, onGo = { go++ })
        rule.onNodeWithText("GO").assertIsDisplayed().performClick()
        assertEquals(1, go)
        rule.assertNoSidewaysOverflow("real route preview 360x800")
    }

    @Test fun realRoute_landscape() { setScreen(800, 360, onGo = {}); rule.onNodeWithText("GO").assertIsDisplayed(); rule.assertNoSidewaysOverflow("real route preview 800x360") }

    @Test fun realRoute_wide() { setScreen(1280, 480, onGo = {}); rule.onNodeWithText("GO").assertIsDisplayed(); rule.assertNoSidewaysOverflow("real route preview 1280x480") }

    private fun keep(shot: String) {
        rule.waitForIdle()
        val dir = System.getenv("DM_SHOTS") ?: return
        File(dir, "screen-$shot.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }
    private fun fits(label: String) {
        rule.assertNoSidewaysOverflow(label)
        rule.badButtons(scrolls = true).let { assertTrue("$label: $it", it.isEmpty()) }
    }

    @Test @Config(qualifiers = "w412dp-h915dp-420dpi") fun pills_and_turns() {
        setScreen(412, 915, onGo = {}, map = "m-day")
        fits("412x915")
        keep("preview-d")
        assertTrue("the routes get at least 40% of the height: $room", 1 - room.first - room.second > 0.4f && room.third == 0f)
        rule.onNodeWithText("Avoid tolls").assertIsOff().performClick().assertIsOn()
        rule.onNodeWithText("Add stop").performClick()
        rule.onNodeWithText("Costa Drive Thru").assertIsDisplayed()
        rule.onNodeWithText("Add stop").assertIsDisplayed()
        rule.onNodeWithContentDescription("Remove the stop Costa Drive Thru").performClick()
        rule.onNodeWithText("Add stop").assertIsDisplayed()
        rule.onNodeWithContentDescription("Route options").performClick()
        rule.onNodeWithText("Keep out of paid zones").performScrollTo().assertIsDisplayed()
        fits("options"); keep("preview-options")
        rule.onNodeWithText("Options").performClick()
        val before = room
        rule.onNodeWithText("Arrive").performTouchInput { swipeUp(startY = centerY, endY = centerY - 500f) }
        rule.waitUntil(5000) { rule.onAllNodesWithText("Every turn").fetchSemanticsNodes().isNotEmpty() && rule.onAllNodesWithText("Reading the route…").fetchSemanticsNodes().isEmpty() }
        val steps = planner.steps(0, core, ways, 0)
        assertTrue("real turns", steps.size > 2)
        rule.onAllNodesWithText(steps.last().text)[0].performScrollTo().assertIsDisplayed()
        rule.onNodeWithText("GO").assertIsDisplayed()
        assertEquals("the map stays as it was", before, room)
        fits("turns"); keep("preview-turns")
        rule.onNodeWithContentDescription("Hide the turns").performClick()
        rule.onNodeWithText("Every turn").assertDoesNotExist()
    }

    @Test @Config(qualifiers = "w412dp-h915dp-420dpi") fun night() { setScreen(412, 915, onGo = {}, theme = ThemeChoice.Night, map = "m-night", moved = true); fits("night"); keep("preview-n"); rule.onNodeWithContentDescription("Whole route").assertIsDisplayed() }
    @Test @Config(qualifiers = "w412dp-h915dp-420dpi") fun black() { setScreen(412, 915, onGo = {}, theme = ThemeChoice.Night, black = true, map = "m-black"); fits("black"); keep("preview-b") }
    @Test @Config(qualifiers = "w412dp-h915dp-420dpi") fun sun() { setScreen(412, 915, onGo = {}, sunny = true, map = "m-sun"); fits("sun"); keep("preview-s") }
    @Test @Config(qualifiers = "w360dp-h640dp-320dpi") fun small() { setScreen(360, 640, onGo = {}); fits("360x640"); keep("preview-small") }
    @Test @Config(qualifiers = "w412dp-h915dp-420dpi", fontScale = 2f) fun largest_text() { setScreen(412, 915, onGo = {}); fits("2x"); keep("preview-t"); rule.onNodeWithText("GO").assertIsDisplayed() }
    @Test @Config(qualifiers = "w800dp-h360dp-320dpi") fun sideways() { setScreen(800, 360, onGo = {}, map = "m-day"); fits("sideways"); keep("preview-l"); assertTrue("$room", room.second == 0f && room.third in 0.3f..0.5f) }

    /** Another way is a bubble on the map, and in the list when the sheet is pulled up. */
    @Test @Config(qualifiers = "w412dp-h915dp-420dpi") fun other_ways() {
        // Across Wells and beyond, where there is more than one way.
        val more = listOf(doubleArrayOf(51.2230, -2.6700, 51.2020, -2.6250), doubleArrayOf(51.2210, -2.6620, 51.2050, -2.6320), doubleArrayOf(51.2300, -2.6500, 51.2000, -2.6480)).firstNotNullOfOrNull { t ->
            runCatching { Planner.plan(core, ways, t[0], t[1], t[2], t[3], Double.NaN, 0) }.getOrNull()?.let { if (it.options.size > 1) it else { it.close(); null } }
        }
        org.junit.Assume.assumeTrue("these roads have only one way", more != null)
        setScreen(412, 915, onGo = {}, plan = more!!)
        rule.waitUntil(5000) { rule.onAllNodes(hasContentDescription("Another way", substring = true)).fetchSemanticsNodes().isNotEmpty() }
        keep("preview-ways")
        rule.onAllNodes(hasContentDescription("Another way", substring = true))[0].performClick()
        assertTrue("a tap picks it", picked > 0)
        rule.onNodeWithContentDescription("Show the turns and other ways").performClick()
        rule.onNodeWithText("Other ways").performScrollTo().assertIsDisplayed()
        more.close()
    }

    @Test fun words_for_another_way() {
        assertEquals("+2 min", differenceText(540.0, 420.0))
        assertEquals("-1 min", differenceText(360.0, 420.0))
        assertEquals("Same time", differenceText(430.0, 420.0))
        val a = Planner.Option(0, 5000.0, 900.0, 0.0, false, false, emptyList(), doubleArrayOf(51.0, -2.0, 51.0, -2.1), "", quietSeconds = 700.0)
        val b = a.copy(index = 1, seconds = 1000.0, quietSeconds = 800.0, points = doubleArrayOf(51.0, -2.0, 51.02, -2.05, 51.0, -2.1))
        // A live time is never set against a usual one.
        assertEquals(mapOf(0 to 900.0, 1 to 1000.0), times(listOf(a, b), mapOf(0 to TrafficResult(600.0, 540.0, 60.0, DoubleArray(0), IntArray(0), IntArray(0), IntArray(0)))))
        assertEquals(51.02, apartAt(b.points, listOf(a.points))!![0], 0.0)
        assertEquals(null, apartAt(a.points, listOf(a.points)))
    }

    private var go = 0
}
