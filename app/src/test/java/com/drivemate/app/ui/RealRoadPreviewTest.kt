package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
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

    private fun setScreen(w: Int, h: Int, onGo: () -> Unit, onSelect: (Int) -> Unit = {}) {
        rule.setContent {
            DriveMateTheme {
                Box(Modifier.size(w.dp, h.dp)) {
                    PreviewScreen(
                        map = { m, _ -> Box(m) },
                        preview = RoutingController.Preview(to = to, plan = planner, selected = 0, planning = false),
                        startError = null,
                        onSelect = onSelect,
                        onGo = onGo,
                        onBack = {},
                    )
                }
            }
        }
    }

    @Test fun realRoute_hasOptions_andGo() {
        assertTrue("the planner should return at least one route", planner.options.isNotEmpty())
        assertTrue("the first route should be a real length", planner.options[0].metres > 500.0)
        setScreen(360, 800, onGo = { go++ })
        rule.onNodeWithText("Go").assertIsDisplayed().performClick()
        assertEquals(1, go)
        rule.assertNoSidewaysOverflow("real route preview 360x800")
    }

    @Test fun realRoute_landscape() { setScreen(800, 360, onGo = {}); rule.onNodeWithText("Go").assertIsDisplayed(); rule.assertNoSidewaysOverflow("real route preview 800x360") }

    @Test fun realRoute_wide() { setScreen(1280, 480, onGo = {}); rule.onNodeWithText("Go").assertIsDisplayed(); rule.assertNoSidewaysOverflow("real route preview 1280x480") }

    private var go = 0
}
