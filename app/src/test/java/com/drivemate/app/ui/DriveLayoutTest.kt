package com.drivemate.app.ui

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.test.DeviceConfigurationOverride
import androidx.compose.ui.test.WindowInsets
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeUp
import com.drivemate.app.ui.theme.Brand
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver
import com.drivemate.app.map.RouteMarkers
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import org.json.JSONArray
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * The driving screen on the JVM, without the map engine: nothing may cover the turn panel, the text must fit,
 * and the buttons must do what they say. With DM_SHOTS set to a folder of dm_map_snapshot pictures, each
 * screen is also drawn over the real map and saved there, to check the design by eye.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class DriveLayoutTest {
    @get:Rule val rule = createComposeRule()

    private fun step(type: Maneuver, turn: Double, road: String, ref: String = "", text: String = road, exit: Int = 0,
        lanes: List<String> = emptyList(), use: List<Boolean> = emptyList(), branches: List<Double> = emptyList()) =
        Navigation.Step(type, exit, road, ref, if (ref.isEmpty()) Navigation.RefStyle.None else Navigation.RefStyle.Primary,
            "", text, lanes, use, turn, 1000.0, ringArmsDeg = if (exit > 0) listOf(282.0, 20.0, 95.0) else emptyList(),
            ringExitDeg = if (exit > 0) 282.0 else -1.0, branches = branches)

    private val state = Navigation.State(
        active = true, stepIndex = 1, toStepM = 137.0, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 30,
        remainingM = 660.0, remainingS = 120.0, offRoute = false, rerouted = false, arrived = false, roadName = "Stockport Road",
        roadRef = "A560", roadRefStyle = Navigation.RefStyle.Primary, say = emptyList(), snappedLat = 53.4, snappedLon = -2.2,
        alongM = 863.0, onRoute = true,
    )
    private val depart = step(Maneuver.Depart, 0.0, "", text = "Head west")
    private val carrs = step(Maneuver.Roundabout, -70.0, "Carrs Road", exit = 1,
        lanes = listOf("through", "through", "through"), use = listOf(true, false, false))
    private val margarets = step(Maneuver.Right, 90.0, "St Margarets Road")

    private var ended = 0
    private var muted = 0
    private var followed = 0
    private val answers = mutableListOf<Boolean>()

    private fun show(ui: DriveController.Ui, w: Int = 412, h: Int = 915, night: Boolean = false, shot: String = "", out: String = shot, black: Boolean = false, sunny: Boolean = false) {
        rule.setContent {
            DriveMateTheme(if (night) ThemeChoice.Night else ThemeChoice.Day, black = black, sunny = sunny) {
                Box(Modifier.size(w.dp, h.dp)) {
                    DriveLayout(ui, "2 Mill Street", 0L, { ended++ }, true, { muted++ }, null, { emptyList() }, { null },
                        follow = { followed++ }, showRoute = {}, onFaster = { answers += it }) { mapPicture(shot, night)?.let { Image(it.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.FillBounds) } }
                }
            }
        }
        rule.waitForIdle()
        val dir = System.getenv("DM_SHOTS") ?: return
        if (out.isEmpty()) return
        File(dir, "screen-$out.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    /** The engine's picture of the road with the app's own road icons on it, or null when there is none. */
    private fun mapPicture(name: String, night: Boolean): Bitmap? {
        val f = File(System.getenv("DM_SHOTS") ?: return null, "$name.png").takeIf { name.isNotEmpty() && it.exists() } ?: return null
        val b = BitmapFactory.decodeFile(f.path).copy(Bitmap.Config.ARGB_8888, true)
        val marks = JSONArray(File("${f.path}.labels.json").readText())
        for (i in 0 until marks.length()) marks.getJSONObject(i).let {
            if (it.getInt("kind") >= RouteMarkers.CAMERA) RouteMarkers.draw(Canvas(b), RouteMarkers.Brush(), it.getInt("kind"), it.getString("text"),
                it.getDouble("x").toFloat(), it.getDouble("y").toFloat(), it.getDouble("size").toFloat(), (it.getDouble("alpha") * 255).toInt(), night)
        }
        return b
    }

    private fun bounds(description: String) = rule.onNodeWithContentDescription(description).fetchSemanticsNode().boundsInRoot

    private fun check(label: String) {
        rule.assertNoSidewaysOverflow(label)
        val distance = rule.onNodeWithText("150 yds").fetchSemanticsNode().boundsInRoot
        for (d in listOf("Compass", "Mute", "Overview", "End drive", "Add a stop"))
            assertFalse("$label: $d covers the distance", bounds(d).overlaps(distance))
        for (d in listOf("Compass", "Mute", "Overview"))
            assertFalse("$label: $d is under the trip bar", bounds(d).overlaps(bounds("End drive")))
    }

    private val approach = DriveController.Ui(state = state.copy(nextCameraM = 300.0, camerasAhead = 1), steps = listOf(depart, carrs),
        speedMph = 23, headingDeg = 231.0)

    @Test fun portrait_day() { show(approach, shot = "carrs-d"); check("day") }
    @Test fun portrait_night() { show(approach, night = true, shot = "carrs-n"); check("night") }
    @Test fun small_phone() { show(approach, 360, 640); check("360x640") }
    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun landscape() { show(approach, 800, 360, shot = "land"); check("800x360") }
    @Test @Config(qualifiers = "w1280dp-h480dp-160dpi") fun wide() { show(approach, 1280, 480); check("1280x480") }

    private val crash = approach.copy(state = state.copy(trouble = "Queue: breakdown", troubleInM = 1500.0, troubleDelayS = 700.0), trafficDelayS = 700.0)

    @Test fun trouble_ahead_day() { show(crash, shot = "traffic-d"); check("trouble"); rule.onNodeWithText("Queue: breakdown").assertIsDisplayed() }
    @Test fun location_turned_off() { show(approach.copy(gpsOff = true)); check("location off"); rule.onNodeWithText("Location is off: turn it on to keep your place").assertIsDisplayed() }
    @Test fun location_not_allowed() { show(approach.copy(gpsDenied = true), 360, 640, night = true); check("not allowed"); rule.onNodeWithText("Location permission is off: allow it in Settings").assertIsDisplayed() }
    @Test fun signal_lost() { show(approach.copy(gpsLost = true), 360, 640); check("signal lost"); rule.onNodeWithText("No GPS signal: estimating your position").assertIsDisplayed() }
    // One message, the one to act on: no signal is what location switched off looks like as well.
    @Test fun location_off_comes_before_no_signal() { show(approach.copy(gpsOff = true, gpsLost = true)); assertFalse(words().any { it.startsWith("No GPS signal") }) }
    @Test fun trouble_ahead_night() { show(crash, night = true, shot = "traffic-n"); check("trouble at night") }
    @Test fun trouble_ahead_small_phone() { show(crash, 360, 640); check("trouble 360x640"); rule.onNodeWithContentDescription("Trouble ahead").assertIsDisplayed() }
    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun trouble_ahead_landscape() { show(crash, 800, 360); check("trouble 800x360") }
    @Test fun road_closed() {
        show(approach.copy(state = state.copy(trouble = "Road closed", troubleInM = 700.0, roadClosed = true)), shot = "traffic-d", out = "closed")
        rule.onNodeWithText("Road closed").assertIsDisplayed()
    }

    @Test fun trouble_close_by_comes_before_a_camera_and_far_off_after_it() {
        val s = state.copy(nextCameraM = 300.0, camerasAhead = 1, trouble = "Crash", troubleInM = 2000.0, troubleDelayS = 290.0)
        assertEquals("", warningFor(s)!!.trouble)
        assertEquals("Crash", warningFor(s.copy(troubleInM = 700.0))!!.trouble)
        assertEquals("1.2 mi · +5 min", warningFor(s.copy(camerasAhead = 0))!!.text)
    }

    private val faster = approach.copy(faster = DriveController.FasterWay(500.0, false, Long.MAX_VALUE))

    @Test fun a_faster_way_is_offered_with_two_big_buttons() {
        show(faster, shot = "traffic-d", out = "faster"); check("faster way")
        rule.onNodeWithText("Saves about 8 min").assertIsDisplayed()
        rule.onNodeWithText("Take it").performClick()
        rule.onNodeWithText("Stay").performClick()
        assertEquals(listOf(true, false), answers)
    }
    @Test fun a_way_round_a_closed_road() {
        show(faster.copy(faster = DriveController.FasterWay(null, true, Long.MAX_VALUE)), 360, 640); check("way round 360x640")
        rule.onNodeWithText("Road closed ahead").assertIsDisplayed()
        rule.onNodeWithText("Take it").assertIsDisplayed()
    }

    /** Every word on the screen, and every picture's description. */
    private fun words(): List<String> {
        val out = mutableListOf<String>()
        fun walk(n: androidx.compose.ui.semantics.SemanticsNode) {
            n.config.getOrNull(androidx.compose.ui.semantics.SemanticsProperties.Text)?.forEach { out += it.text }
            n.children.forEach(::walk)
        }
        walk(rule.onRoot(useUnmergedTree = true).fetchSemanticsNode())
        return out.filter { it.isNotBlank() }
    }

    /** The lanes are in the strip under the turn, which stays: nothing is said twice, and the way to go is on the card as well. */
    private fun lanesAreUnderTheTurn(label: String, turn: String) {
        val w = words()
        assertEquals("$label: something is on the screen twice: $w", w.size, w.toSet().size)
        rule.onNodeWithContentDescription("Lanes").assertIsDisplayed()
        val distance = listOf(" yds", " mi").flatMap { rule.onAllNodesWithText(it, substring = true).fetchSemanticsNodes() }.minOf { it.boundsInRoot.bottom }
        assertTrue("$label: the lanes are under the distance", bounds("Lanes").top >= distance)
        if (turn.isNotEmpty()) rule.onNodeWithContentDescription(turn).assertIsDisplayed()
    }

    private val park = step(Maneuver.Right, 90.0, "Park Lane", "A6", text = "Turn right onto Park Lane",
        lanes = listOf("left;through", "through", "through;right", "right"), use = listOf(false, false, true, true))
        .copy(laneFollow = listOf("", "", "right", "right"), laneBest = listOf(false, false, false, true))

    @Test fun lanes_on_a_two_way_road() {
        show(approach.copy(steps = listOf(depart, park)), shot = "carrs-d", out = "lanes"); check("lanes")
        lanesAreUnderTheTurn("lanes", park.text)
        rule.onNodeWithText("Park Lane").assertIsDisplayed()
        val lanes = rule.onNodeWithContentDescription("Lanes").fetchSemanticsNode().size.height / rule.density.density
        assertTrue("the lanes are big: $lanes dp", lanes >= 60)
    }
    @Test fun a_bus_lane_is_marked_as_one() {
        val bus = park.copy(laneArrows = listOf("bus", "through", "right"), laneUse = listOf(false, false, true), laneFollow = listOf("", "", "right"), laneBest = emptyList())
        show(approach.copy(steps = listOf(depart, bus)), shot = "carrs-d", out = "lanes-bus")
        rule.onNodeWithText("BUS").assertIsDisplayed()
    }
    @Test fun lanes_at_night() { show(approach.copy(steps = listOf(depart, park)), night = true, shot = "carrs-n", out = "lanes-n"); lanesAreUnderTheTurn("night", park.text) }
    @Test fun lanes_small_phone() { show(approach.copy(steps = listOf(depart, park)), 360, 640, out = "lanes-s"); check("lanes 360x640"); lanesAreUnderTheTurn("360x640", park.text) }
    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun lanes_landscape() { show(approach.copy(steps = listOf(depart, park)), 800, 360, shot = "land", out = "lanes-l"); check("lanes 800x360"); lanesAreUnderTheTurn("800x360", park.text) }

    @Test fun lanes_at_a_roundabout_keep_the_exit_number() {
        show(approach.copy(steps = listOf(depart, carrs)), shot = "carrs-d", out = "lanes-ring")
        lanesAreUnderTheTurn("roundabout", "")
        rule.onNodeWithText("1").assertIsDisplayed()
    }

    @Test fun bare_lanes_do_not_show_the_way_the_turn_above_them_does() {
        // Two lanes with no arrows lead to a fork's right arm.
        val keep = step(Maneuver.KeepRight, 9.0, "", "M6", text = "Keep right to stay on the M6", lanes = listOf("slight_left", "none", "none"), use = listOf(false, true, true))
            .copy(laneFollow = listOf("", "none", "none"))
        show(approach.copy(steps = listOf(depart, keep)))
        lanesAreUnderTheTurn("fork", "")
        rule.onNodeWithContentDescription(keep.text).assertIsDisplayed()
    }

    @Test fun eight_lanes_fit_a_small_phone() {
        val wide = step(Maneuver.Right, 90.0, "Park Lane", lanes = List(8) { if (it < 6) "through" else "right" }, use = List(8) { it > 5 })
        show(approach.copy(steps = listOf(depart, wide)), 360, 640)
        val row = rule.onNodeWithContentDescription("Lanes").fetchSemanticsNode()
        assertTrue("the outside lane is on the screen", row.boundsInRoot.right <= rule.onRoot().fetchSemanticsNode().boundsInRoot.right)
        check("eight lanes")
    }

    private val gladville = step(Maneuver.Left, -90.0, "Gladville Drive")
    private fun lanesAndThen(turn: Navigation.Step, w: Int, h: Int, out: String, night: Boolean = false, black: Boolean = false) =
        show(approach.copy(steps = listOf(depart, turn, gladville), state = state.copy(thenIndex = 2, thenGapM = 100.0)), w, h, night, shot = if (night) "carrs-n" else "carrs-d", out = out, black = black)

    @Test fun then_on_the_left_and_the_lanes_on_the_right() {
        lanesAndThen(park, 412, 915, "then-lanes"); check("then and lanes")
        val then = rule.onNodeWithText("Then").fetchSemanticsNode().boundsInRoot
        val lanes = bounds("Lanes")
        assertTrue("beside each other", then.top < lanes.bottom && then.bottom > lanes.top && then.right < lanes.left)
        assertTrue("each big enough to read: ${lanes.width / rule.density.density / 4}", lanes.width / rule.density.density >= 4 * 28)
        rule.onNodeWithText("left").assertIsDisplayed()
    }
    @Test fun then_and_the_lanes_at_night() = lanesAndThen(park, 412, 915, "then-lanes-n", night = true)
    @Test fun then_and_the_lanes_on_true_black() = lanesAndThen(park, 412, 915, "then-lanes-b", night = true, black = true)
    @Test fun too_many_lanes_go_under_then() {
        val wide = park.copy(laneArrows = List(8) { "through" }, laneUse = List(8) { it > 5 }, laneFollow = emptyList(), laneBest = emptyList())
        lanesAndThen(wide, 360, 640, "then-lanes-8"); check("then and eight lanes")
        val then = rule.onNodeWithText("Then").fetchSemanticsNode().boundsInRoot
        assertTrue(bounds("Lanes").top >= then.bottom)
        assertTrue(bounds("Lanes").right <= rule.onRoot().fetchSemanticsNode().boundsInRoot.right)
        assertTrue(bounds("Lanes").width / rule.density.density >= 8 * 28)
    }
    @Test fun no_lanes_known_none_shown() {
        show(approach.copy(steps = listOf(depart, margarets, gladville), state = state.copy(thenIndex = 2, thenGapM = 100.0)))
        assertTrue(rule.onAllNodesWithContentDescription("Lanes").fetchSemanticsNodes().isEmpty())
        rule.onNodeWithText("Then").assertIsDisplayed()
    }
    @Test fun lanes_come_500_metres_before_in_town_and_1_km_on_a_fast_road() {
        val s = state.copy(laneRangeM = 500.0)
        assertFalse(s.copy(toStepM = 510.0).showLanes(false))
        assertTrue(s.copy(toStepM = 490.0).showLanes(false))
        assertTrue(s.copy(toStepM = 990.0, laneRangeM = 1000.0).showLanes(false))
        assertFalse("never while the place is a guess", s.copy(toStepM = 300.0).showLanes(true))
    }
    @Test fun the_turn_after_in_a_word_or_two() {
        assertEquals("keep left", thenWords(step(Maneuver.KeepLeft, -5.0, "")))
        assertEquals("2nd exit", thenWords(step(Maneuver.Roundabout, 0.0, "", exit = 2)))
        assertEquals("4th exit", thenWords(step(Maneuver.Roundabout, 0.0, "", exit = 4)))
        assertEquals("exit J14", thenWords(step(Maneuver.ExitLeft, 0.0, "").copy(junction = "14")))
        for (m in Maneuver.entries) assertTrue(thenWords(step(m, 0.0, "")).length in 1..11)
    }

    @Test fun lanes_to_go_straight_on_keep_the_next_turn_in_sight() {
        val pass = Navigation.Pass("the A560", Navigation.Lanes(listOf("left", "through", "through;right"), listOf(false, true, true),
            listOf("", "through", "through"), listOf(false, true, false)))
        val ahead = approach.copy(passes = listOf(pass), steps = listOf(depart, margarets))
        show(ahead.copy(state = state.copy(toStepM = 1207.0, passIndex = 0, toPassM = 137.0)), shot = "carrs-d", out = "straight-on")
        rule.onNodeWithText("Straight on").assertIsDisplayed()
        lanesAreUnderTheTurn("straight on", "")
        // The next real turn waits on the line below, small, left of the lanes.
        rule.onNodeWithText("Then").assertIsDisplayed()
        rule.onNodeWithText("right").assertIsDisplayed()
        rule.onNodeWithText("0.7 mi").assertIsDisplayed()
        rule.onNodeWithContentDescription("Lanes").assertIsDisplayed()
    }

    @Test fun staying_on_a_motorway_past_a_lane_that_leaves() {
        val pass = Navigation.Pass("the M6", Navigation.Lanes(listOf("slight_left", "through", "through", "through"), listOf(false, true, true, true),
            listOf("", "through", "through", "through")))
        val far = step(Maneuver.KeepLeft, -8.0, "")
        show(approach.copy(passes = listOf(pass), steps = listOf(depart, far),
            state = state.copy(toStepM = 19000.0, passIndex = 0, toPassM = 1000.0, roadRef = "M6", roadRefStyle = Navigation.RefStyle.Motorway)), out = "motorway-stay")
        rule.onNodeWithText("Stay on the M6").assertIsDisplayed()
        rule.onNodeWithContentDescription("Lanes").assertIsDisplayed()
        lanesAreUnderTheTurn("motorway stay", "")
    }

    /** Three lanes, and a fourth that opens for the exit: the screen shows the lanes that are there. */
    @Test fun only_the_lanes_that_are_on_the_road() {
        val three = Navigation.Lanes(List(3) { "through" }, List(3) { true }, List(3) { "through" })
        val four = Navigation.Lanes(listOf("slight_left", "through", "through", "through"), listOf(false, true, true, true), listOf("", "through", "through", "through"))
        val pass = Navigation.Pass("the M6", four, listOf(three, four))
        val far = step(Maneuver.KeepLeft, -8.0, "")
        fun at(stage: Int, m: Double) = approach.copy(passes = listOf(pass), steps = listOf(depart, far),
            state = state.copy(toStepM = 19000.0, passIndex = 0, toPassM = m, laneStage = stage, roadRef = "M6", roadRefStyle = Navigation.RefStyle.Motorway))
        assertEquals(three, pass.lanesAt(0))
        assertEquals(four, pass.lanesAt(1))
        show(at(0, 350.0), out = "motorway-three")
        rule.onNodeWithText("Stay on the M6").assertIsDisplayed()
        lanesAreUnderTheTurn("motorway three", "")
        // Taking the exit, before the first stretch whose lanes we know: the turn, not lanes.
        val exit = step(Maneuver.ExitLeft, -10.0, "", lanes = four.arrows, use = four.use.map { !it }).copy(stages = listOf(three, four))
        assertEquals(null, exit.lanesAt(-1))
        assertEquals(four, exit.lanesAt(1))
    }

    @Test fun arrows_are_drawn_as_the_road_goes() {
        assertEquals(52.0, Navigation.arrowDeg(Maneuver.Right, 52.0), 0.1)
        assertEquals(-105.0, Navigation.arrowDeg(Maneuver.Left, -105.0), 0.1)
        // "Keep right" on a road that is dead straight: a hint of right, not a turn.
        assertEquals(14.0, Navigation.arrowDeg(Maneuver.KeepRight, 1.0), 0.1)
        assertEquals(0.0, Navigation.arrowDeg(Maneuver.Continue, 12.0), 0.1)
        val keep = forkAngles(step(Maneuver.KeepRight, 2.0, "", branches = listOf(2.0, -9.0)))
        assertEquals(14.0, keep.first { it.second }.first, 0.1)
        assertTrue("the exit is well to the left of it", keep.first { !it.second }.first <= -18.0)
    }

    /** Every arrow and lane picture on one sheet, to look at. */
    @Test @Config(qualifiers = "w800dp-h900dp-160dpi") fun picture_sheet() {
        val white = androidx.compose.ui.graphics.Color.White
        rule.setContent {
            androidx.compose.foundation.layout.Column(Modifier.size(800.dp, 900.dp).background(androidx.compose.ui.graphics.Color(0xFF0B1B33)).padding(16.dp),
                verticalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(14.dp)) {
                for (row in listOf(
                    listOf(Maneuver.Left to -45.0, Maneuver.Left to -70.0, Maneuver.Left to -90.0, Maneuver.Left to -120.0, Maneuver.SharpLeft to -150.0, Maneuver.SlightLeft to -28.0, Maneuver.SlightLeft to -45.0),
                    listOf(Maneuver.Right to 45.0, Maneuver.Right to 70.0, Maneuver.Right to 90.0, Maneuver.Right to 120.0, Maneuver.SharpRight to 150.0, Maneuver.SlightRight to 28.0, Maneuver.SlightRight to 45.0),
                    listOf(Maneuver.KeepLeft to -5.0, Maneuver.KeepLeft to -30.0, Maneuver.KeepRight to 2.0, Maneuver.KeepRight to 30.0, Maneuver.Continue to 8.0, Maneuver.ExitLeft to -8.0, Maneuver.UTurn to 180.0),
                )) androidx.compose.foundation.layout.Row(horizontalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(20.dp)) {
                    for ((t, d) in row) ManeuverIcon(t, d, white, 84.dp, "")
                }
                fun l(a: String, u: String) = Navigation.Lanes(a.split('|'), u.split('|').map { it != "0" }, u.split('|').map { it.drop(1) }, u.split('|').map { it.startsWith("2") })
                for (x in listOf(l("left|through|through|right", "0|2through|1through|0"), l("left;through|through|through;right|right", "0|0|1right|2right"),
                    l("slight_left|none|none|none", "2slight_left|0|0|0"), l("slight_left|none|none|none", "0|2none|2none|2none"),
                    l("left;through;right|right", "2through|0"), l("left|left;through|through|merge_to_left", "1left|2left|0|0"),
                    l("left|left|through|through|through|through|right|right", "0|0|0|0|0|0|2right|2right"))) LaneStrip(x)
            }
        }
        rule.waitForIdle()
        val dir = System.getenv("DM_SHOTS") ?: return
        File(dir, "sheet.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    @Test fun then_and_bump() {
        val left = step(Maneuver.Left, -90.0, "Gladville Drive")
        show(DriveController.Ui(state = state.copy(toStepM = 97.0, thenIndex = 2, thenGapM = 100.0, speedLimitMph = 20, roadName = "Carrs Road",
            nextHumpM = 45.0, humpsAhead = 3, remainingM = 281.0, remainingS = 60.0), steps = listOf(depart, margarets, left), speedMph = 24, overLimit = true, headingDeg = 118.0),
            night = true, shot = "marg-n")
        rule.onNodeWithText("Then").assertIsDisplayed()
        rule.onNodeWithContentDescription("Speed bump").assertIsDisplayed()
    }

    @Test fun cruising() {
        show(DriveController.Ui(state = state.copy(toStepM = 1472.0, lowerLimitMph = 20, lowerLimitInM = 180.0, remainingM = 2414.0, remainingS = 290.0),
            steps = listOf(depart, step(Maneuver.KeepLeft, -30.0, "Hollywood Way", "A560", branches = listOf(-20.0, 15.0))), speedMph = 28, headingDeg = 229.0), shot = "far-d")
        rule.onNodeWithText("0.9 mi").assertIsDisplayed()
    }

    @Test fun arriving_says_which_side() {
        show(DriveController.Ui(state = state.copy(toStepM = 73.0), steps = listOf(depart,
            step(Maneuver.Arrive, 0.0, "", text = "You have arrived. Your destination is on the left"))), shot = "arrive")
        rule.onNodeWithText("Arrive, on your left").assertIsDisplayed()
        rule.onNodeWithText("2 Mill Street").assertIsDisplayed()
    }

    @Test fun end_asks_first() {
        show(approach)
        rule.onNodeWithContentDescription("End drive").performClick()
        rule.onNodeWithText("End this drive now?").assertIsDisplayed()
        assertEquals(0, ended)
        rule.onNodeWithText("End drive").performClick()
        assertEquals(1, ended)
    }

    @Test fun no_live_traffic_is_said() {
        show(approach)
        rule.onNodeWithText("Traffic unavailable").assertIsDisplayed()
    }

    @Test fun compass_and_mute_work() {
        show(approach)
        rule.onNodeWithContentDescription("Compass").performClick()
        rule.onNodeWithContentDescription("Mute").performClick()
        assertEquals(1, followed)
        assertEquals(1, muted)
    }

    /** Clock, camera hole and the phone's keys, as on a real phone; the map is pink, to see where it shows. */
    private fun edges(w: Int, h: Int, right: Boolean = false): Bitmap {
        rule.setContent {
            DeviceConfigurationOverride(DeviceConfigurationOverride.WindowInsets(androidx.core.view.WindowInsetsCompat.Builder()
                .setInsets(androidx.core.view.WindowInsetsCompat.Type.statusBars(), androidx.core.graphics.Insets.of(0, 105, 0, 0))
                .setInsets(androidx.core.view.WindowInsetsCompat.Type.navigationBars(), androidx.core.graphics.Insets.of(0, 0, 0, 126)).build())) {
                DriveMateTheme(ThemeChoice.Day) { Box(Modifier.size(w.dp, h.dp)) {
                    DriveLayout(approach, "2 Mill Street", 0L, { ended++ }, true, { muted++ }, null, { emptyList() }, { null }, follow = {}, showRoute = {}, phoneOnRight = right) {
                        Box(Modifier.fillMaxSize().background(androidx.compose.ui.graphics.Color.Magenta))
                    }
                } }
            }
        }
        rule.waitForIdle()
        return rule.onRoot().captureToImage().asAndroidBitmap().also { b ->
            System.getenv("DM_SHOTS")?.let { d -> File(d, "edges-$w-$right.png").outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) } }
        }
    }
    private fun pink(b: Bitmap, x: Int, y: Int) = b.getPixel(x, y) and 0xFFFFFF == 0xFF00FF

    @Test fun no_strip_of_map_above_the_turn_or_under_the_trip_bar() {
        val b = edges(412, 915)
        val distance = rule.onNodeWithText("150 yds").fetchSemanticsNode().boundsInRoot
        assertTrue("the words are clear of the clock", distance.top >= 105f)
        for (x in listOf(0, 3, b.width / 2, b.width - 4, b.width - 1)) for (y in 0..distance.bottom.toInt()) assertFalse("map shows at $x, $y", pink(b, x, y))
        val end = bounds("End drive")
        assertTrue("the buttons are clear of the phone's keys", end.bottom <= b.height - 126)
        for (x in listOf(0, b.width / 2, b.width - 1)) for (y in end.bottom.toInt() until b.height) assertFalse("map shows at $x, $y", pink(b, x, y))
    }
    @Test @Config(qualifiers = "w915dp-h412dp-420dpi") fun no_strip_of_map_sideways_on_either_side() {
        val b = edges(915, 412, right = true)
        val distance = rule.onNodeWithText("150 yds").fetchSemanticsNode().boundsInRoot
        assertTrue(distance.top >= 105f)
        for (y in 0 until b.height) if (y < distance.bottom || y > bounds("End drive").top) assertFalse("map shows at the edge, $y", pink(b, b.width - 1, y))
        for (d in listOf("Mute", "Compass")) assertTrue("$d is clear of the clock", bounds(d).top >= 105f)
    }

    @Test fun words_and_signs_are_readable_on_the_dark_cards() {
        fun light(c: androidx.compose.ui.graphics.Color) = c.luminance() + 0.05f
        fun contrast(a: androidx.compose.ui.graphics.Color, b: androidx.compose.ui.graphics.Color) = maxOf(light(a), light(b)) / minOf(light(a), light(b))
        for (m in com.drivemate.app.map.MapEngine.Look.entries) {
            val look = DriveLook.of(m)
            for (ground in look.card + look.strip + look.bar) for (ink in listOf(look.ink, look.quiet)) assertTrue("$m: ${contrast(ink, ground)}", contrast(ink, ground) >= 4.5f)
            for (ink in listOf(Brand.Emerald, Brand.Amber)) assertTrue("$m: ${contrast(ink, look.bar)}", contrast(ink, look.bar) >= 4.5f)
            for (ground in look.card + look.strip) assertTrue("$m: ${contrast(look.glow, ground)}", contrast(look.glow, ground) >= 3f)
        }
        // The crosses and glasses in the round buttons.
        for (b in listOf(Brand.Cobalt, Brand.Coral)) assertTrue(contrast(androidx.compose.ui.graphics.Color.White, b) >= 3f)
    }

    @Test fun the_trip_opens_from_the_middle_of_the_bar_and_by_a_pull_up() {
        show(approach)
        rule.onNodeWithText("Traffic unavailable").performClick(); rule.waitForIdle()
        rule.onNodeWithText("Trip to 2 Mill Street").assertIsDisplayed()
    }
    @Test fun the_trip_opens_by_a_pull_up() {
        show(approach)
        rule.onNodeWithText("Traffic unavailable").performTouchInput { swipeUp(centerY, centerY - 300f) }; rule.waitForIdle()
        rule.onNodeWithText("Trip to 2 Mill Street").assertIsDisplayed()
    }
    @Test fun everything_to_press_is_big_enough_for_a_moving_car() {
        show(approach)
        for (d in listOf("Compass", "Mute", "Overview", "End drive", "Add a stop")) bounds(d).let {
            assertTrue("$d: ${it.width} by ${it.height}", minOf(it.width, it.height) / rule.density.density >= 51.9f)
        }
    }

    @Test fun one_warning_the_most_important() {
        val all = state.copy(nextCameraM = 300.0, camerasAhead = 1, lowerLimitMph = 20, lowerLimitInM = 100.0, sectionActive = true, sectionMph = 29.0,
            nextHumpM = 50.0, humpsAhead = 1, nextSignalM = 20.0, signalsAhead = 1)
        assertEquals("0.2 mi", warningFor(all)!!.text)
        assertEquals(20, warningFor(all.copy(camerasAhead = 0))!!.limitMph)
        assertEquals("Average 29 mph", warningFor(all.copy(camerasAhead = 0, lowerLimitMph = 0))!!.text)
        assertEquals(RouteMarkers.HUMP, warningFor(all.copy(camerasAhead = 0, lowerLimitMph = 0, sectionActive = false))!!.kind)
        assertNull("lights need no words", warningFor(all.copy(camerasAhead = 0, lowerLimitMph = 0, sectionActive = false, humpsAhead = 0)))
        assertNull("a camera a mile off can wait", warningFor(state.copy(nextCameraM = 1500.0, camerasAhead = 1)))
    }

    @Test fun every_road_icon_draws() {
        for (kind in RouteMarkers.CAMERA..RouteMarkers.NEXT_ROAD) {
            val b = Bitmap.createBitmap(400, 200, Bitmap.Config.ARGB_8888)
            RouteMarkers.draw(Canvas(b), RouteMarkers.Brush(), kind, "Carrs Road", 200f, 150f, 40f, 255, false)
            assertTrue("icon $kind is blank", (0 until 400).any { x -> (0 until 200).any { y -> b.getPixel(x, y) != 0 } })
        }
    }
}
