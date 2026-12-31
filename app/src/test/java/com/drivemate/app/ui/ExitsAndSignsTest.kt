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
class ExitsAndSignsTest {
    @get:Rule val rule = createComposeRule()
    private val st = Navigation.State(active = true, stepIndex = 1, toStepM = 700.0, thenIndex = 2, roundaboutExitsPassed = 0, speedLimitMph = 70, remainingM = 9000.0, remainingS = 620.0, offRoute = false, rerouted = false, arrived = false,
        roadName = "", roadRef = "M60", roadRefStyle = Navigation.RefStyle.Motorway, say = emptyList(), snappedLat = 53.4, snappedLon = -2.2, alongM = 3000.0, onRoute = true, laneRangeM = 1000.0, thenGapM = 900.0)
    private val dep = Navigation.Step(Maneuver.Depart, 0, "", "", Navigation.RefStyle.None, "", "Head west", emptyList(), emptyList(), 0.0, 0.0)
    private val exit = Navigation.Step(Maneuver.ExitLeft, 0, "", "A560", Navigation.RefStyle.Primary, "A560 Cheadle", "Take the exit", listOf("slight_left","none","none","none"), listOf(true,false,false,false), -20.0, 3700.0, junction = "2", laneFollow = listOf("slight_left","","",""), lanesUsual = true)
    private val ring = Navigation.Step(Maneuver.Roundabout, 4, "M56", "M56", Navigation.RefStyle.Motorway, "M56", "At the roundabout", listOf("left","through","through"), listOf(false,false,true), 179.0, 3100.0, ringArmsDeg = listOf(240.0, 300.0, 60.0, 160.0), ringExitDeg = 160.0, laneFollow = listOf("","","through"))
    private fun show(ui: DriveController.Ui, name: String, calm: Boolean = true, moved: Boolean = false, w: Int = 412, h: Int = 915) {
        rule.setContent { DriveMateTheme(ThemeChoice.Night) { Box(Modifier.size(w.dp, h.dp)) { CompositionLocalProvider(LocalDriveShow provides DriveShow(calm = calm)) {
            DriveLayout(ui, "Home", 0L, {}, true, {}, null, { emptyList() }, { null }, follow = { back++ }, showRoute = {}, moved = moved) { File("/nowhere").takeIf { it.exists() }?.let { Image(BitmapFactory.decodeFile(it.path).asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.FillBounds) } } } } } }
        rule.waitForIdle(); shot("b21-$name.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 90, it) }
    }
    private var back = 0
    /** The figure on the card counts to where the lane opens, as the signs do; from there on it is time to be in it. */
    @Test fun exit_lane_ahead() { show(ui(st.copy(toStepM = 483.0, readyBeforeM = 300.0), exit, 60), "exit-lane-ahead"); rule.onNodeWithText("0.1 mi").assertExists() }
    @Test fun exit_lane_open() { show(ui(st.copy(toStepM = 250.0, readyBeforeM = 300.0), exit, 60), "exit-lane-open"); rule.onNodeWithText("Now").assertExists() }
    private fun ui(s: Navigation.State, step: Navigation.Step, mph: Int) = DriveController.Ui(state = s, steps = listOf(dep, step, ring), speedMph = mph, headingDeg = 90.0)
    private val roscoe = Navigation.Step(Maneuver.Roundabout, 5, "Stockport Road", "A560", Navigation.RefStyle.Other, "", "At the roundabout, take the 5th exit", emptyList(), emptyList(), 179.0, 3100.0, ringArmsDeg = listOf(180.0, 213.0, 296.0, 29.0, 68.0), ringExitDeg = 68.0)
    private val town = st.copy(toStepM = 73.0, thenIndex = -1, speedLimitMph = 20, roadRef = "", roadRefStyle = Navigation.RefStyle.Other)
    @Test fun roscoes() { show(ui(town, roscoe, 16), "roscoe"); rule.onAllNodesWithText("5").assertCountEquals(1); rule.onNodeWithText("Miss it", substring = true).assertDoesNotExist() }
    @Test fun roscoes_small() { show(ui(town, roscoe, 16), "roscoe-small", w = 360, h = 640) }
    @Test fun usual() { show(ui(town.copy(toStepM = 137.0), Navigation.Step(Maneuver.SharpRight, 0, "Barlow Moor Road", "A5145", Navigation.RefStyle.Other, "", "Sharp right", listOf("none","right"), listOf(false,true), 149.0, 3100.0, laneFollow = listOf("","right"), lanesUsual = true), 5), "usual"); rule.onNodeWithText("Miss it", substring = true).assertDoesNotExist() }
    @Test fun sign() { show(ui(st.copy(toStepM = 480.0, thenIndex = -1), Navigation.Step(Maneuver.KeepLeft, 0, "", "M56", Navigation.RefStyle.Motorway, "M56 (M6) Chester, Warrington, Birmingham", "Keep left", listOf("slight_left","slight_left;through","through","through"), listOf(true,true,false,false), -12.0, 3700.0, laneFollow = listOf("slight_left","slight_left","","")), 59), "sign") }
    @Test fun pyramid() { show(ui(town.copy(toStepM = 40.0, speedLimitMph = 70), roscoe.copy(roundaboutExit = 4, road = "Hollywood Way", ringArmsDeg = listOf(196.0,265.0,323.0,32.0), ringExitDeg = 32.0, laneArrows = listOf("none","none","right"), laneUse = listOf(false,false,true), laneFollow = listOf("","","right")), 6), "pyramid") }
    @Test fun every_way_out_is_drawn() {
        val r = java.util.Random(3)
        fun turn(a: Double) = ((a - 180) % 360 + 360) % 360
        repeat(20000) {
            val n = 1 + r.nextInt(7); val whole = 30 + r.nextDouble() * 325; val arms = List(n - 1) { r.nextDouble() * whole }.sorted() + whole
            val exit = (whole + 180) % 360; val at = TurnArt.passedArms(arms.map { (it + 180) % 360 }, exit, 27.0).map(::turn)
            assertEquals(n - 1, at.size)
            val all = listOf(0.0) + at + (if (whole < 20) 360.0 else whole); val gap = minOf(27.0, whole / n)
            for (i in 1 until all.size) assertTrue("$arms $at", all[i] - all[i - 1] >= gap - 1e-6)
        }
    }
    @Test fun shields() {
        val v = com.drivemate.app.map.LabelOverlay(org.robolectric.RuntimeEnvironment.getApplication()); val l = v.swap.toFill(); val names = listOf("A560" to 1f, "A5145" to 0f, "M60" to 0f)
        names.forEachIndexed { i, (n, c) -> floatArrayOf(2f, 100f + 180 * i, 60f, 0f, 40f, 1f, i.toFloat(), c).copyInto(l.data, i * 8); l.texts[i] = n }; l.count = 3; v.swap.filled()
        val b = Bitmap.createBitmap(560, 120, Bitmap.Config.ARGB_8888); val c = android.graphics.Canvas(b); c.drawColor(0xFF10182E.toInt()); v.onDraw(c)
        shot("b21-shields.png").outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 90, it) }
        assertEquals(android.graphics.Color.WHITE, b.getPixel(48, 45)); assertEquals(0xFF006B3F.toInt(), b.getPixel(220, 45))
    }
}
