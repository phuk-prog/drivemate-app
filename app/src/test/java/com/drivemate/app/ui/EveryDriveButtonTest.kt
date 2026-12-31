package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver
import com.drivemate.app.engine.Search
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.ParameterizedRobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Every button on the driving screen pressed on every [Look], what is on the screen whole and uncovered, and where the cards are. */
@RunWith(ParameterizedRobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34])
class EveryDriveButtonTest(private val name: String) {
    private val look = Look.valueOf(name)
    @get:Rule(order = 0) val phone = look.phone()
    @get:Rule(order = 1) val rule = createComposeRule()

    private fun step(type: Maneuver, turn: Double, road: String, ref: String = "", text: String = road, exit: Int = 0, lanes: List<String> = emptyList(), use: List<Boolean> = emptyList()) =
        Navigation.Step(type, exit, road, ref, if (ref.isEmpty()) Navigation.RefStyle.None else Navigation.RefStyle.Primary, "", text, lanes, use, turn, 1000.0,
            ringArmsDeg = if (exit > 0) listOf(282.0, 20.0, 95.0) else emptyList(), ringExitDeg = if (exit > 0) 95.0 else -1.0)

    private val state = Navigation.State(active = true, stepIndex = 1, toStepM = 230.0, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 30, remainingM = 23000.0,
        remainingS = 5000.0, offRoute = false, rerouted = false, arrived = false, roadName = "Stockport Road", roadRef = "A560", roadRefStyle = Navigation.RefStyle.Primary,
        say = emptyList(), snappedLat = 53.4, snappedLon = -2.2, alongM = 863.0, onRoute = true)
    private val turn = step(Maneuver.Right, 90.0, "St Margarets Road", "A5145", "Turn right onto St Margarets Road, the A5145")
    private val laned = turn.copy(laneArrows = listOf("left;through", "through", "through;right", "right"), laneUse = listOf(false, false, true, true),
        laneFollow = listOf("", "", "right", "right"), laneBest = listOf(false, false, false, true))
    private val ring = step(Maneuver.Roundabout, 95.0, "Kingsway", "A34", "At the roundabout, take the 3rd exit onto Kingsway, the A34", exit = 3)
    private val left = step(Maneuver.Left, -90.0, "Gladville Drive", text = "Turn left onto Gladville Drive")
    private val depart = step(Maneuver.Depart, 0.0, "", text = "Head west")

    private fun ui(s: Navigation.State, vararg steps: Navigation.Step) = DriveController.Ui(state = s, steps = listOf(depart) + steps, speedMph = 29, headingDeg = 40.0, trafficDelayS = 400.0,
        rail = Navigation.Rail(0.2, listOf(Navigation.RailMark(true, 0.4, 0.4, 0.4, 0, 2), Navigation.RailMark(false, 0.6, 0.6, 0.66, 12, 1))))
    /** The fullest screen there is: a turn, the one after, a camera, over the limit. */
    private val full = ui(state.copy(thenIndex = 2, thenGapM = 100.0, nextCameraM = 300.0, camerasAhead = 1), turn, left).copy(overLimit = true, speedMph = 34)

    private var now by mutableStateOf(full)
    private var voice by mutableStateOf(true)
    private var ended = 0
    private var parked = 0
    private var followed = 0
    private var shown = 0
    private var boxes = FloatArray(0)
    private val added = mutableListOf<String>()

    private fun show(ui: DriveController.Ui, parking: Boolean = false) {
        now = ui
        rule.setContent {
            DriveMateTheme(if (look.night) ThemeChoice.Night else ThemeChoice.Day) {
                Box(Modifier.fillMaxSize()) {
                    DriveLayout(now, "2 Mill Street", 0L, { ended++ }, voice, { voice = !voice }, if (parking) ({ parked++; Unit }) else null,
                        searchStops = { q -> if (q.startsWith("te")) listOf(Search.Result("Tesco Extra", "Stockport", Search.Kind.values()[0], 53.4, -2.1, 900.0)) else emptyList() },
                        onAddStop = { r -> added += r.name; if (added.size == 1) "No road goes there" else null },
                        follow = { followed++ }, showRoute = { shown++ }) { boxes = it }
                }
            }
        }
        rule.waitForIdle()
    }
    private fun tap(d: String) { rule.onNodeWithContentDescription(d).performClick(); rule.waitForIdle() }

