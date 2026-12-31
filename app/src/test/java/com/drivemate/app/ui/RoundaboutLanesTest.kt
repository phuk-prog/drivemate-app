package com.drivemate.app.ui
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.unit.dp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.*
import org.junit.Assert.*
import org.junit.*
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.*
import java.io.File
@RunWith(RobolectricTestRunner::class) @GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class RoundaboutLanesTest {
    @get:Rule val rule = createComposeRule()
    private val st = Navigation.State(active = true, stepIndex = 1, toStepM = 700.0, thenIndex = 2, roundaboutExitsPassed = 0, speedLimitMph = 70, remainingM = 9000.0, remainingS = 620.0, offRoute = false, rerouted = false, arrived = false,
        roadName = "", roadRef = "M60", roadRefStyle = Navigation.RefStyle.Motorway, say = emptyList(), snappedLat = 53.4, snappedLon = -2.2, alongM = 3000.0, onRoute = true, laneRangeM = 1000.0, thenGapM = 900.0)
    private val dep = Navigation.Step(Maneuver.Depart, 0, "", "", Navigation.RefStyle.None, "", "Head west", emptyList(), emptyList(), 0.0, 0.0)
    private val exit = Navigation.Step(Maneuver.ExitLeft, 0, "", "A560", Navigation.RefStyle.Primary, "A560 Cheadle", "Take the exit", listOf("slight_left","none","none","none"), listOf(true,false,false,false), -20.0, 3700.0, junction = "2", laneFollow = listOf("slight_left","","",""), lanesUsual = true)
    private val ring = Navigation.Step(Maneuver.Roundabout, 4, "M56", "M56", Navigation.RefStyle.Motorway, "M56", "At the roundabout", listOf("left","through","through"), listOf(false,false,true), 179.0, 3100.0, ringArmsDeg = listOf(240.0, 300.0, 60.0, 160.0), ringExitDeg = 160.0, laneFollow = listOf("","","through"))
    private fun show(ui: DriveController.Ui, name: String, calm: Boolean = true, moved: Boolean = false, w: Int = 412, h: Int = 915) {
        rule.setContent { DriveMateTheme(ThemeChoice.Night) { Box(Modifier.size(w.dp, h.dp)) { CompositionLocalProvider(LocalDriveShow provides DriveShow(calm = calm)) {
            DriveLayout(ui, "Home", 0L, {}, true, {}, null, { emptyList() }, { null }, follow = { back++ }, showRoute = {}, moved = moved) { File("/nowhere").takeIf { it.exists() }?.let { Image(BitmapFactory.decodeFile(it.path).asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.FillBounds) } } } } } }
        rule.waitForIdle(); shot("b19-$name.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 90, it) }
    }
    private var back = 0
    private fun ui(s: Navigation.State, step: Navigation.Step, mph: Int) = DriveController.Ui(state = s, steps = listOf(dep, step, ring), speedMph = mph, headingDeg = 90.0)
    @Test fun exit_usual() { show(ui(st, exit, 62), "exit"); rule.onNodeWithText("Usual lane · check signs").assertIsDisplayed(); rule.onNodeWithText("Cheadle").assertIsDisplayed() }
    @Test fun ring_warning() { show(ui(st.copy(toStepM = 120.0, thenIndex = -1, speedLimitMph = 30, advisedMph = 20, lowerLimitMph = 20, lowerLimitInM = 90.0), ring, 24), "ring"); rule.onNodeWithText("Advised 20").assertIsDisplayed()
        val pill = rule.onNodeWithContentDescription("Lower limit").fetchSemanticsNode().boundsInRoot; val root = rule.onRoot().fetchSemanticsNode().boundsInRoot; assertTrue("$pill", pill.bottom < root.height * 0.55f) }
    @Test fun moved_calm() { show(ui(st, exit, 40), "moved", moved = true); rule.onNodeWithContentDescription("Recentre").assertIsDisplayed().performClick(); assertEquals(1, back) }
    @Test fun moved_full() { show(ui(st, exit, 40), "movedfull", calm = false, moved = true); rule.onNodeWithContentDescription("Recentre").performClick(); assertEquals(1, back) }
    private fun rp(exit: Int, deg: Double, a: List<Double>, i: Int, o: Int, e: Int, m: Int, lanes: List<String>, use: List<Boolean>) = ring.copy(roundaboutExit = exit, ringExitDeg = deg, ringArmsDeg = a, road = "Great Western Way", ref = "B4006", refStyle = Navigation.RefStyle.Other, towards = "", laneArrows = lanes, laneUse = use, laneBest = use, laneFollow = use.map { if (it) "through" else "" }, ringPlan = Navigation.RingPlan(i, o, e, m))
    @Test fun plan_three() { show(ui(st.copy(toStepM = 150.0, thenIndex = -1, speedLimitMph = 40), rp(3, 75.0, listOf(270.0, 350.0, 75.0), 4, 2, 4, 4, listOf("left","left;through","through","through"), listOf(false,false,false,true)), 28), "plan3"); rule.onNodeWithText("Right lane").assertIsDisplayed() }
    @Test fun plan_two() { show(ui(st.copy(toStepM = 150.0, thenIndex = -1, speedLimitMph = 40), rp(2, 0.0, listOf(270.0, 0.0), 2, 1, 3, 3, listOf("left","through","through"), listOf(false,true,false)), 28), "plan2") }
    @Test fun small() { show(ui(st, exit, 62), "small", w = 360, h = 640) }
    @Test fun words() { assertEquals("Cheadle", besideNumber("A560 Cheadle", "A560")); assertEquals("", besideNumber("M56", "M56")); assertEquals("A5600 x", besideNumber("A5600 x", "A560")); assertEquals("Chester", besideNumber("M56, Chester", "M56"))
        assertEquals(2, Navigation.edition("# edition 2\n# x".toByteArray())); assertEquals(0, Navigation.edition("# x".toByteArray())) }
}