    @Test fun the_round_buttons() {
        show(full)
        score("$name: Drive: Mute and Unmute") { tap("Mute"); assertTrue(!voice); tap("Unmute"); assertTrue(voice) }
        score("$name: Drive: Compass goes back to the car") { val was = followed; tap("Compass"); assertEquals(was + 1, followed) }
        score("$name: Drive: Overview shows the route and the turns to come, Recentre goes back") {
            val was = followed
            tap("Overview"); assertEquals(1, shown)
            rule.onNodeWithText("Road ahead").assertIsDisplayed()
            tap("Recentre"); assertTrue("follows the car again", followed > was)
            assertTrue(rule.onAllNodesWithText("Road ahead").fetchSemanticsNodes().isEmpty())
        }
        score("$name: Drive: Overview goes back by itself after 8 s") {
            tap("Overview"); rule.mainClock.advanceTimeBy(9000); rule.waitForIdle()
            assertEquals(1, rule.onAllNodesWithContentDescription("Overview").fetchSemanticsNodes().size)
        }
    }

    @Test fun ending_and_keeping_on() {
        show(full)
        score("$name: Drive: End drive asks, Keep driving keeps on") {
            tap("End drive"); rule.onNodeWithText("End this drive now?").assertIsDisplayed()
            rule.onNodeWithText("Keep driving").performClick(); rule.waitForIdle()
            assertEquals(0, ended)
            assertTrue("the question goes", rule.onAllNodesWithText("End this drive now?").fetchSemanticsNodes().isEmpty())
        }
        score("$name: Drive: End drive, End drive") { tap("End drive"); rule.onNodeWithText("End drive").performClick(); assertEquals(1, ended) }
    }

    @Test fun adding_a_stop() {
        show(full)
        score("$name: Drive: Add a stop: type, none found, pick, refused, pick again") {
            tap("Add a stop")
            if (!com.drivemate.app.data.Passenger.on.value) rule.onNodeWithText("I am a passenger").performClick(); rule.waitForIdle()
            rule.onNode(hasSetTextAction()).performTextInput("zz")
            rule.waitUntil(5000) { rule.onAllNodesWithText("No match").fetchSemanticsNodes().isNotEmpty() }
            rule.onNodeWithText("Back").performClick(); rule.waitForIdle()
            rule.onNodeWithText("Trip to 2 Mill Street").assertIsDisplayed()
            rule.onNodeWithText("Add a stop").performClick(); rule.waitForIdle()
        }
    }

    @Test fun picking_a_stop() {
        show(full)
        score("$name: Drive: Add a stop: pick one, told why not, pick again") {
            tap("Add a stop")
            if (!com.drivemate.app.data.Passenger.on.value) rule.onNodeWithText("I am a passenger").performClick(); rule.waitForIdle()
            rule.onNode(hasSetTextAction()).performTextInput("tesco".take(2))
            rule.waitUntil(5000) { rule.onAllNodesWithText("Tesco Extra, Stockport").fetchSemanticsNodes().isNotEmpty() }
            rule.onNodeWithText("Tesco Extra, Stockport").performClick(); rule.waitForIdle()
            rule.onNodeWithText("No road goes there").assertExists()
            rule.onNodeWithText("Tesco Extra, Stockport").performClick(); rule.waitForIdle()
            assertEquals(2, added.size)
            assertTrue("the sheet goes", rule.onAllNodesWithText("Trip to 2 Mill Street").fetchSemanticsNodes().isEmpty())
        }
    }

    @Test fun arriving() {
        show(ui(state.copy(arrived = true, remainingM = 0.0, remainingS = 0.0), turn).copy(plannedS = 600.0, actualS = 660.0), parking = true)
        score("$name: Arrival: said, where, how long it took") {
            rule.onNodeWithText("You have arrived").assertIsDisplayed()
            rule.onNodeWithText("2 Mill Street").assertIsDisplayed()
            rule.onNodeWithText("Planned 10 min · Took 11 min").assertIsDisplayed()
        }
        score("$name: Arrival: Parking near here") { rule.onNodeWithText("Parking near here").performClick(); assertEquals(1, parked) }
        score("$name: Arrival: one tap to finish") { rule.onNodeWithText("Done").performClick(); assertEquals(1, ended) }
        looks("arrival")
    }

    private fun looks(what: String) {
        score("$name: $what: no cut-off text") { rule.cutTexts().let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
        score("$name: $what: every button whole, 48 dp, none over another") { rule.badButtons().let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
        val d = rule.density.density
        println("BOX\t$name\t$what\t" + boxes.toList().chunked(4).joinToString(" ") { b -> b.joinToString(",", "{", "}") { "%.0f".format(it / d) } })
        score("$name: $what: no message or offer under a button") {
            val said = listOf("Faster way", "Take it", "Stay", "Location is off: turn it on to keep your place", "No GPS signal: estimating your position", "Parking near here", "Done")
                .flatMap { rule.onAllNodesWithText(it).fetchSemanticsNodes() }.map { it.boundsInRoot }
            for (k in listOf("Compass", "Mute", "Overview")) for (b in rule.onAllNodesWithContentDescription(k).fetchSemanticsNodes()) assertTrue("$k is over a message", said.none { it.overlaps(b.boundsInRoot) })
        }
        score("$name: $what: the car is not under a card") {
            val x = look.w / 2f; val y = look.h * 0.72f
            val over = boxes.toList().chunked(4).map { b -> b.map { it / d } }.filter { it[0] < x + 15 && it[2] > x - 15 && it[1] < y + 15 && it[3] > y - 15 }
            assertTrue("covered by $over, the car is at $x, $y", over.isEmpty())
        }
        score("$name: $what: the line of the drive is narrow, on the buttons' side, and over nothing") {
            for (rail in rule.onAllNodesWithContentDescription("20% of the way", substring = true).fetchSemanticsNodes()) {
                val b = rail.boundsInRoot
                assertTrue("${b.width / d} dp wide", b.width / d <= 28.5f)
                assertTrue("${b.height / d} dp high", b.height / d >= 183.5f)
                assertTrue(b.right / d > look.w - 28 - 12)
                val others = rule.onAllNodes(SemanticsMatcher.keyIsDefined(SemanticsActions.OnClick) or SemanticsMatcher.keyIsDefined(SemanticsProperties.Text)).fetchSemanticsNodes()
                for (o in others) assertTrue("over ${o.config}", !o.boundsInRoot.overlaps(b))
            }
        }
        score("$name: $what: cards do not cover each other") {
            val b = boxes.toList().chunked(4).map { r -> r.map { it / d } }
            val pairs = b.indices.flatMap { i -> (i + 1 until b.size).map { i to it } }.filter { (i, k) ->
                minOf(b[i][2], b[k][2]) - maxOf(b[i][0], b[k][0]) > 1 && minOf(b[i][3], b[k][3]) - maxOf(b[i][1], b[k][1]) > 1 }.map { (i, k) -> "${b[i].map { it.toInt() }} and ${b[k].map { it.toInt() }}" }
            assertTrue(pairs.joinToString("; "), pairs.isEmpty())
        }
        rule.picture("drive-$what-$name")
    }

    @Test fun looks_turn() { show(ui(state, turn)); looks("turn") }
    @Test fun looks_turn_then_camera() { show(full); looks("turn-then-camera") }
    @Test fun looks_on_ring() {
        val here = Navigation.Pass("", Navigation.Lanes(listOf("through", "through;right", "right"), listOf(false, true, true), listOf("", "right", "right"), listOf(false, true, true)), ring = 1)
        show(ui(state.copy(toStepM = 0.0, passIndex = 0, toPassM = 60.0), ring).copy(passes = listOf(here)))
        rule.onNodeWithText("Stay on the roundabout").assertIsDisplayed()
        looks("on-ring")
    }
    @Test fun looks_ring() { show(ui(state, ring)); looks("ring") }
    @Test fun looks_lanes() { show(ui(state, laned)); looks("lanes") }
    @Test fun looks_lanes_then() { show(ui(state.copy(thenIndex = 2, thenGapM = 100.0), laned, left)); looks("lanes-then") }
    @Test fun looks_trouble() { show(ui(state.copy(trouble = "Queue: roadworks", troubleInM = 700.0, troubleDelayS = 700.0), turn)); looks("trouble") }
    @Test fun looks_average_speed() { show(ui(state.copy(sectionActive = true, sectionMph = 49.0), turn)); looks("average") }
    @Test fun looks_faster() { show(ui(state, turn).copy(faster = DriveController.FasterWay(500.0, false, Long.MAX_VALUE))); looks("faster") }
    @Test fun looks_no_signal() { show(ui(state, turn).copy(gpsLost = true)); looks("no-signal") }
    @Test fun looks_new_route() { show(ui(state.copy(offRoute = true), turn)); looks("off-route") }
    @Test fun looks_end() {
        show(full); tap("End drive")
        score("$name: end sheet: no cut-off text") { rule.cutTexts(scrolls = true).filter { "Keep" in it || "End" in it }.let { assertTrue(it.joinToString("; "), it.isEmpty()) } }
    }

    companion object {
        @JvmStatic @ParameterizedRobolectricTestRunner.Parameters(name = "{0}") fun looks() = Look.entries.map { arrayOf(it.name) }
    }
}
